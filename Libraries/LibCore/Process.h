/*
 * Copyright (c) 2021, Andreas Kling <andreas@ladybird.org>
 * Copyright (c) 2022, MacDue <macdue@dueutil.tech>
 * Copyright (c) 2023, Sam Atkins <atkinssj@serenityos.org>
 * Copyright (c) 2024, Tim Flynn <trflynn89@serenityos.org>
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/ByteString.h>
#include <AK/Forward.h>
#include <AK/Span.h>
#include <AK/String.h>
#include <AK/Vector.h>
#include <LibCore/Export.h>
#include <LibCore/File.h>

namespace Core {

namespace FileAction {

struct OpenFile {
    ByteString path;
    File::OpenMode mode = File::OpenMode::NotOpen;
    int fd = -1;
    mode_t permissions = 0600;
};

struct CloseFile {
    int fd { -1 };
};

struct DupFd {
    int write_fd { -1 };
    int fd { -1 };
};

}

struct ProcessSpawnOptions {
    StringView name {};
    ByteString executable {};
    bool search_for_executable_in_path { false };
    // On Linux and Windows, ask the kernel to terminate this process when its parent dies. On Windows, that includes the
    // processes it started itself.
    bool die_with_parent { false };
    // Start this process in a process group of its own, so that the signals a terminal sends to its foreground job,
    // such as SIGINT for Ctrl+C, do not reach it. SIGTTOU starts out blocked, so that writing to a terminal with tostop
    // set does not stop it. On Windows, the new process group only keeps Ctrl+C from it.
    bool new_process_group { false };
    ReadonlySpan<ByteString> arguments {};
    // The child's whole environment, as NAME=value strings. Without it, the child inherits the environment of this
    // process.
    Optional<Vector<ByteString>> environment {};

    using FileActionType = Variant<FileAction::OpenFile, FileAction::CloseFile, FileAction::DupFd>;
    Vector<FileActionType> file_actions {};

    // On Windows, start the process confined like a renderer: with a restricted token at low integrity, in a job that
    // keeps it from starting processes and from the windows of other processes and the clipboard, and with exploit
    // mitigations on. The spawn fails rather than start the process unconfined. Other platforms confine their helpers
    // from inside them.
    bool confine_as_renderer { false };
    // On Windows, start the network service with a token that has no privileges and keeps administrative groups only to
    // deny access, at no more than medium integrity, in a job that keeps it from starting processes and from the windows
    // of other processes and the clipboard, and with the exploit mitigations of a renderer. It keeps medium integrity,
    // as it writes the disk cache in the profile. The spawn fails rather than start it unconfined.
    bool confine_as_network_service { false };
    // On Windows, start the compositor like the network service, but in a job that leaves it the windows of other
    // processes: it draws into the browser's window. The spawn fails rather than start it unconfined.
    bool confine_as_gpu_service { false };
    // On Linux, start the process in new namespaces of its own, as a sandbox layer below the one it applies itself: a
    // user namespace, in which it holds no capabilities once it runs, a PID namespace, in which it sees no other
    // process, and, for a process that needs no network, a network namespace without any network. Where the system
    // allows no user namespaces, as Ubuntu without a profile for the browser, the process starts without them.
    enum class LinuxNamespaces : u8 {
        None,
        UserAndPID,
        UserPIDAndNetwork,
    };
    LinuxNamespaces linux_namespaces { LinuxNamespaces::None };
    // The folders that a process confined like a renderer reads from: its program and its resources. Its token only
    // reads what the users of the machine may read, so these get read access for it where they lack it.
    Vector<ByteString> folders_a_confined_process_reads {};
};

// Whether processes started with LinuxNamespaces run in namespaces of their own, or the system refused them.
CORE_API bool linux_namespaces_are_available();

class CORE_API Process {
    AK_MAKE_NONCOPYABLE(Process);

public:
    Process(Process&& other);
    Process& operator=(Process&& other);
    ~Process();

    static ErrorOr<Process> spawn(ProcessSpawnOptions const& options);

    static ErrorOr<Process> spawn(StringView path, ReadonlySpan<ByteString> arguments);
    static ErrorOr<Process> spawn(StringView path, ReadonlySpan<StringView> arguments);

    static ErrorOr<String> get_name();

    [[noreturn]] static void terminate_immediately(int status);

    enum class TerminationMode {
        Graceful,
        Forceful,
    };
    static ErrorOr<void> terminate_process(pid_t, TerminationMode);

    static void wait_for_debugger_and_break();
    static ErrorOr<bool> is_being_debugged();

    pid_t pid() const;

    ErrorOr<int> wait_for_termination() const;

private:
#ifndef AK_OS_WINDOWS
    Process(pid_t pid = -1)
        : m_pid(pid)
    {
    }

    pid_t m_pid;
#else
    Process(void* handle = 0)
        : m_handle(handle)
    {
    }

    void* m_handle;
#endif
};

}
