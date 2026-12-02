/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/Optional.h>
#include <LibCore/Platform/ProcessStatistics.h>

namespace Core::Platform {

struct ProcessResourceUsage {
    u64 cpu_time_microseconds { 0 };
    u64 attributed_memory_bytes { 0 };
};

CORE_API Optional<ProcessResourceUsage> process_resource_usage(ProcessInfo const&);

// The part of the memory attributed to a process that it already freed, but that stays counted until the system takes it
// back, which it does as soon as it runs short of memory. On Linux, these are the pages freed with MADV_FREE.
// NB: Finding them takes a walk over every page of the process, tens of milliseconds for a large one, so this is not
//     for the main thread of a process that has to stay responsive.
CORE_API Optional<u64> lazily_freed_memory_bytes(pid_t);

}
