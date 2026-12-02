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
#include <AK/ScopeGuard.h>
#include <AK/String.h>
#include <AK/Utf16View.h>
#include <AK/Vector.h>
#include <AK/Windows.h>
#include <LibCore/Process.h>
#include <LibCore/System.h>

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
    | PROCESS_CREATION_MITIGATION_POLICY_IMAGE_LOAD_NO_LOW_LABEL_ALWAYS_ON;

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

// A renderer runs as the user, but at low integrity, with no privileges and with the groups that grant administrative
// rights kept only to deny access. Low integrity keeps it from writing to the user's files and registry, from opening
// the browser or other processes of the user, and from sending messages to their windows.
static ErrorOr<HANDLE> create_renderer_token()
{
    HANDLE process_token = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_DUPLICATE | TOKEN_QUERY | TOKEN_ASSIGN_PRIMARY | TOKEN_ADJUST_DEFAULT, &process_token))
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

    HANDLE token = nullptr;
    if (!CreateRestrictedToken(process_token, DISABLE_MAX_PRIVILEGE, 3, groups_to_deny, 0, nullptr, 0, nullptr, &token))
        return Error::from_windows_error();
    ArmedScopeGuard close_token = [&] { CloseHandle(token); };

    auto low_integrity = TRY(well_known_sid(WinLowLabelSid));
    TOKEN_MANDATORY_LABEL label {};
    label.Label.Sid = low_integrity.data();
    label.Label.Attributes = SE_GROUP_INTEGRITY;
    if (!SetTokenInformation(token, TokenIntegrityLevel, &label, sizeof(label) + low_integrity.size()))
        return Error::from_windows_error();

    close_token.disarm();
    return token;
}

// The job keeps a renderer from starting processes, from the windows and USER objects of processes outside it, from the
// clipboard, global atoms and system settings, and from logging the user off. The browser gives it what it needs.
static ErrorOr<HANDLE> create_renderer_job()
{
    HANDLE job = CreateJobObjectW(nullptr, nullptr);
    if (!job)
        return Error::from_windows_error();
    ArmedScopeGuard close_job = [&] { CloseHandle(job); };

    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits {};
    limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_ACTIVE_PROCESS | JOB_OBJECT_LIMIT_DIE_ON_UNHANDLED_EXCEPTION;
    limits.BasicLimitInformation.ActiveProcessLimit = 1;
    if (!SetInformationJobObject(job, JobObjectExtendedLimitInformation, &limits, sizeof(limits)))
        return Error::from_windows_error();

    JOBOBJECT_BASIC_UI_RESTRICTIONS ui_restrictions {};
    ui_restrictions.UIRestrictionsClass = JOB_OBJECT_UILIMIT_DESKTOP
        | JOB_OBJECT_UILIMIT_DISPLAYSETTINGS
        | JOB_OBJECT_UILIMIT_EXITWINDOWS
        | JOB_OBJECT_UILIMIT_GLOBALATOMS
        | JOB_OBJECT_UILIMIT_HANDLES
        | JOB_OBJECT_UILIMIT_READCLIPBOARD
        | JOB_OBJECT_UILIMIT_WRITECLIPBOARD
        | JOB_OBJECT_UILIMIT_SYSTEMPARAMETERS;
    if (!SetInformationJobObject(job, JobObjectBasicUIRestrictions, &ui_restrictions, sizeof(ui_restrictions)))
        return Error::from_windows_error();

    close_job.disarm();
    return job;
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
    HANDLE renderer_job = nullptr;
    ScopeGuard close_confinement_handles = [&] {
        if (renderer_token)
            CloseHandle(renderer_token);
        if (renderer_job)
            CloseHandle(renderer_job);
    };
    if (options.confine_as_renderer) {
        renderer_token = TRY(create_renderer_token());
        renderer_job = TRY(create_renderer_job());
    }

    DWORD64 mitigation_policy = renderer_mitigation_policy;
    DWORD child_process_policy = PROCESS_CREATION_CHILD_PROCESS_RESTRICTED;

    PROCESS_INFORMATION process_info = {};
    auto create_process = [&](bool with_mitigations) -> BOOL {
        size_t attribute_count = (inherited_handles.is_empty() ? 0 : 1) + (with_mitigations ? 2 : 0);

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
        if (with_mitigations) {
            if (!UpdateProcThreadAttribute(startup_info.lpAttributeList, 0, PROC_THREAD_ATTRIBUTE_MITIGATION_POLICY, &mitigation_policy, sizeof(mitigation_policy), nullptr, nullptr))
                return FALSE;
            if (!UpdateProcThreadAttribute(startup_info.lpAttributeList, 0, PROC_THREAD_ATTRIBUTE_CHILD_PROCESS_POLICY, &child_process_policy, sizeof(child_process_policy), nullptr, nullptr))
                return FALSE;
        }

        DWORD creation_flags = EXTENDED_STARTUPINFO_PRESENT | (options.new_process_group ? CREATE_NEW_PROCESS_GROUP : 0);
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

        // The process starts suspended, so that it is in its job before it runs. A token that restricts our own needs
        // no privilege to start a process with.
        return CreateProcessAsUserA(
            renderer_token,
            NULL,
            (char*)command_line.data(),
            NULL,
            NULL,
            !inherited_handles.is_empty(),
            creation_flags | CREATE_SUSPENDED,
            NULL,
            NULL,
            &startup_info.StartupInfo,
            &process_info);
    };

    BOOL result = create_process(options.confine_as_renderer);
    // A Windows release that predates one of the mitigations refuses the whole set. The token and the job still
    // confine the process then, and they are what keeps it from the rest of the system.
    if (!result && options.confine_as_renderer && (GetLastError() == ERROR_INVALID_PARAMETER || GetLastError() == ERROR_NOT_SUPPORTED)) {
        dbgln("Process::spawn: Windows refused the exploit mitigations for {}, starting it with its restricted token and job alone", options.executable);
        result = create_process(false);
    }

    if (!result)
        return Error::from_windows_error();

    if (renderer_job) {
        if (!AssignProcessToJobObject(renderer_job, process_info.hProcess)) {
            auto error = Error::from_windows_error();
            TerminateProcess(process_info.hProcess, 1);
            CloseHandle(process_info.hThread);
            CloseHandle(process_info.hProcess);
            return error;
        }
        // The job lives on with the process in it, so our handle to it can go.
        if (ResumeThread(process_info.hThread) == static_cast<DWORD>(-1)) {
            auto error = Error::from_windows_error();
            TerminateProcess(process_info.hProcess, 1);
            CloseHandle(process_info.hThread);
            CloseHandle(process_info.hProcess);
            return error;
        }
    }

    CloseHandle(process_info.hThread);

    return Process(process_info.hProcess);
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
