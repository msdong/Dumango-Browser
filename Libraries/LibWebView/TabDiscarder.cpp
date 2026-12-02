/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <LibCore/Platform/MemoryPressure.h>
#include <LibCore/Timer.h>
#include <AK/StringView.h>
#include <LibWebView/Application.h>
#include <LibWebView/Settings.h>
#include <stdlib.h>
#include <string.h>
#include <LibWebView/TabDiscarder.h>
#include <LibWebView/ViewImplementation.h>

namespace WebView {

// NB: While the system has memory to spare, hidden tabs are looked at rarely, so that the browser wakes up seldom; once it
//     runs short, often enough to free memory before the system ends processes.
static constexpr auto check_interval = AK::Duration::from_seconds(30);
static constexpr auto check_interval_under_memory_pressure = AK::Duration::from_seconds(5);

// A tab that the user saw a short while ago is likely to be one they come back to soon. The maximum memory saver gives
// that up sooner, as its user asked for memory over keeping tabs loaded.
static constexpr auto minimum_time_hidden_under_memory_pressure = AK::Duration::from_seconds(10 * 60);
static constexpr auto minimum_time_hidden_under_memory_pressure_with_maximum_saver = AK::Duration::from_seconds(2 * 60);

static TabDiscarder* s_the;

// NB: Tests set DUMANGO_TEST_DISCARD_HIDDEN_TABS_AFTER_SECONDS to see tabs unloaded within seconds, also in a browser
//     that WebDriver drives with its UI shown.
static Optional<AK::Duration> test_time_hidden_until_discarded()
{
    static Optional<AK::Duration> s_duration = [] -> Optional<AK::Duration> {
        auto const* value = getenv("DUMANGO_TEST_DISCARD_HIDDEN_TABS_AFTER_SECONDS");
        if (!value)
            return {};
        auto seconds = StringView { value, strlen(value) }.to_number<u32>();
        if (!seconds.has_value() || *seconds == 0)
            return {};
        return AK::Duration::from_seconds(*seconds);
    }();
    return s_duration;
}

// NB: Tests set DUMANGO_TEST_MEMORY_PRESSURE to "warning" or "critical" to see what the browser does when memory runs
//     short, together with DUMANGO_TEST_DISCARD_HIDDEN_TABS_AFTER_SECONDS.
static Optional<Core::Platform::MemoryPressure> test_memory_pressure()
{
    if (!test_time_hidden_until_discarded().has_value())
        return {};
    auto const* value = getenv("DUMANGO_TEST_MEMORY_PRESSURE");
    if (!value)
        return {};
    auto pressure = StringView { value, strlen(value) };
    if (pressure == "warning"sv)
        return Core::Platform::MemoryPressure::Warning;
    if (pressure == "critical"sv)
        return Core::Platform::MemoryPressure::Critical;
    return {};
}

bool TabDiscarder::is_enabled_by_tests()
{
    return test_time_hidden_until_discarded().has_value();
}

static MemorySaverMode memory_saver_mode()
{
    return Application::settings().tab_settings().memory_saver_mode;
}

Optional<AK::Duration> TabDiscarder::minimum_time_hidden_after_inactivity()
{
    // NB: Without a discarder, as when the browser runs headless, no tab is discarded.
    if (!s_the)
        return {};
    if (auto duration = test_time_hidden_until_discarded(); duration.has_value())
        return duration;
    auto minutes = memory_saver_minutes_until_discarded(memory_saver_mode());
    if (minutes == 0)
        return {};
    return AK::Duration::from_seconds(static_cast<i64>(minutes) * 60);
}

TabDiscarder::TabDiscarder()
    : m_timer(Core::Timer::create_repeating(is_enabled_by_tests() ? AK::Duration::from_seconds(1) : check_interval, [this] { check_tabs(); }))
{
    VERIFY(!s_the);
    s_the = this;
    m_timer->start();
}

TabDiscarder::~TabDiscarder()
{
    s_the = nullptr;
}

void TabDiscarder::did_hide_a_tab()
{
    if (s_the && !s_the->m_timer->is_active())
        s_the->m_timer->start();
}

void TabDiscarder::check_tabs()
{
    auto has_hidden_tab = false;
    ViewImplementation::for_each_view([&](ViewImplementation& view) {
        // NB: A tab that the UI was asked to discard isn't asked about again until the user has seen it.
        if (!view.supports_discarding() || !view.hidden_since().has_value() || view.discard_requested())
            return IterationDecision::Continue;
        has_hidden_tab = true;
        return IterationDecision::Break;
    });
    if (!has_hidden_tab) {
        m_timer->stop();
        return;
    }

    auto now = MonotonicTime::now();
    auto memory_pressure = test_memory_pressure().value_or(Core::Platform::system_memory_pressure());
    if (!is_enabled_by_tests())
        m_timer->set_interval(memory_pressure == Core::Platform::MemoryPressure::Normal ? check_interval : check_interval_under_memory_pressure);

    // NB: Once the system is about to run out of memory, tabs go whatever the mode, as the system would otherwise end
    //     processes, perhaps the browser's. The balanced and maximum savers already let tabs go once memory runs short.
    auto mode = memory_saver_mode();
    auto discards_under_warning = mode == MemorySaverMode::Balanced || mode == MemorySaverMode::Maximum;
    auto under_memory_pressure = memory_pressure == Core::Platform::MemoryPressure::Critical
        || (memory_pressure == Core::Platform::MemoryPressure::Warning && discards_under_warning);
    auto minimum_time_hidden_for_pressure = mode == MemorySaverMode::Maximum ? minimum_time_hidden_under_memory_pressure_with_maximum_saver : minimum_time_hidden_under_memory_pressure;

    // NB: The pages a tab keeps for going back and forward cost as much as the page it shows, but only save the user a
    //     reload, so they go first once memory runs short, in every tab.
    if (memory_pressure != Core::Platform::MemoryPressure::Normal) {
        size_t dropped = 0;
        ViewImplementation::for_each_view([&](ViewImplementation& view) {
            dropped += view.drop_back_forward_cache();
            return IterationDecision::Continue;
        });
        if (dropped > 0)
            dbgln("Dropped {} pages kept for going back and forward, as the system is short of memory", dropped);
    }

    // NB: The memory of a discarded tab comes back as its processes exit, so one tab is discarded at a time, and the
    //     next check sees whether the system still needs more. The tab the user saw least recently goes first, but a
    //     tab whose processes all host other tabs too frees little, so one that lets a process exit goes before it.
    if (under_memory_pressure) {
        ViewImplementation* least_recently_seen = nullptr;
        ViewImplementation* least_recently_seen_ending_a_process = nullptr;
        auto seen_less_recently = [](ViewImplementation& view, ViewImplementation* other) {
            return !other || *view.hidden_since() < *other->hidden_since();
        };
        ViewImplementation::for_each_view([&](ViewImplementation& view) {
            if (!view.may_be_discarded(ViewImplementation::DiscardReason::MemoryPressure, minimum_time_hidden_for_pressure, now))
                return IterationDecision::Continue;
            if (seen_less_recently(view, least_recently_seen))
                least_recently_seen = &view;
            if (seen_less_recently(view, least_recently_seen_ending_a_process) && view.discarding_ends_a_process())
                least_recently_seen_ending_a_process = &view;
            return IterationDecision::Continue;
        });
        // NB: While memory only runs short, a tab that lets no process exit is kept, as unloading it would free little.
        if (memory_pressure != Core::Platform::MemoryPressure::Critical)
            least_recently_seen = nullptr;
        if (auto* view = least_recently_seen_ending_a_process ? least_recently_seen_ending_a_process : least_recently_seen) {
            dbgln("Discarding tab {}, as the system is short of memory", view->url());
            view->request_discard(ViewImplementation::DiscardReason::MemoryPressure);
        }
    }

    auto minimum_time_hidden = minimum_time_hidden_after_inactivity();
    if (!minimum_time_hidden.has_value())
        return;

    Vector<ViewImplementation&> inactive_views;
    ViewImplementation::for_each_view([&](ViewImplementation& view) {
        if (view.may_be_discarded(ViewImplementation::DiscardReason::Inactivity, *minimum_time_hidden, now))
            inactive_views.append(view);
        return IterationDecision::Continue;
    });
    for (auto& view : inactive_views) {
        dbgln("Discarding tab {}, as it was hidden for {} s", view.url(), minimum_time_hidden->to_seconds());
        view.request_discard(ViewImplementation::DiscardReason::Inactivity);
    }
}

}
