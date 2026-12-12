/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/ByteBuffer.h>
#include <AK/ScopeGuard.h>
#include <Services/WindowsConfinement.h>

#include <AK/Windows.h>

namespace WindowsConfinement {

static ErrorOr<HANDLE> open_own_token(DWORD access)
{
    HANDLE token = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), access, &token))
        return Error::from_windows_error();
    return token;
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

// NB: The privilege's LUID is fixed (SE_CHANGE_NOTIFY_PRIVILEGE in wdm.h). Looking it up by name would ask the local
//     security authority, which a process in an AppContainer cannot reach.
static ErrorOr<LUID> traverse_privilege()
{
    constexpr LONG se_change_notify_privilege = 23;
    return LUID { se_change_notify_privilege, 0 };
}

static bool is_same_luid(LUID a, LUID b)
{
    return a.LowPart == b.LowPart && a.HighPart == b.HighPart;
}

ErrorOr<u32> integrity_level()
{
    auto token = TRY(open_own_token(TOKEN_QUERY));
    ScopeGuard close_token = [&] { CloseHandle(token); };
    auto buffer = TRY(token_information(token, TokenIntegrityLevel));
    auto const& label = *reinterpret_cast<TOKEN_MANDATORY_LABEL const*>(buffer.data());
    auto sub_authority_count = *GetSidSubAuthorityCount(label.Label.Sid);
    if (sub_authority_count == 0)
        return Error::from_string_literal("The integrity label has no level");
    return static_cast<u32>(*GetSidSubAuthority(label.Label.Sid, sub_authority_count - 1));
}

ErrorOr<void> remove_privileges()
{
    auto token = TRY(open_own_token(TOKEN_QUERY | TOKEN_ADJUST_PRIVILEGES));
    ScopeGuard close_token = [&] { CloseHandle(token); };
    auto buffer = TRY(token_information(token, TokenPrivileges));
    auto& privileges = *reinterpret_cast<TOKEN_PRIVILEGES*>(buffer.data());
    auto change_notify = TRY(traverse_privilege());

    // Only the privileges to remove stay in the list, so the one to traverse folders is left as it is. A removed
    // privilege cannot be enabled again.
    DWORD removed = 0;
    for (DWORD i = 0; i < privileges.PrivilegeCount; ++i) {
        auto privilege = privileges.Privileges[i];
        if (is_same_luid(privilege.Luid, change_notify))
            continue;
        privilege.Attributes = SE_PRIVILEGE_REMOVED;
        privileges.Privileges[removed++] = privilege;
    }
    if (removed == 0)
        return {};
    privileges.PrivilegeCount = removed;

    if (!AdjustTokenPrivileges(token, FALSE, &privileges, 0, nullptr, nullptr))
        return Error::from_windows_error();
    if (GetLastError() == ERROR_NOT_ALL_ASSIGNED)
        return Error::from_string_literal("Not every privilege could be removed");
    return {};
}

ErrorOr<void> verify_no_privileges_or_administrative_groups()
{
    auto token = TRY(open_own_token(TOKEN_QUERY));
    ScopeGuard close_token = [&] { CloseHandle(token); };

    auto privileges_buffer = TRY(token_information(token, TokenPrivileges));
    auto const& privileges = *reinterpret_cast<TOKEN_PRIVILEGES const*>(privileges_buffer.data());
    auto change_notify = TRY(traverse_privilege());
    for (DWORD i = 0; i < privileges.PrivilegeCount; ++i) {
        if (!is_same_luid(privileges.Privileges[i].Luid, change_notify))
            return Error::from_string_literal("The process still holds a privilege");
    }

    BYTE administrators[SECURITY_MAX_SID_SIZE] {};
    DWORD administrators_size = sizeof(administrators);
    if (!CreateWellKnownSid(WinBuiltinAdministratorsSid, nullptr, administrators, &administrators_size))
        return Error::from_windows_error();
    auto groups_buffer = TRY(token_information(token, TokenGroups));
    auto const& groups = *reinterpret_cast<TOKEN_GROUPS const*>(groups_buffer.data());
    for (DWORD i = 0; i < groups.GroupCount; ++i) {
        auto const& group = groups.Groups[i];
        if (EqualSid(group.Sid, administrators) && (group.Attributes & SE_GROUP_ENABLED) && !(group.Attributes & SE_GROUP_USE_FOR_DENY_ONLY))
            return Error::from_string_literal("The Administrators group still grants access");
    }

    TOKEN_ELEVATION elevation {};
    DWORD size = sizeof(elevation);
    if (GetTokenInformation(token, TokenElevation, &elevation, size, &size) && elevation.TokenIsElevated) {
        // An elevated token whose administrative groups only deny is still reported as elevated, so the integrity
        // level decides.
        if (TRY(integrity_level()) > SECURITY_MANDATORY_MEDIUM_RID)
            return Error::from_string_literal("The process runs elevated");
    }
    return {};
}

ErrorOr<void> verify_cannot_start_processes()
{
    BOOL is_in_job = FALSE;
    if (!IsProcessInJob(GetCurrentProcess(), nullptr, &is_in_job))
        return Error::from_windows_error();
    if (!is_in_job)
        return Error::from_string_literal("The process is not in a job");

    // The job allows one process and the child process policy forbids any, so this must fail. It names a program that
    // every Windows has and that does nothing until it runs; it is started suspended and ended at once should it start.
    wchar_t system_folder[MAX_PATH] {};
    auto length = GetSystemDirectoryW(system_folder, MAX_PATH);
    if (length == 0 || length >= MAX_PATH - 16)
        return Error::from_windows_error();
    wchar_t command_line[MAX_PATH + 32] {};
    if (swprintf(command_line, MAX_PATH + 32, L"\"%ls\\whoami.exe\"", system_folder) < 0)
        return Error::from_string_literal("The test command line does not fit");

    STARTUPINFOW startup_info {};
    startup_info.cb = sizeof(startup_info);
    PROCESS_INFORMATION process_info {};
    if (CreateProcessW(nullptr, command_line, nullptr, nullptr, FALSE, CREATE_SUSPENDED | DETACHED_PROCESS, nullptr, nullptr, &startup_info, &process_info)) {
        TerminateProcess(process_info.hProcess, 1);
        CloseHandle(process_info.hThread);
        CloseHandle(process_info.hProcess);
        return Error::from_string_literal("The process can start other processes");
    }
    return {};
}

template<typename Policy>
static ErrorOr<Policy> mitigation(PROCESS_MITIGATION_POLICY kind)
{
    Policy policy {};
    if (!GetProcessMitigationPolicy(GetCurrentProcess(), kind, &policy, sizeof(policy)))
        return Error::from_windows_error();
    return policy;
}

ErrorOr<void> enforce_image_load_mitigations()
{
    // These repeat what the browser asked for at start-up, for a Windows release that refused the set then.
    PROCESS_MITIGATION_EXTENSION_POINT_DISABLE_POLICY extension_points {};
    extension_points.DisableExtensionPoints = 1;
    (void)SetProcessMitigationPolicy(ProcessExtensionPointDisablePolicy, &extension_points, sizeof(extension_points));

    PROCESS_MITIGATION_IMAGE_LOAD_POLICY image_load {};
    image_load.NoRemoteImages = 1;
    image_load.NoLowMandatoryLabelImages = 1;
    (void)SetProcessMitigationPolicy(ProcessImageLoadPolicy, &image_load, sizeof(image_load));

    if (!TRY(mitigation<PROCESS_MITIGATION_EXTENSION_POINT_DISABLE_POLICY>(ProcessExtensionPointDisablePolicy)).DisableExtensionPoints)
        return Error::from_string_literal("DLLs of the legacy extension points can still be loaded");
    auto image_load_now = TRY(mitigation<PROCESS_MITIGATION_IMAGE_LOAD_POLICY>(ProcessImageLoadPolicy));
    if (!image_load_now.NoRemoteImages || !image_load_now.NoLowMandatoryLabelImages)
        return Error::from_string_literal("DLLs from network shares or written at low integrity can still be loaded");
    return {};
}

bool token_is_restricted()
{
    auto token = open_own_token(TOKEN_QUERY);
    if (token.is_error())
        return false;
    ScopeGuard close_token = [&] { CloseHandle(token.value()); };
    return IsTokenRestricted(token.value());
}

bool token_is_app_container()
{
    auto token = open_own_token(TOKEN_QUERY);
    if (token.is_error())
        return false;
    ScopeGuard close_token = [&] { CloseHandle(token.value()); };
    DWORD is_app_container = 0;
    DWORD size = 0;
    if (!GetTokenInformation(token.value(), TokenIsAppContainer, &is_app_container, sizeof(is_app_container), &size))
        return false;
    return is_app_container != 0;
}

ErrorOr<void> verify_medium_integrity_confinement()
{
    TRY(remove_privileges());
    TRY(enforce_image_load_mitigations());
    if (TRY(integrity_level()) > SECURITY_MANDATORY_MEDIUM_RID)
        return Error::from_string_literal("The helper runs above medium integrity");
    TRY(verify_no_privileges_or_administrative_groups());
    TRY(verify_cannot_start_processes());
    return {};
}

}
