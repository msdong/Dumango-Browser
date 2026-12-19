/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/Vector.h>
#include <LibCore/Platform/MemoryPressure.h>
#include <LibWebView/Settings.h>
#include <QObject>
#include <QPointer>

namespace Ladybird {

class Tab;

// Loads the tabs that a restored session wants loaded but that nobody looks at yet, such as pinned tabs, once the tab
// the user looks at has loaded. Only a few load at the same time, and each next one starts once one of them has
// finished, so that the page in front gets the machine first and the start does not launch dozens of pages at once.
// Tabs load in the background only while the system has memory to spare, and with the maximum memory saver only those
// of the sites the user keeps active: the others load once selected.
class BackgroundTabLoader final : public QObject {
public:
    enum class Decision : u8 {
        Load,
        Skip,
        StopLoading,
    };
    // Whether a tab of a restored session loads before the user looks at it.
    static Decision decide(WebView::MemorySaverMode, bool site_is_kept_active, bool is_pinned, Core::Platform::MemoryPressure);

    // How many tabs load at the same time, for a machine with the given number of processor threads.
    static size_t concurrent_loads_for(int processor_threads);

    BackgroundTabLoader(QObject* parent, QPointer<Tab> foreground_tab, Vector<QPointer<Tab>> queue);

    void start();
    bool is_finished() const { return m_finished; }

private:
    struct LoadingTab {
        QPointer<Tab> tab;
        bool has_started_loading { false };
        u64 generation { 0 };
    };

    void begin_background_loads();
    void load_next_tabs();
    void tab_did_finish(u64 generation);
    void schedule_next_start(int delay_ms);
    void finish();

    QPointer<Tab> m_foreground_tab;
    Vector<QPointer<Tab>> m_queue;
    Vector<LoadingTab> m_loading;
    size_t m_concurrent_loads { 2 };
    u64 m_next_generation { 1 };
    bool m_foreground_has_started_loading { false };
    bool m_has_begun { false };
    bool m_next_start_is_scheduled { false };
    bool m_finished { false };
};

}
