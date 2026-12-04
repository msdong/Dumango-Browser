/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/StdLibExtras.h>
#include <UI/Qt/BackgroundTabLoader.h>
#include <UI/Qt/Tab.h>

#include <QThread>
#include <QTimer>

namespace Ladybird {

// The tab in front gets this long to load before the others start anyway, as a page may never finish loading.
static constexpr int foreground_load_timeout_ms = 4000;
// Once the tab in front has loaded, it gets a moment to show itself before other pages compete with it.
static constexpr int pause_after_foreground_load_ms = 300;
// A tab that has not finished loading after this long no longer holds back the next one.
static constexpr int background_load_timeout_ms = 10000;
// Building a tab's view and address field takes the UI a moment, so tabs start one after another with this gap between
// them, and the window answers clicks and keys in between.
static constexpr int gap_between_tab_starts_ms = 120;

size_t BackgroundTabLoader::concurrent_loads_for(int processor_threads)
{
    return static_cast<size_t>(clamp(processor_threads / 4, 2, 4));
}

BackgroundTabLoader::BackgroundTabLoader(QObject* parent, QPointer<Tab> foreground_tab, Vector<QPointer<Tab>> queue)
    : QObject(parent)
    , m_foreground_tab(AK::move(foreground_tab))
    , m_queue(AK::move(queue))
    , m_concurrent_loads(concurrent_loads_for(QThread::idealThreadCount()))
{
}

void BackgroundTabLoader::start()
{
    if (m_queue.is_empty()) {
        finish();
        return;
    }

    QTimer::singleShot(foreground_load_timeout_ms, this, [this] { begin_background_loads(); });
    if (!m_foreground_tab || !m_foreground_tab->is_loaded())
        return;

    QObject::connect(m_foreground_tab, &Tab::loading_changed, this, [this] {
        if (!m_foreground_tab)
            return;
        if (m_foreground_tab->is_loading()) {
            m_foreground_has_started_loading = true;
            return;
        }
        if (m_foreground_has_started_loading)
            QTimer::singleShot(pause_after_foreground_load_ms, this, [this] { begin_background_loads(); });
    });
}

void BackgroundTabLoader::begin_background_loads()
{
    if (m_has_begun || m_finished)
        return;
    m_has_begun = true;
    if (m_foreground_tab)
        QObject::disconnect(m_foreground_tab, &Tab::loading_changed, this, nullptr);
    load_next_tabs();
}

void BackgroundTabLoader::load_next_tabs()
{
    m_next_start_is_scheduled = false;
    while (m_loading.size() < m_concurrent_loads && !m_queue.is_empty()) {
        auto tab = m_queue.take_first();
        // A tab that was closed needs nothing, and one the user selected in the meantime loaded then.
        if (!tab || tab->is_loaded())
            continue;

        auto generation = m_next_generation++;
        m_loading.append({ .tab = tab, .has_started_loading = false, .generation = generation });
        QObject::connect(tab, &Tab::loading_changed, this, [this, generation] {
            auto index = m_loading.find_first_index_if([&](auto const& loading) { return loading.generation == generation; });
            if (!index.has_value())
                return;
            auto& loading = m_loading[*index];
            if (!loading.tab)
                return;
            if (loading.tab->is_loading()) {
                loading.has_started_loading = true;
                return;
            }
            if (loading.has_started_loading)
                tab_did_finish(generation);
        });
        QObject::connect(tab, &QObject::destroyed, this, [this, generation] { tab_did_finish(generation); });
        QTimer::singleShot(background_load_timeout_ms, this, [this, generation] { tab_did_finish(generation); });

        tab->ensure_loaded();

        // NB: Only one tab starts at a time; the next free slot is filled after a gap.
        if (m_loading.size() < m_concurrent_loads && !m_queue.is_empty())
            schedule_next_start(gap_between_tab_starts_ms);
        break;
    }

    if (m_loading.is_empty() && m_queue.is_empty())
        finish();
}

void BackgroundTabLoader::schedule_next_start(int delay_ms)
{
    if (m_next_start_is_scheduled || m_finished)
        return;
    m_next_start_is_scheduled = true;
    QTimer::singleShot(delay_ms, this, [this] { load_next_tabs(); });
}

void BackgroundTabLoader::tab_did_finish(u64 generation)
{
    auto index = m_loading.find_first_index_if([&](auto const& loading) { return loading.generation == generation; });
    if (!index.has_value())
        return;

    if (auto tab = m_loading[*index].tab)
        QObject::disconnect(tab, nullptr, this, nullptr);
    m_loading.remove(*index);

    // The next tab starts from the event loop, so that whatever the finished page still does at its end goes first.
    schedule_next_start(0);
}

void BackgroundTabLoader::finish()
{
    if (m_finished)
        return;
    m_finished = true;
    m_queue.clear();
    deleteLater();
}

}
