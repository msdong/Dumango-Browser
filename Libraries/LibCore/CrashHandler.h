/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/Error.h>
#include <AK/Platform.h>
#include <LibCore/Export.h>

#if !defined(AK_OS_WINDOWS)
#    include <signal.h>
#endif

namespace Core::CrashHandler {

// Install before sandboxing. The caller owns the descriptor and must keep it
// open for the process lifetime. Only bounded native diagnostics and assertion text are written.
CORE_API ErrorOr<void> initialize(int fd);

// For a process that makes itself non-dumpable before initialize(): Its own memory can then no longer be opened for
// reading stacks, so this opens it beforehand. Does nothing where the platform does not read memory that way.
CORE_API void open_own_memory_before_hardening();

#if !defined(AK_OS_WINDOWS)
[[noreturn]] CORE_API void handle_fatal_signal(int signal, siginfo_t*, void* context);
// For a SIGSYS from the sandbox: The report carries the sandbox's description of the refused call, as the reason.
[[noreturn]] CORE_API void handle_sandbox_violation(siginfo_t*, void* context, char const* description);
#endif

}
