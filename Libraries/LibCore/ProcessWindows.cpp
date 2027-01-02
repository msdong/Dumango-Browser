/*
 * Copyright (c) 2021, Andreas Kling <andreas@ladybird.org>
 * Copyright (c) 2022-2023, MacDue <macdue@dueutil.tech>
 * Copyright (c) 2023-2024, Sam Atkins <atkinssj@serenityos.org>
 * Copyright (c) 2024, Tim Flynn <trflynn89@serenityos.org>
 * Copyright (c) 2024, stasoid <stasoid@yahoo.com>
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/Array.h>
#include <AK/Assertions.h>
#include <AK/ByteBuffer.h>
#include <AK/MutexProtected.h>
#include <AK/NeverDestroyed.h>
#include <AK/Random.h>
#include <AK/ScopeGuard.h>
#include <AK/String.h>
#include <AK/Utf16View.h>
#include <AK/Vector.h>
#include <LibCore/Process.h>
#include <LibCore/System.h>

#include <AK/Windows.h>
#include <aclapi.h>

namespace Core {

Process::Process(Process&& other)
    : m_handle(exchange(other.m_handle, nullptr))
{
}

Process& Process::operator=(Process&& other)
{
    m_handle = exchange(other.m_handle, nullptr);
    return *this;
}

Process::~Process()
{
    if (m_handle)
        CloseHandle(m_handle);
}

static ErrorOr<HANDLE> duplicate_inheritable_handle(HANDLE handle)
{
    HANDLE duplicate = nullptr;
    if (!DuplicateHandle(GetCurrentProcess(), handle, GetCurrentProcess(), &duplicate, 0, TRUE, DUPLICATE_SAME_ACCESS))
        return Error::from_windows_error();
    return duplicate;
}

// Mitigations that every renderer gets. DEP and SEHOP are always on for 64-bit processes, and Windows refuses to be
// asked for them there. Dynamic code stays allowed, as JavaScript and WebAssembly compile to machine code.
#ifndef PROCESS_CREATION_MITIGATION_POLICY_EXTENSION_POINT_DISABLE_ALWAYS_ON
#    define PROCESS_CREATION_MITIGATION_POLICY_EXTENSION_POINT_DISABLE_ALWAYS_ON (static_cast<DWORD64>(1) << 32)
#endif
#ifndef PROCESS_CREATION_MITIGATION_POLICY_IMAGE_LOAD_NO_LOW_LABEL_ALWAYS_ON
#    define PROCESS_CREATION_MITIGATION_POLICY_IMAGE_LOAD_NO_LOW_LABEL_ALWAYS_ON (static_cast<DWORD64>(1) << 56)
#endif
#ifndef PROCESS_CREATION_MITIGATION_POLICY_IMAGE_LOAD_NO_REMOTE_ALWAYS_ON
#    define PROCESS_CREATION_MITIGATION_POLICY_IMAGE_LOAD_NO_REMOTE_ALWAYS_ON (static_cast<DWORD64>(1) << 52)
#endif
#ifndef PROC_THREAD_ATTRIBUTE_CHILD_PROCESS_POLICY
#    define PROC_THREAD_ATTRIBUTE_CHILD_PROCESS_POLICY ProcThreadAttributeValue(14, FALSE, TRUE, FALSE)
#endif
#ifndef PROCESS_CREATION_CHILD_PROCESS_RESTRICTED
#    define PROCESS_CREATION_CHILD_PROCESS_RESTRICTED 0x01
#endif

static constexpr DWORD64 renderer_mitigation_policy = PROCESS_CREATION_MITIGATION_POLICY_HEAP_TERMINATE_ALWAYS_ON
    | PROCESS_CREATION_MITIGATION_POLICY_BOTTOM_UP_ASLR_ALWAYS_ON
    | PROCESS_CREATION_MITIGATION_POLICY_HIGH_ENTROPY_ASLR_ALWAYS_ON
    | PROCESS_CREATION_MITIGATION_POLICY_FORCE_RELOCATE_IMAGES_ALWAYS_ON
    // No DLL that something injects through the legacy extension points (AppInit_DLLs, window hooks and the like).
    | PROCESS_CREATION_MITIGATION_POLICY_EXTENSION_POINT_DISABLE_ALWAYS_ON
    // No DLL written by a process at low integrity, which is what a compromised renderer could write.
    | PROCESS_CREATION_MITIGATION_POLICY_IMAGE_LOAD_NO_LOW_LABEL_ALWAYS_ON
    // No DLL from a network share, which a page could otherwise point a compromised process at.
    | PROCESS_CREATION_MITIGATION_POLICY_IMAGE_LOAD_NO_REMOTE_ALWAYS_ON;

static ErrorOr<Vector<u8>> well_known_sid(WELL_KNOWN_SID_TYPE type)
{
    Vector<u8> sid;
    sid.resize(SECURITY_MAX_SID_SIZE);
    DWORD size = sid.size();
    if (!CreateWellKnownSid(type, nullptr, sid.data(), &size))
        return Error::from_windows_error();
    sid.resize(size);
    return sid;
}

static ErrorOr<ByteBuffer> token_information(HANDLE token, TOKEN_INFORMATION_CLASS kind)
{
    DWORD size = 0;
    GetTokenInformation(token, kind, nullptr, 0, &size);
    if (size == 0)
        return Error::from_windows_error();
    auto buffer = TRY(ByteBuffer::create_zeroed(size));
    if (!GetTokenInformation(token, kind, buffer.data(), size, &size))
        return Error::from_windows_error();
    return buffer;
}

// A SID that no other process has, which the renderer's own objects admit, and which no other renderer holds.
static ErrorOr<Vector<u8>> unique_sid()
{
    SID_IDENTIFIER_AUTHORITY authority = SECURITY_RESOURCE_MANAGER_AUTHORITY;
    Array<DWORD, 4> values {};
    fill_with_random({ reinterpret_cast<u8*>(values.data()), sizeof(DWORD) * values.size() });
    PSID sid = nullptr;
    if (!AllocateAndInitializeSid(&authority, 4, values[0], values[1], values[2], values[3], 0, 0, 0, 0, &sid))
        return Error::from_windows_error();
    ScopeGuard free_sid = [&] { FreeSid(sid); };
    Vector<u8> result;
    result.resize(GetLengthSid(sid));
    if (!CopySid(static_cast<DWORD>(result.size()), result.data(), sid))
        return Error::from_windows_error();
    return result;
}

static ErrorOr<void> set_integrity(HANDLE token, WELL_KNOWN_SID_TYPE level)
{
    auto integrity = TRY(well_known_sid(level));
    TOKEN_MANDATORY_LABEL label {};
    label.Label.Sid = integrity.data();
    label.Label.Attributes = SE_GROUP_INTEGRITY;
    if (!SetTokenInformation(token, TokenIntegrityLevel, &label, sizeof(label) + integrity.size()))
        return Error::from_windows_error();
    return {};
}

static ErrorOr<void> set_low_integrity(HANDLE token)
{
    return set_integrity(token, WinLowLabelSid);
}

struct AccessEntry {
    PSID sid { nullptr };
    DWORD access { 0 };
};

static ErrorOr<ByteBuffer> access_control_list(ReadonlySpan<AccessEntry> entries)
{
    DWORD acl_size = sizeof(ACL);
    for (auto const& entry : entries)
        acl_size += sizeof(ACCESS_ALLOWED_ACE) - sizeof(DWORD) + GetLengthSid(entry.sid);
    auto acl_storage = TRY(ByteBuffer::create_zeroed(acl_size));
    auto* acl = reinterpret_cast<PACL>(acl_storage.data());
    if (!InitializeAcl(acl, acl_size, ACL_REVISION))
        return Error::from_windows_error();
    for (auto const& entry : entries) {
        if (!AddAccessAllowedAce(acl, ACL_REVISION, entry.access, entry.sid))
            return Error::from_windows_error();
    }
    return acl_storage;
}

// What the renderer creates admits the user (so the browser can manage it), the system, and the renderer itself by its
// unique SID. Another renderer has the user's SID too, but its token must also pass with one of its restricting SIDs,
// and none of those is in here, so it cannot open this renderer's process, threads or other objects. The token itself
// admits the renderer only to query and lower it, as the renderer does once it runs.
static ErrorOr<void> admit_renderer_to_its_objects(HANDLE token, PSID user, PSID renderer, PSID package)
{
    auto system = TRY(well_known_sid(WinLocalSystemSid));

    // NB: A process in an AppContainer passes an access check only with an entry for its package as well.
    AccessEntry const default_entries[] = {
        { user, GENERIC_ALL },
        { system.data(), GENERIC_ALL },
        { renderer, GENERIC_ALL },
        { package, GENERIC_ALL },
    };
    auto default_acl = TRY(access_control_list(default_entries));
    TOKEN_DEFAULT_DACL default_dacl {};
    default_dacl.DefaultDacl = reinterpret_cast<PACL>(default_acl.data());
    if (!SetTokenInformation(token, TokenDefaultDacl, &default_dacl, sizeof(default_dacl)))
        return Error::from_windows_error();

    AccessEntry const token_entries[] = {
        { user, TOKEN_ALL_ACCESS },
        { system.data(), TOKEN_ALL_ACCESS },
        { renderer, TOKEN_QUERY | TOKEN_QUERY_SOURCE | TOKEN_ADJUST_DEFAULT | TOKEN_ADJUST_PRIVILEGES | TOKEN_DUPLICATE | TOKEN_IMPERSONATE | READ_CONTROL },
        { package, TOKEN_QUERY | TOKEN_QUERY_SOURCE | TOKEN_ADJUST_DEFAULT | TOKEN_ADJUST_PRIVILEGES | TOKEN_DUPLICATE | TOKEN_IMPERSONATE | READ_CONTROL },
    };
    auto token_acl = TRY(access_control_list(token_entries));
    if (auto error = SetSecurityInfo(token, SE_KERNEL_OBJECT, DACL_SECURITY_INFORMATION, nullptr, nullptr, reinterpret_cast<PACL>(token_acl.data()), nullptr); error != ERROR_SUCCESS)
        return Error::from_windows_error(error);
    return {};
}

// A renderer runs as the user, but at low integrity, with no privileges and with the groups that grant administrative
// rights kept only to deny access. Low integrity keeps it from writing to the user's files and registry, from opening
// the browser or other processes of the user, and from sending messages to their windows.
//
// Low integrity alone still lets a process read whatever the user may read. So the token is also restricted: every
// access must pass a second time with its restricting SIDs alone, which are Everyone, Users, RESTRICTED and a SID of
// its own. Those read Windows, its program files and the parts of the registry that every user may read, but none of
// the user's files, which admit only the user (the browser's profile, documents, downloads). A renderer whose program
// folders cannot be made readable that way does not start: a renderer never runs without the restricted token.
// https://learn.microsoft.com/en-us/windows/win32/secauthz/restricted-tokens
//
// Neither keeps a process from the network, though: sockets admit every user. So the restricted token goes into an
// AppContainer of its own, without capabilities, as Chromium's lowbox token does. Windows then lets it reach neither the
// network nor the loopback interface, and every access must pass a third time, with an entry for its package or for
// all packages. Windows and its fonts have those; the browser's own folders get one (see
// let_restricted_renderers_read_folder()).
// https://learn.microsoft.com/en-us/windows/win32/secauthz/implementing-an-appcontainer
using NtCreateLowBoxTokenFunction = LONG(NTAPI*)(PHANDLE, HANDLE, ACCESS_MASK, void*, PSID, ULONG, PSID_AND_ATTRIBUTES, ULONG, HANDLE*);
using DeriveAppContainerSidFunction = HRESULT(WINAPI*)(PCWSTR, PSID*);

// An AppContainer SID that no other process has, so that renderers cannot open each other's objects as packages either.
static ErrorOr<Vector<u8>> unique_package_sid()
{
    static auto derive = [] {
        auto* userenv = LoadLibraryExW(L"userenv.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        return userenv ? reinterpret_cast<DeriveAppContainerSidFunction>(GetProcAddress(userenv, "DeriveAppContainerSidFromAppContainerName")) : nullptr;
    }();
    if (!derive)
        return Error::from_string_literal("DeriveAppContainerSidFromAppContainerName is not available");

    auto name = ByteString::formatted("Dumango.Renderer.{:016x}{:016x}", get_random<u64>(), get_random<u64>());
    Vector<wchar_t> wide_name;
    for (auto c : name)
        wide_name.append(static_cast<wchar_t>(c));
    wide_name.append(0);

    PSID sid = nullptr;
    if (FAILED(derive(wide_name.data(), &sid)))
        return Error::from_string_literal("Could not derive an AppContainer SID");
    ScopeGuard free_sid = [&] { FreeSid(sid); };
    Vector<u8> result;
    result.resize(GetLengthSid(sid));
    if (!CopySid(static_cast<DWORD>(result.size()), result.data(), sid))
        return Error::from_windows_error();
    return result;
}

static ErrorOr<HANDLE> create_lowbox_token(HANDLE restricted_token, PSID package)
{
    static auto create = [] {
        auto* ntdll = GetModuleHandleW(L"ntdll.dll");
        return ntdll ? reinterpret_cast<NtCreateLowBoxTokenFunction>(GetProcAddress(ntdll, "NtCreateLowBoxToken")) : nullptr;
    }();
    if (!create)
        return Error::from_string_literal("NtCreateLowBoxToken is not available");

    struct {
        ULONG length;
        HANDLE root_directory;
        void* object_name;
        ULONG attributes;
        void* security_descriptor;
        void* security_quality_of_service;
    } object_attributes { sizeof(object_attributes), nullptr, nullptr, 0, nullptr, nullptr };

    HANDLE token = nullptr;
    if (auto status = create(&token, restricted_token, TOKEN_ALL_ACCESS, &object_attributes, package, 0, nullptr, 0, nullptr); status < 0)
        return Error::from_string_literal("NtCreateLowBoxToken failed");
    return token;
}

static ErrorOr<HANDLE> create_renderer_token()
{
    HANDLE process_token = nullptr;
    // NB: The new token's handle has the access of this one, and changing the token's own security needs WRITE_DAC.
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_DUPLICATE | TOKEN_QUERY | TOKEN_ASSIGN_PRIMARY | TOKEN_ADJUST_DEFAULT | READ_CONTROL | WRITE_DAC, &process_token))
        return Error::from_windows_error();
    ScopeGuard close_process_token = [&] { CloseHandle(process_token); };

    // A group that the token lacks is ignored, so these also cover a browser that runs elevated.
    auto administrators = TRY(well_known_sid(WinBuiltinAdministratorsSid));
    auto local_administrator = TRY(well_known_sid(WinLocalAccountAndAdministratorSid));
    auto power_users = TRY(well_known_sid(WinBuiltinPowerUsersSid));
    SID_AND_ATTRIBUTES groups_to_deny[] = {
        { administrators.data(), 0 },
        { local_administrator.data(), 0 },
        { power_users.data(), 0 },
    };

    auto everyone = TRY(well_known_sid(WinWorldSid));
    auto users = TRY(well_known_sid(WinBuiltinUsersSid));
    auto restricted = TRY(well_known_sid(WinRestrictedCodeSid));
    auto renderer = TRY(unique_sid());
    SID_AND_ATTRIBUTES restricting_sids[] = {
        { everyone.data(), 0 },
        { users.data(), 0 },
        { restricted.data(), 0 },
        { renderer.data(), 0 },
    };

    HANDLE token = nullptr;
    if (!CreateRestrictedToken(process_token, DISABLE_MAX_PRIVILEGE, 3, groups_to_deny, 0, nullptr,
            4, restricting_sids, &token))
        return Error::from_windows_error();
    ArmedScopeGuard close_token = [&] { CloseHandle(token); };

    TRY(set_low_integrity(token));

    auto package = TRY(unique_package_sid());
    HANDLE lowbox_token = TRY(create_lowbox_token(token, package.data()));
    ArmedScopeGuard close_lowbox_token = [&] { CloseHandle(lowbox_token); };

    auto user = TRY(token_information(process_token, TokenUser));
    TRY(admit_renderer_to_its_objects(lowbox_token, reinterpret_cast<TOKEN_USER*>(user.data())->User.Sid, renderer.data(), package.data()));

    close_lowbox_token.disarm();
    return lowbox_token;
}

static ErrorOr<DWORD> token_integrity_level(HANDLE token)
{
    auto buffer = TRY(token_information(token, TokenIntegrityLevel));
    auto const& label = *reinterpret_cast<TOKEN_MANDATORY_LABEL const*>(buffer.data());
    auto sub_authority_count = *GetSidSubAuthorityCount(label.Label.Sid);
    if (sub_authority_count == 0)
        return Error::from_string_literal("The integrity label has no level");
    return *GetSidSubAuthority(label.Label.Sid, sub_authority_count - 1);
}

// The network service runs as the user with no privileges and with the groups that grant administrative rights kept
// only to deny access, so a compromised one cannot use rights of an elevated browser. It keeps medium integrity, since
// it writes the disk cache in the profile, but never more, so it cannot write where only an elevated process may.
static ErrorOr<HANDLE> create_network_service_token()
{
    HANDLE process_token = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_DUPLICATE | TOKEN_QUERY | TOKEN_ASSIGN_PRIMARY | TOKEN_ADJUST_DEFAULT, &process_token))
        return Error::from_windows_error();
    ScopeGuard close_process_token = [&] { CloseHandle(process_token); };

    auto administrators = TRY(well_known_sid(WinBuiltinAdministratorsSid));
    auto local_administrator = TRY(well_known_sid(WinLocalAccountAndAdministratorSid));
    auto power_users = TRY(well_known_sid(WinBuiltinPowerUsersSid));
    SID_AND_ATTRIBUTES groups_to_deny[] = {
        { administrators.data(), 0 },
        { local_administrator.data(), 0 },
        { power_users.data(), 0 },
    };

    HANDLE token = nullptr;
    if (!CreateRestrictedToken(process_token, DISABLE_MAX_PRIVILEGE, 3, groups_to_deny, 0, nullptr, 0, nullptr, &token))
        return Error::from_windows_error();
    ArmedScopeGuard close_token = [&] { CloseHandle(token); };

    if (TRY(token_integrity_level(token)) > SECURITY_MANDATORY_MEDIUM_RID)
        TRY(set_integrity(token, WinMediumLabelSid));

    close_token.disarm();
    return token;
}

static ErrorOr<Vector<wchar_t>> wide_path(StringView path)
{
    auto length = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, path.characters_without_null_termination(), static_cast<int>(path.length()), nullptr, 0);
    if (length <= 0)
        return Error::from_windows_error();
    Vector<wchar_t> result;
    TRY(result.try_resize(static_cast<size_t>(length) + 1));
    if (MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, path.characters_without_null_termination(), static_cast<int>(path.length()), result.data(), length) != length)
        return Error::from_windows_error();
    result[static_cast<size_t>(length)] = 0;
    return result;
}

// Whether the restricted token may read and list the folder, as Windows decides it, with the folder's own security.
static ErrorOr<bool> token_may_read_folder(HANDLE token, Vector<wchar_t> const& folder)
{
    auto const* name = folder.data();
    DWORD size = 0;
    SECURITY_INFORMATION information = OWNER_SECURITY_INFORMATION | GROUP_SECURITY_INFORMATION | DACL_SECURITY_INFORMATION | LABEL_SECURITY_INFORMATION;
    GetFileSecurityW(name, information, nullptr, 0, &size);
    if (size == 0)
        return Error::from_windows_error();
    auto descriptor = TRY(ByteBuffer::create_zeroed(size));
    if (!GetFileSecurityW(name, information, descriptor.data(), size, &size))
        return Error::from_windows_error();

    HANDLE identification_token = nullptr;
    if (!DuplicateToken(token, SecurityIdentification, &identification_token))
        return Error::from_windows_error();
    ScopeGuard close_identification_token = [&] { CloseHandle(identification_token); };

    GENERIC_MAPPING mapping { FILE_GENERIC_READ, FILE_GENERIC_WRITE, FILE_GENERIC_EXECUTE, FILE_ALL_ACCESS };
    DWORD desired_access = FILE_GENERIC_READ | FILE_GENERIC_EXECUTE;
    MapGenericMask(&desired_access, &mapping);
    PRIVILEGE_SET privileges {};
    DWORD privileges_size = sizeof(privileges);
    DWORD granted_access = 0;
    BOOL access_status = FALSE;
    if (!AccessCheck(descriptor.data(), identification_token, desired_access, &mapping, &privileges, &privileges_size, &granted_access, &access_status))
        return Error::from_windows_error();
    return access_status != FALSE;
}

// Lets restricted renderers read the folder and what it holds, as programs installed for all users can be read anyway.
// Only the owner of a folder (the user, for a program installed in their profile) can do this.
static ErrorOr<void> let_restricted_renderers_read_folder(Vector<wchar_t> const& folder)
{
    auto const* name = folder.data();
    PACL dacl = nullptr;
    PSECURITY_DESCRIPTOR descriptor = nullptr;
    if (auto error = GetNamedSecurityInfoW(name, SE_FILE_OBJECT, DACL_SECURITY_INFORMATION, nullptr, nullptr, &dacl, nullptr, &descriptor); error != ERROR_SUCCESS)
        return Error::from_windows_error(error);
    ScopeGuard free_descriptor = [&] { LocalFree(descriptor); };

    // RESTRICTED for the restricted token's second check, and all application packages for the AppContainer's third.
    auto restricted = TRY(well_known_sid(WinRestrictedCodeSid));
    auto all_packages = TRY(well_known_sid(WinBuiltinAnyPackageSid));
    EXPLICIT_ACCESS_W access[2] {};
    PSID const trustees[] = { restricted.data(), all_packages.data() };
    for (size_t i = 0; i < 2; ++i) {
        access[i].grfAccessPermissions = GENERIC_READ | GENERIC_EXECUTE;
        access[i].grfAccessMode = GRANT_ACCESS;
        access[i].grfInheritance = SUB_CONTAINERS_AND_OBJECTS_INHERIT;
        access[i].Trustee.TrusteeForm = TRUSTEE_IS_SID;
        access[i].Trustee.TrusteeType = TRUSTEE_IS_WELL_KNOWN_GROUP;
        access[i].Trustee.ptstrName = reinterpret_cast<LPWSTR>(trustees[i]);
    }

    PACL new_dacl = nullptr;
    if (auto error = SetEntriesInAclW(2, access, dacl, &new_dacl); error != ERROR_SUCCESS)
        return Error::from_windows_error(error);
    ScopeGuard free_new_dacl = [&] { LocalFree(new_dacl); };
    if (auto error = SetNamedSecurityInfoW(const_cast<LPWSTR>(name), SE_FILE_OBJECT, DACL_SECURITY_INFORMATION, nullptr, nullptr, new_dacl, nullptr); error != ERROR_SUCCESS)
        return Error::from_windows_error(error);
    return {};
}

// Whether a restricted token can read every folder the renderer reads from, after making them readable where needed.
static bool restricted_renderers_can_read(HANDLE token, Vector<ByteString> const& folders)
{
    for (auto const& folder : folders) {
        if (folder.is_empty())
            continue;
        auto path = wide_path(folder);
        if (path.is_error())
            return false;
        auto may_read = token_may_read_folder(token, path.value());
        if (!may_read.is_error() && may_read.value())
            continue;
        if (auto result = let_restricted_renderers_read_folder(path.value()); result.is_error()) {
            dbgln("Process::spawn: Could not let restricted renderers read {}: {}", folder, result.error());
            return false;
        }
        may_read = token_may_read_folder(token, path.value());
        if (may_read.is_error() || !may_read.value())
            return false;
    }
    return true;
}

// The job keeps a renderer from starting processes, from the windows and USER objects of processes outside it, from the
// clipboard, global atoms and system settings, and from logging the user off. The browser gives it what it needs.
enum class MayUseWindowsOfOtherProcesses : u8 {
    No,
    Yes,
};

static ErrorOr<void> confine_processes_of_job(HANDLE job, JOBOBJECT_EXTENDED_LIMIT_INFORMATION& limits, MayUseWindowsOfOtherProcesses may_use_windows_of_other_processes)
{
    limits.BasicLimitInformation.LimitFlags |= JOB_OBJECT_LIMIT_ACTIVE_PROCESS | JOB_OBJECT_LIMIT_DIE_ON_UNHANDLED_EXCEPTION;
    limits.BasicLimitInformation.ActiveProcessLimit = 1;

    JOBOBJECT_BASIC_UI_RESTRICTIONS ui_restrictions {};
    ui_restrictions.UIRestrictionsClass = JOB_OBJECT_UILIMIT_DESKTOP
        | JOB_OBJECT_UILIMIT_DISPLAYSETTINGS
        | JOB_OBJECT_UILIMIT_EXITWINDOWS
        | JOB_OBJECT_UILIMIT_GLOBALATOMS
        | JOB_OBJECT_UILIMIT_HANDLES
        | JOB_OBJECT_UILIMIT_READCLIPBOARD
        | JOB_OBJECT_UILIMIT_WRITECLIPBOARD
        | JOB_OBJECT_UILIMIT_SYSTEMPARAMETERS;
    // NB: The compositor presents into the browser's window, which belongs to a process outside its job.
    if (may_use_windows_of_other_processes == MayUseWindowsOfOtherProcesses::Yes)
        ui_restrictions.UIRestrictionsClass &= ~JOB_OBJECT_UILIMIT_HANDLES;
    if (!SetInformationJobObject(job, JobObjectBasicUIRestrictions, &ui_restrictions, sizeof(ui_restrictions)))
        return Error::from_windows_error();
    return {};
}

// The jobs of the children that end together with this process. Windows ends the processes of such a job once its last
// handle is closed, and it closes our handles however this process ends, even if it is killed or crashes.
static MutexProtected<Vector<HANDLE>>& jobs_that_end_with_this_process()
{
    static NeverDestroyed<MutexProtected<Vector<HANDLE>>> jobs;
    return *jobs;
}

static ErrorOr<void> keep_job_until_this_process_ends(HANDLE job)
{
    return jobs_that_end_with_this_process().with_locked([&](auto& jobs) -> ErrorOr<void> {
        // A job without processes is of no more use. It is the job that counts and not the child it was made for, as
        // that may have started processes of its own that still run.
        jobs.remove_all_matching([](HANDLE other_job) {
            JOBOBJECT_BASIC_ACCOUNTING_INFORMATION accounting {};
            if (!QueryInformationJobObject(other_job, JobObjectBasicAccountingInformation, &accounting, sizeof(accounting), nullptr) || accounting.ActiveProcesses != 0)
                return false;
            CloseHandle(other_job);
            return true;
        });
        TRY(jobs.try_append(job));
        return {};
    });
}

ErrorOr<Process> Process::spawn(ProcessSpawnOptions const& options)
{
    // FIXME: Pass a custom environment to CreateProcess.
    VERIFY(!options.environment.has_value());

    // The child inherits only the handles listed for it, as posix_spawn's file actions give a child only the
    // descriptors they name, so a handle passed to one child never reaches another spawned meanwhile.
    Vector<HANDLE> inherited_handles;
    Vector<HANDLE> handles_to_make_uninheritable;
    Vector<HANDLE> duplicates_to_close;
    ScopeGuard clean_up_handles = [&] {
        for (auto* handle : handles_to_make_uninheritable)
            SetHandleInformation(handle, HANDLE_FLAG_INHERIT, 0);
        for (auto* handle : duplicates_to_close)
            CloseHandle(handle);
    };

    Array<HANDLE, 3> standard_handles { GetStdHandle(STD_INPUT_HANDLE), GetStdHandle(STD_OUTPUT_HANDLE), GetStdHandle(STD_ERROR_HANDLE) };
    // The standard descriptor numbers are this process's own standard handles, which all share one value where it has
    // none, so an action takes the first matching stream that no earlier action took.
    Array<int, 3> standard_fds { STDIN_FILENO, STDOUT_FILENO, STDERR_FILENO };
    Array<bool, 3> standard_handle_is_redirected {};
    for (auto const& file_action : options.file_actions) {
        TRY(file_action.visit(
            [&](FileAction::DupFd const& action) -> ErrorOr<void> {
                auto handle = to_handle(action.write_fd);
                for (size_t index : { 1uz, 2uz, 0uz }) {
                    if (action.fd != standard_fds[index] || standard_handle_is_redirected[index])
                        continue;
                    standard_handles[index] = handle;
                    standard_handle_is_redirected[index] = true;
                    return {};
                }
                // A handle cannot be renumbered, but an inherited handle keeps its value in the child.
                if (action.fd != action.write_fd)
                    return Error::from_string_literal("A handle can only reach a child process under its own value");
                if (inherited_handles.contains_slow(handle))
                    return {};
                DWORD flags = 0;
                if (!GetHandleInformation(handle, &flags))
                    return Error::from_windows_error();
                if (!(flags & HANDLE_FLAG_INHERIT)) {
                    if (!SetHandleInformation(handle, HANDLE_FLAG_INHERIT, HANDLE_FLAG_INHERIT))
                        return Error::from_windows_error();
                    handles_to_make_uninheritable.append(handle);
                }
                TRY(inherited_handles.try_append(handle));
                return {};
            },
            [](auto const&) -> ErrorOr<void> {
                return Error::from_string_literal("This file action is not supported on Windows");
            }));
    }

    // The child finds its standard handles in its startup info, so each is passed as a duplicate that is inheritable
    // for this spawn alone.
    bool has_standard_handles = false;
    for (auto& handle : standard_handles) {
        if (!handle || handle == INVALID_HANDLE_VALUE)
            continue;
        handle = TRY(duplicate_inheritable_handle(handle));
        TRY(duplicates_to_close.try_append(handle));
        TRY(inherited_handles.try_append(handle));
        has_standard_handles = true;
    }

    StringBuilder builder;
    if (!options.search_for_executable_in_path && !options.executable.find_any_of("\\/:"sv).has_value())
        builder.appendff("\"./{}\" ", options.executable);
    else
        builder.appendff("\"{}\" ", options.executable);

    for (auto arg : options.arguments)
        builder.appendff("\"{}\" ", arg);

    builder.append('\0');
    ByteBuffer command_line = TRY(builder.to_byte_buffer());

    STARTUPINFOEXA startup_info = {};
    startup_info.StartupInfo.cb = sizeof(startup_info);
    if (has_standard_handles) {
        startup_info.StartupInfo.dwFlags |= STARTF_USESTDHANDLES;
        startup_info.StartupInfo.hStdInput = standard_handles[0];
        startup_info.StartupInfo.hStdOutput = standard_handles[1];
        startup_info.StartupInfo.hStdError = standard_handles[2];
    }

    // A renderer is confined from its first instruction on: the restricted token, the job, the mitigations and the
    // child process policy all apply before it runs, so nothing it does at start-up escapes them.
    HANDLE renderer_token = nullptr;
    HANDLE job = nullptr;
    ScopeGuard close_confinement_handles = [&] {
        if (renderer_token)
            CloseHandle(renderer_token);
        if (job)
            CloseHandle(job);
    };
    // A renderer that could read the user's files is no longer confined, so one whose program cannot be read with the
    // restricted token does not start at all.
    VERIFY(static_cast<int>(options.confine_as_renderer) + static_cast<int>(options.confine_as_network_service) + static_cast<int>(options.confine_as_gpu_service) <= 1);
    bool const is_confined = options.confine_as_renderer || options.confine_as_network_service || options.confine_as_gpu_service;
    if (options.confine_as_renderer) {
        renderer_token = TRY(create_renderer_token());
        if (!restricted_renderers_can_read(renderer_token, options.folders_a_confined_process_reads)) {
            dbgln("Process::spawn: {} cannot read its program with a restricted token, so it does not start", options.executable);
            return Error::from_string_literal("The renderer's program cannot be read with its restricted token");
        }
    } else if (options.confine_as_network_service || options.confine_as_gpu_service) {
        renderer_token = TRY(create_network_service_token());
    }
    if (is_confined || options.die_with_parent) {
        job = CreateJobObjectW(nullptr, nullptr);
        if (!job)
            return Error::from_windows_error();
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits {};
        if (is_confined)
            TRY(confine_processes_of_job(job, limits, options.confine_as_gpu_service ? MayUseWindowsOfOtherProcesses::Yes : MayUseWindowsOfOtherProcesses::No));
        if (options.die_with_parent)
            limits.BasicLimitInformation.LimitFlags |= JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        if (!SetInformationJobObject(job, JobObjectExtendedLimitInformation, &limits, sizeof(limits)))
            return Error::from_windows_error();
    }

    DWORD64 mitigation_policy = renderer_mitigation_policy;
    DWORD child_process_policy = PROCESS_CREATION_CHILD_PROCESS_RESTRICTED;

    PROCESS_INFORMATION process_info = {};
    auto create_process = [&](bool with_mitigations) -> BOOL {
        size_t attribute_count = (inherited_handles.is_empty() ? 0 : 1) + (job ? 1 : 0) + (with_mitigations ? 2 : 0);

        ByteBuffer attribute_list_storage;
        startup_info.lpAttributeList = nullptr;
        if (attribute_count > 0) {
            SIZE_T attribute_list_size = 0;
            InitializeProcThreadAttributeList(nullptr, attribute_count, 0, &attribute_list_size);
            auto storage = ByteBuffer::create_zeroed(attribute_list_size);
            if (storage.is_error()) {
                SetLastError(ERROR_NOT_ENOUGH_MEMORY);
                return FALSE;
            }
            attribute_list_storage = storage.release_value();
            startup_info.lpAttributeList = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(attribute_list_storage.data());
            if (!InitializeProcThreadAttributeList(startup_info.lpAttributeList, attribute_count, 0, &attribute_list_size)) {
                startup_info.lpAttributeList = nullptr;
                return FALSE;
            }
        }
        ScopeGuard delete_attribute_list = [&] {
            if (startup_info.lpAttributeList)
                DeleteProcThreadAttributeList(startup_info.lpAttributeList);
            startup_info.lpAttributeList = nullptr;
        };

        if (!inherited_handles.is_empty()
            && !UpdateProcThreadAttribute(startup_info.lpAttributeList, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, static_cast<void*>(inherited_handles.data()), inherited_handles.size() * sizeof(HANDLE), nullptr, nullptr))
            return FALSE;
        // Windows creates the process inside its job. Were it to join only later, it could stay behind, suspended or
        // unconfined, if this process ended in between.
        if (job && !UpdateProcThreadAttribute(startup_info.lpAttributeList, 0, PROC_THREAD_ATTRIBUTE_JOB_LIST, &job, sizeof(job), nullptr, nullptr))
            return FALSE;
        if (with_mitigations) {
            if (!UpdateProcThreadAttribute(startup_info.lpAttributeList, 0, PROC_THREAD_ATTRIBUTE_MITIGATION_POLICY, &mitigation_policy, sizeof(mitigation_policy), nullptr, nullptr))
                return FALSE;
            if (!UpdateProcThreadAttribute(startup_info.lpAttributeList, 0, PROC_THREAD_ATTRIBUTE_CHILD_PROCESS_POLICY, &child_process_policy, sizeof(child_process_policy), nullptr, nullptr))
                return FALSE;
        }

        DWORD creation_flags = EXTENDED_STARTUPINFO_PRESENT | (options.new_process_group ? CREATE_NEW_PROCESS_GROUP : 0);
        // A console program that cannot use its parent's console gets one from a conhost.exe that Windows starts as its
        // child, which the child process policy forbids, so the renderer would die while it loads (STATUS_DLL_INIT_FAILED).
        // It needs no console: its output reaches the browser through the standard handles it is given.
        if (is_confined)
            creation_flags |= DETACHED_PROCESS;
        // The other helpers are console programs too. Started by the browser's window, which has no console, each would
        // open an empty console window of its own beside the browser.
        else if (!GetConsoleWindow())
            creation_flags |= CREATE_NO_WINDOW;
        if (!renderer_token) {
            return CreateProcessA(
                NULL,
                (char*)command_line.data(),
                NULL, // process security attributes
                NULL, // primary thread security attributes
                !inherited_handles.is_empty(),
                creation_flags,
                NULL, // use parent's environment
                NULL, // working directory
                &startup_info.StartupInfo,
                &process_info);
        }

        // A token that restricts our own needs no privilege to start a process with.
        return CreateProcessAsUserA(
            renderer_token,
            NULL,
            (char*)command_line.data(),
            NULL,
            NULL,
            !inherited_handles.is_empty(),
            creation_flags,
            NULL,
            NULL,
            &startup_info.StartupInfo,
            &process_info);
    };

    BOOL result = create_process(is_confined);
    // A Windows release that predates one of the mitigations refuses the whole set. The token and the job still
    // confine the process then, and they are what keeps it from the rest of the system. The process turns on what it
    // can from inside and checks the rest before it handles anything from the web.
    if (!result && is_confined && (GetLastError() == ERROR_INVALID_PARAMETER || GetLastError() == ERROR_NOT_SUPPORTED)) {
        dbgln("Process::spawn: Windows refused the exploit mitigations for {}, starting it with its restricted token and job alone", options.executable);
        result = create_process(false);
    }

    if (!result)
        return Error::from_windows_error();

    CloseHandle(process_info.hThread);
    Process process { process_info.hProcess };

    // NB: Without die_with_parent, the job lives on with the process in it, so our handle to it can go.
    if (options.die_with_parent) {
        // If this fails, closing the job ends the process.
        TRY(keep_job_until_this_process_ends(job));
        job = nullptr;
    }

    return process;
}

ErrorOr<Process> Process::spawn(StringView path, ReadonlySpan<ByteString> arguments)
{
    return spawn({
        .executable = path,
        .arguments = arguments,
    });
}

ErrorOr<Process> Process::spawn(StringView path, ReadonlySpan<StringView> arguments)
{
    Vector<ByteString> backing_strings;
    backing_strings.ensure_capacity(arguments.size());
    for (auto argument : arguments)
        backing_strings.append(argument);

    return spawn({
        .executable = path,
        .arguments = backing_strings,
    });
}

void Process::terminate_immediately(int status)
{
    // TerminateProcess() is stronger than the CRT's _exit(), since it skips
    // DLL detach notifications and the other ExitProcess() teardown paths.
    TerminateProcess(GetCurrentProcess(), static_cast<UINT>(status));
    VERIFY_NOT_REACHED();
}

ErrorOr<void> Process::terminate_process(pid_t pid, TerminationMode mode)
{
    if (mode == TerminationMode::Graceful) {
        // There is no SIGTERM equivalent on Windows; the closest honest approximation is
        // asking every top-level window of the process to close. Console or windowless
        // processes will not observe this.
        if (!EnumWindows([](HWND hwnd, LPARAM l_param) -> BOOL {
                DWORD window_pid = 0;
                GetWindowThreadProcessId(hwnd, &window_pid);
                if (window_pid == static_cast<DWORD>(l_param))
                    PostMessage(hwnd, WM_CLOSE, 0, 0);
                return TRUE;
            },
                pid))
            return Error::from_windows_error();
        return {};
    }

    HANDLE handle = OpenProcess(PROCESS_TERMINATE, FALSE, static_cast<DWORD>(pid));
    if (!handle)
        return Error::from_windows_error();
    ScopeGuard close_handle = [&] { CloseHandle(handle); };
    if (!TerminateProcess(handle, 1))
        return Error::from_windows_error();
    return {};
}

// Get the full path of the executable file of the current process
ErrorOr<String> Process::get_name()
{
    Vector<wchar_t, MAX_PATH> path;
    path.resize(MAX_PATH);

    DWORD length = GetModuleFileNameW(NULL, path.data(), MAX_PATH);

    if (length == path.size() && GetLastError() == ERROR_INSUFFICIENT_BUFFER) {
        path.resize(UNICODE_STRING_MAX_CHARS);
        length = GetModuleFileNameW(NULL, path.data(), UNICODE_STRING_MAX_CHARS);
    }

    if (!length)
        return Error::from_windows_error();

    return MUST(Utf16View { reinterpret_cast<char16_t const*>(path.data()), length }.to_utf8());
}

ErrorOr<bool> Process::is_being_debugged()
{
    return IsDebuggerPresent();
}

// Forces the process to sleep until a debugger is attached, then breaks.
void Process::wait_for_debugger_and_break()
{
    bool print_message = true;
    for (;;) {
        if (IsDebuggerPresent()) {
            DebugBreak();
            return;
        }
        if (print_message) {
            dbgln("Process {} with pid {} is sleeping, waiting for debugger.", Process::get_name(), GetCurrentProcessId());
            print_message = false;
        }
        Sleep(100);
    }
}

pid_t Process::pid() const
{
    return GetProcessId(m_handle);
}

ErrorOr<int> Process::wait_for_termination() const
{
    auto result = WaitForSingleObject(m_handle, INFINITE);
    if (result == WAIT_FAILED)
        return Error::from_windows_error();

    DWORD exit_code = 0;
    if (!GetExitCodeProcess(m_handle, &exit_code))
        return Error::from_windows_error();

    return exit_code;
}

}
