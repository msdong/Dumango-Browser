/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/StdLibExtras.h>
#include <AK/Types.h>
#include <LibCore/Platform/MemoryPressure.h>

#include <AK/Windows.h>

namespace Core::Platform {

// Windows tells how much physical memory is free for new allocations without paging. As on Linux, the system is about
// to run out once a twentieth of all memory is left (200 MiB to 1 GiB), and runs short once a seventh is (600 MiB to
// 4 GiB).
static constexpr u64 critical_available_memory_percent = 5;
static constexpr u64 minimum_critical_available_memory = 200 * MiB;
static constexpr u64 maximum_critical_available_memory = 1 * GiB;
static constexpr u64 warning_available_memory_percent = 15;
static constexpr u64 minimum_warning_available_memory = 600 * MiB;
static constexpr u64 maximum_warning_available_memory = 4 * GiB;

MemoryPressure system_memory_pressure()
{
    MEMORYSTATUSEX status {};
    status.dwLength = sizeof(status);
    if (!GlobalMemoryStatusEx(&status) || status.ullTotalPhys == 0)
        return MemoryPressure::Normal;

    u64 total = status.ullTotalPhys;
    u64 available = status.ullAvailPhys;
    if (available <= clamp(total / 100 * critical_available_memory_percent, minimum_critical_available_memory, maximum_critical_available_memory))
        return MemoryPressure::Critical;
    if (available <= clamp(total / 100 * warning_available_memory_percent, minimum_warning_available_memory, maximum_warning_available_memory))
        return MemoryPressure::Warning;
    return MemoryPressure::Normal;
}

}
