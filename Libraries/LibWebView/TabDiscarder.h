/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/Noncopyable.h>
#include <AK/HashMap.h>
#include <AK/HashTable.h>
#include <AK/NonnullRefPtr.h>
#include <AK/Optional.h>
#include <AK/Time.h>
#include <AK/kmalloc.h>
#include <LibCore/Forward.h>
#include <LibWebView/Export.h>
#include <LibWebView/Forward.h>

namespace WebView {

// Discards the tabs that the user doesn't see, and wouldn't miss for now, when the system is about to run out of
// memory, or once they were hidden for as long as the user's settings allow.
class WEBVIEW_API TabDiscarder {
    AK_MAKE_NONCOPYABLE(TabDiscarder);
    AK_MAKE_NONMOVABLE(TabDiscarder);

public:
    AK_ALLOC_WITH_KMALLOC;

    TabDiscarder();
    ~TabDiscarder();

    // NB: Only a hidden tab may be discarded, so the tabs are checked only while there is one.
    static void did_hide_a_tab();
    // NB: The pages kept for going back and forward go once memory runs short, also in a window with only one tab.
    static void did_keep_a_page_for_back_forward();

    // A WebContent process near its memory limit would end every tab it hosts once it passes the limit. Unloading one
    // of its hidden tabs gives it room, whether or not the process hosts other tabs too.
    static void process_is_near_memory_limit(WebContentClient&);

    // How long a tab must stay hidden before it is discarded, if hidden tabs are discarded at all.
    static Optional<AK::Duration> minimum_time_hidden_after_inactivity();

    // Whether a test asked for tabs to be unloaded within seconds, which also applies to a browser that WebDriver drives.
    static bool is_enabled_by_tests();

private:
    void check_tabs();
    void wake();
    void discard_busy_background_tabs(MonotonicTime now);
    void slow_down_busy_background_processes(MonotonicTime now, HashTable<u64> const& views_that_may_be_discarded);

    NonnullRefPtr<Core::Timer> m_timer;

    struct CpuSample {
        MonotonicTime time;
        u64 cpu_time_microseconds { 0 };
    };
    // The processor time of each hidden tab's own processes when it was first seen busy, by view ID.
    HashMap<u64, CpuSample> m_busy_since;
    // The same of each process whose tabs are all hidden, by process ID.
    HashMap<pid_t, CpuSample> m_processes_hidden_since;
};

}
