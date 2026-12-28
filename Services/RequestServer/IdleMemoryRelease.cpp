/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/Time.h>
#include <AK/kmalloc.h>
#include <LibCore/Platform/SystemAllocator.h>
#include <LibCore/Timer.h>
#include <RequestServer/IdleMemoryRelease.h>

namespace RequestServer {

static constexpr auto idle_time_before_release = AK::Duration::from_seconds(5);

void release_memory_once_idle()
{
    static MonotonicTime s_last_activity = MonotonicTime::now_coarse();
    static RefPtr<Core::Timer> s_timer;

    s_last_activity = MonotonicTime::now_coarse();
    if (!s_timer) {
        s_timer = Core::Timer::create_single_shot(idle_time_before_release, [] {
            // NB: Requests only note the time, since a page can make hundreds of them.
            auto idle_time = MonotonicTime::now_coarse() - s_last_activity;
            if (idle_time < idle_time_before_release) {
                s_timer->restart(idle_time_before_release - idle_time);
                return;
            }
            ak_kmalloc_collect_for_long_idle();
            Core::Platform::release_unused_system_allocator_memory();
        });
    }
    if (!s_timer->is_active())
        s_timer->restart(idle_time_before_release);
}

}
