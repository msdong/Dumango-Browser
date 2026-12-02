/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/ScopeGuard.h>
#include <LibCore/Platform/ProcessResourceUsage.h>
#include <LibCore/Platform/ProcessStatistics.h>

#include <AK/Windows.h>
#include <psapi.h>

namespace Core::Platform {

static u64 to_microseconds(FILETIME const& time)
{
    ULARGE_INTEGER value;
    value.LowPart = time.dwLowDateTime;
    value.HighPart = time.dwHighDateTime;
    // NB: FILETIME counts 100-nanosecond intervals.
    return value.QuadPart / 10;
}

// The memory the process has to itself, as the Task Manager shows it, and the CPU time it used in user and kernel mode.
static Optional<ProcessResourceUsage> usage_of(pid_t pid)
{
    auto process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, static_cast<DWORD>(pid));
    if (!process)
        return {};
    ScopeGuard close_process = [&] { CloseHandle(process); };

    PROCESS_MEMORY_COUNTERS_EX counters {};
    if (!GetProcessMemoryInfo(process, reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&counters), sizeof(counters)))
        return {};

    FILETIME creation_time, exit_time, kernel_time, user_time;
    if (!GetProcessTimes(process, &creation_time, &exit_time, &kernel_time, &user_time))
        return {};

    return ProcessResourceUsage { to_microseconds(kernel_time) + to_microseconds(user_time), counters.PrivateUsage };
}

ErrorOr<void> update_process_statistics(ProcessStatistics& statistics)
{
    FILETIME idle_time, kernel_time, user_time;
    if (!GetSystemTimes(&idle_time, &kernel_time, &user_time))
        return Error::from_windows_error();

    // NB: The kernel time of the system includes its idle time.
    u64 const total_time_scheduled = to_microseconds(kernel_time) + to_microseconds(user_time);
    auto const total_time_scheduled_diff = static_cast<float>(total_time_scheduled - statistics.total_time_scheduled);
    statistics.total_time_scheduled = total_time_scheduled;

    for (auto& process : statistics.processes) {
        auto usage = usage_of(process->pid);
        if (!usage.has_value())
            continue;
        auto const time_spent_diff = static_cast<float>(usage->cpu_time_microseconds - process->time_spent_in_process);
        process->time_spent_in_process = usage->cpu_time_microseconds;
        process->cpu_percent = total_time_scheduled_diff > 0 ? time_spent_diff * 100.0f / total_time_scheduled_diff : 0.0f;
        process->memory_usage_bytes = usage->attributed_memory_bytes;
    }
    return {};
}

Optional<ProcessResourceUsage> process_resource_usage(ProcessInfo const& process)
{
    return usage_of(process.pid);
}

// NB: Windows counts the memory a process committed, and the allocator decommits the memory it frees there, so freed
//     memory does not stay counted.
Optional<u64> lazily_freed_memory_bytes(pid_t)
{
    return {};
}

}
