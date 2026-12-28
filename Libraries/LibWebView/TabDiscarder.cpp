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
#include <LibWebView/WebContentClient.h>
#include <LibWebView/WebContentPage.h>

namespace WebView {

// NB: While the system has memory to spare, hidden tabs are looked at rarely, so that the browser wakes up seldom; once it
//     runs short, often enough to free memory before the system ends processes.
static constexpr auto check_interval = AK::Duration::from_seconds(30);
static constexpr auto check_interval_under_memory_pressure = AK::Duration::from_seconds(5);

// A tab that the user saw a short while ago is likely to be one they come back to soon. The maximum memory saver gives
// that up sooner, as its user asked for memory over keeping tabs loaded.
static constexpr auto minimum_time_hidden_under_memory_pressure = AK::Duration::from_seconds(10 * 60);
static constexpr auto minimum_time_hidden_under_memory_pressure_with_maximum_saver = AK::Duration::from_seconds(2 * 60);
// Once the system is about to run out of memory, it would soon end processes, perhaps the browser's, which costs the
// user every tab. A tab they left half a minute ago is then better unloaded, as it comes back with one click.
static constexpr auto minimum_time_hidden_under_critical_memory_pressure = AK::Duration::from_seconds(30);
// NB: A process near its memory limit is ended once it passes it. Its hidden tabs go after the same short wait, so that
//     a tab the user only just left is not unloaded while the process may still shrink on its own.
static constexpr auto minimum_time_hidden_near_memory_limit = AK::Duration::from_seconds(30);
// A tab that keeps a processor core busy while the user doesn't see it, such as a page whose scripts run away, costs
// power and slows down everything else, and Chrome would throttle it to a sliver of a core. Once it was hidden as long
// as Chrome waits before throttling hidden pages hard, and used at least half a core over two minutes since, it is
// unloaded, as the memory saver would. Playing sound, a call, unsaved input or a download still keep it.
static constexpr auto minimum_time_hidden_before_busy_discard = AK::Duration::from_seconds(5 * 60);
static constexpr auto busy_measurement_window = AK::Duration::from_seconds(2 * 60);
static constexpr double busy_cpu_share = 0.5;

// The maximum memory saver unloads a pinned tab once it was hidden as long as the balanced saver waits for other tabs.
static constexpr auto minimum_time_hidden_of_pinned_tab = AK::Duration::from_seconds(memory_saver_minutes_until_discarded(MemorySaverMode::Balanced) * 60);
// A pinned tab goes after the other tabs when memory runs short, unless it is far bigger or was hidden far longer.
static constexpr double discard_priority_factor_of_pinned_tab = 1.0 / 8;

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

// NB: Tests set DUMANGO_TEST_BUSY_HIDDEN_TAB_SECONDS to see a busy hidden tab unloaded within seconds, without the
//     memory saver unloading the quiet ones as well.
static Optional<AK::Duration> test_time_until_busy_tab_discarded()
{
    static Optional<AK::Duration> s_duration = [] -> Optional<AK::Duration> {
        auto const* value = getenv("DUMANGO_TEST_BUSY_HIDDEN_TAB_SECONDS");
        if (!value)
            return {};
        auto seconds = StringView { value, strlen(value) }.to_number<u32>();
        if (!seconds.has_value() || *seconds == 0)
            return {};
        return AK::Duration::from_seconds(*seconds);
    }();
    return s_duration;
}

bool TabDiscarder::is_enabled_by_tests()
{
    return test_time_hidden_until_discarded().has_value() || test_time_until_busy_tab_discarded().has_value();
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

void TabDiscarder::wake()
{
    if (!m_timer->is_active())
        m_timer->start();
}

void TabDiscarder::did_hide_a_tab()
{
    if (s_the)
        s_the->wake();
}

void TabDiscarder::did_keep_a_page_for_back_forward()
{
    if (s_the)
        s_the->wake();
}

// The more memory unloading a tab is expected to free, and the longer the user has not seen it, the sooner it goes. A
// tab whose memory isn't known yet counts as a small one, so that among those the one seen least recently goes first.
static double discard_priority(ViewImplementation const& view, MonotonicTime now)
{
    static constexpr double assumed_bytes_of_unmeasured_tab = 64.0 * MiB;
    static constexpr double minutes_hidden_doubling_priority = 30.0;
    auto bytes = static_cast<double>(view.memory_freed_by_discarding().value_or(0)) + assumed_bytes_of_unmeasured_tab;
    auto minutes_hidden = static_cast<double>((now - *view.hidden_since()).to_milliseconds()) / 60'000.0;
    auto priority = bytes * (1.0 + minutes_hidden / minutes_hidden_doubling_priority);
    return view.is_pinned() ? priority * discard_priority_factor_of_pinned_tab : priority;
}

void TabDiscarder::process_is_near_memory_limit(WebContentClient& client)
{
    if (!s_the)
        return;
    auto now = MonotonicTime::now();
    ViewImplementation* least_recently_seen = nullptr;
    ViewImplementation::for_each_view([&](ViewImplementation& view) {
        if (!view.is_hosted_by(client) || !view.may_be_discarded(ViewImplementation::DiscardReason::MemoryPressure, minimum_time_hidden_near_memory_limit, now))
            return IterationDecision::Continue;
        if (!least_recently_seen || *view.hidden_since() < *least_recently_seen->hidden_since())
            least_recently_seen = &view;
        return IterationDecision::Continue;
    });
    if (least_recently_seen) {
        dbgln("Discarding tab {}, as its process is near its memory limit", least_recently_seen->url());
        least_recently_seen->request_discard(ViewImplementation::DiscardReason::MemoryPressure);
    }
}

void TabDiscarder::check_tabs()
{
    auto has_hidden_tab = false;
    auto keeps_pages_for_back_forward = false;
    ViewImplementation::for_each_view([&](ViewImplementation& view) {
        if (!keeps_pages_for_back_forward && view.keeps_pages_for_back_forward())
            keeps_pages_for_back_forward = true;
        // NB: A tab that the UI was asked to discard isn't asked about again until the user has seen it.
        if (view.supports_discarding() && view.hidden_since().has_value() && !view.discard_requested())
            has_hidden_tab = true;
        return has_hidden_tab && keeps_pages_for_back_forward ? IterationDecision::Break : IterationDecision::Continue;
    });
    // NB: The pages kept for going back and forward are dropped under memory pressure even while no tab is hidden, such
    //     as in a window with a single tab.
    if (!has_hidden_tab && !keeps_pages_for_back_forward) {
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
    if (memory_pressure == Core::Platform::MemoryPressure::Critical)
        minimum_time_hidden_for_pressure = min(minimum_time_hidden_for_pressure, minimum_time_hidden_under_critical_memory_pressure);
    if (auto test_duration = test_time_hidden_until_discarded(); test_duration.has_value())
        minimum_time_hidden_for_pressure = min(minimum_time_hidden_for_pressure, *test_duration);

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
    //     next check sees whether the system still needs more. The tab expected to free the most memory for the time
    //     the user has not seen it goes first, but a tab whose processes all host other tabs too frees little, so one
    //     that lets a process exit goes before it. The tabs of the sites the user keeps active go only when the system
    //     is about to run out of memory and no other tab can go.
    if (under_memory_pressure && has_hidden_tab) {
        struct Candidate {
            ViewImplementation* view { nullptr };
            double priority { 0 };
            void consider(ViewImplementation& other, double other_priority)
            {
                if (!view || other_priority > priority) {
                    view = &other;
                    priority = other_priority;
                }
            }
        };
        Candidate best;
        Candidate best_ending_a_process;
        Candidate best_kept_active;
        auto& settings = Application::settings();
        ViewImplementation::for_each_view([&](ViewImplementation& view) {
            if (!view.may_be_discarded(ViewImplementation::DiscardReason::MemoryPressure, minimum_time_hidden_for_pressure, now))
                return IterationDecision::Continue;
            auto priority = discard_priority(view, now);
            if (settings.is_kept_active(view.url())) {
                best_kept_active.consider(view, priority);
                return IterationDecision::Continue;
            }
            best.consider(view, priority);
            if (view.discarding_ends_a_process())
                best_ending_a_process.consider(view, priority);
            return IterationDecision::Continue;
        });
        auto* view = best_ending_a_process.view;
        // NB: While memory only runs short, a tab that lets no process exit is kept, as unloading it would free little.
        if (!view && memory_pressure == Core::Platform::MemoryPressure::Critical)
            view = best.view ? best.view : best_kept_active.view;
        if (view) {
            dbgln("Discarding tab {}, as the system is short of memory", view->url());
            view->request_discard(ViewImplementation::DiscardReason::MemoryPressure);
        }
    }

    discard_busy_background_tabs(now);

    auto minimum_time_hidden = minimum_time_hidden_after_inactivity();
    if (!minimum_time_hidden.has_value())
        return;

    struct InactiveView {
        ViewImplementation& view;
        AK::Duration minimum_time;
    };
    Vector<InactiveView> inactive_views;
    ViewImplementation::for_each_view([&](ViewImplementation& view) {
        auto minimum_time = view.is_pinned() && !is_enabled_by_tests() ? max(*minimum_time_hidden, minimum_time_hidden_of_pinned_tab) : *minimum_time_hidden;
        if (view.may_be_discarded(ViewImplementation::DiscardReason::Inactivity, minimum_time, now))
            inactive_views.append({ view, minimum_time });
        return IterationDecision::Continue;
    });
    // NB: A pinned tab waits longer than the others, which the message says, so that the log shows why it went when.
    for (auto& [view, minimum_time] : inactive_views) {
        dbgln("Discarding tab {}, as it was hidden for {} s", view.url(), minimum_time.to_seconds());
        view.request_discard(ViewImplementation::DiscardReason::Inactivity);
    }
}

void TabDiscarder::discard_busy_background_tabs(MonotonicTime now)
{
    auto minimum_time_hidden = minimum_time_hidden_before_busy_discard;
    auto window = busy_measurement_window;
    if (auto test_duration = test_time_until_busy_tab_discarded(); test_duration.has_value()) {
        minimum_time_hidden = *test_duration;
        window = *test_duration;
    }

    HashTable<u64> seen;
    Vector<ViewImplementation&> busy_views;
    ViewImplementation::for_each_view([&](ViewImplementation& view) {
        if (!view.may_be_discarded(ViewImplementation::DiscardReason::KeepsProcessorBusy, minimum_time_hidden, now))
            return IterationDecision::Continue;
        // A tab that may notify the user, such as one of webmail, or whose site the user keeps active, stays: the
        // memory limit still ends one that runs away.
        if (has_any_flag(view.discard_blockers(ViewImplementation::DiscardReason::Inactivity, now), DiscardBlockers::MayShowNotifications | DiscardBlockers::KeptActiveByUser))
            return IterationDecision::Continue;
        auto cpu_time = view.cpu_time_of_processes_that_discarding_ends();
        if (!cpu_time.has_value())
            return IterationDecision::Continue;
        seen.set(view.view_id());
        auto sample = m_busy_since.get(view.view_id());
        if (!sample.has_value()) {
            m_busy_since.set(view.view_id(), { now, *cpu_time });
            return IterationDecision::Continue;
        }
        auto elapsed = now - sample->time;
        if (elapsed < window)
            return IterationDecision::Continue;
        auto share = static_cast<double>(*cpu_time - min(*cpu_time, sample->cpu_time_microseconds)) / static_cast<double>(elapsed.to_microseconds());
        if (share >= busy_cpu_share)
            busy_views.append(view);
        // NB: Each window is measured on its own, so a tab that was busy once while loading isn't held against later.
        m_busy_since.set(view.view_id(), { now, *cpu_time });
        return IterationDecision::Continue;
    });
    m_busy_since.remove_all_matching([&](u64 view_id, auto const&) { return !seen.contains(view_id); });
    slow_down_busy_background_processes(now, seen);

    for (auto& view : busy_views) {
        dbgln("Discarding tab {}, as it kept the processor busy while hidden", view.url());
        m_busy_since.remove(view.view_id());
        view.request_discard(ViewImplementation::DiscardReason::KeepsProcessorBusy);
    }
}

// A busy tab that has to stay loaded, such as one with unsaved input or one that may show notifications, keeps running,
// but its process rests between tasks from then on. So does a process that several hidden tabs share, as unloading one
// of them wouldn't end it. What the user would notice, such as sound or a call, is never slowed down.
void TabDiscarder::slow_down_busy_background_processes(MonotonicTime now, HashTable<u64> const& views_that_may_be_discarded)
{
    static constexpr auto reasons_to_keep_the_pace = DiscardBlockers::NotATab | DiscardBlockers::Visible
        | DiscardBlockers::PlayingAudio | DiscardBlockers::RecentlyPlayedAudio | DiscardBlockers::CapturingAudio
        | DiscardBlockers::UsingLocation | DiscardBlockers::OwnsAView | DiscardBlockers::DevToolsConnected
        | DiscardBlockers::Downloading | DiscardBlockers::KeptActiveByUser;
    auto window = test_time_until_busy_tab_discarded().value_or(minimum_time_hidden_before_busy_discard);

    HashTable<pid_t> seen;
    WebContentClient::for_each_client([&](WebContentClient& client) {
        if (!client.is_open())
            return IterationDecision::Continue;
        HashTable<u64> views;
        auto may_be_slowed_down = true;
        client.for_each_page([&](WebContentPage& page) {
            if (!page.has_traversable()) {
                may_be_slowed_down = false;
                return IterationDecision::Break;
            }
            auto& view = page.view();
            if (views.set(view.view_id()) != HashSetResult::InsertedNewEntry)
                return IterationDecision::Continue;
            may_be_slowed_down = !has_any_flag(view.discard_blockers(ViewImplementation::DiscardReason::Inactivity, now), reasons_to_keep_the_pace);
            return may_be_slowed_down ? IterationDecision::Continue : IterationDecision::Break;
        });
        if (views.is_empty() || !may_be_slowed_down) {
            client.set_rests_between_tasks(false);
            return IterationDecision::Continue;
        }
        // NB: A tab that has its process to itself and may be unloaded is, which also gives its memory back.
        if (client.rests_between_tasks() || (views.size() == 1 && views_that_may_be_discarded.contains(*views.begin())))
            return IterationDecision::Continue;

        auto usage = Application::process_manager().resource_usage(client.pid());
        if (!usage.has_value())
            return IterationDecision::Continue;
        seen.set(client.pid());
        auto cpu_time = usage->cpu_time_microseconds;
        auto sample = m_processes_hidden_since.get(client.pid());
        if (sample.has_value() && now - sample->time < window)
            return IterationDecision::Continue;
        m_processes_hidden_since.set(client.pid(), { now, cpu_time });
        if (!sample.has_value())
            return IterationDecision::Continue;
        auto share = static_cast<double>(cpu_time - min(cpu_time, sample->cpu_time_microseconds)) / static_cast<double>((now - sample->time).to_microseconds());
        if (share < busy_cpu_share)
            return IterationDecision::Continue;
        if (auto view = ViewImplementation::find_view_by_id(*views.begin()); view.has_value())
            dbgln("Slowing down the process of tab {}, as it kept the processor busy while hidden ({} tabs, kept loaded: {:#x})", view->url(), views.size(), to_underlying(view->discard_blockers(ViewImplementation::DiscardReason::Inactivity, now)));
        client.set_rests_between_tasks(true);
        return IterationDecision::Continue;
    });
    m_processes_hidden_since.remove_all_matching([&](pid_t pid, auto const&) { return !seen.contains(pid); });
}

}
