/*
 * Copyright (c) 2026, Dumango Browser contributors
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/ByteString.h>
#include <AK/Format.h>
#include <AK/Time.h>
#include <LibCore/File.h>
#include <UI/Qt/HangWatchdog.h>

#include <QTimer>

#include <atomic>
#include <thread>

namespace Ladybird {

static constexpr int heartbeat_interval_ms = 250;
static constexpr i64 hang_threshold_ms = 2000;

static std::atomic<i64> s_last_heartbeat_ms { 0 };
static std::atomic<char const*> s_activity { nullptr };
static std::atomic<bool> s_hang_reported { false };

static i64 now_ms()
{
    return MonotonicTime::now_coarse().milliseconds();
}

// The share of the last ten seconds in which some task waited for the processor, the disk or memory.
static ByteString system_pressure()
{
#if defined(AK_OS_LINUX)
    auto read_avg10 = [](StringView path) -> ByteString {
        auto file = Core::File::open(path, Core::File::OpenMode::Read);
        if (file.is_error())
            return "?";
        auto contents = file.value()->read_until_eof();
        if (contents.is_error())
            return "?";
        auto line = StringView { contents.value() }.lines().first();
        auto start = line.find("avg10="sv);
        if (!start.has_value())
            return "?";
        auto value = line.substring_view(*start + 6);
        return value.substring_view(0, value.find(' ').value_or(value.length()));
    };
    return ByteString::formatted("Prozessor {} %, Datenträger {} %, Speicher {} %", read_avg10("/proc/pressure/cpu"sv), read_avg10("/proc/pressure/io"sv), read_avg10("/proc/pressure/memory"sv));
#else
    return "unbekannt";
#endif
}

HangWatchdog::Activity::Activity(char const* description)
    : m_previous(s_activity.exchange(description))
{
}

HangWatchdog::Activity::~Activity()
{
    s_activity.store(m_previous);
}

void HangWatchdog::start(QObject* parent)
{
    static bool started = false;
    if (started)
        return;
    started = true;
    new HangWatchdog(parent);
}

HangWatchdog::HangWatchdog(QObject* parent)
    : QObject(parent)
{
    s_last_heartbeat_ms.store(now_ms());

    auto* heartbeat = new QTimer(this);
    heartbeat->setInterval(heartbeat_interval_ms);
    QObject::connect(heartbeat, &QTimer::timeout, this, [] {
        auto now = now_ms();
        auto previous = s_last_heartbeat_ms.exchange(now);
        if (s_hang_reported.exchange(false))
            dbgln("Oberfläche reagiert wieder, nach {} ms.", now - previous);
    });
    heartbeat->start();

    // NB: The watcher runs beside the window's thread, so it notices a hang while it lasts. It never touches the window.
    std::thread([] {
        while (true) {
            std::this_thread::sleep_for(std::chrono::milliseconds(500));
            auto silent_for = now_ms() - s_last_heartbeat_ms.load();
            if (silent_for < hang_threshold_ms || s_hang_reported.load())
                continue;
            s_hang_reported.store(true);
            auto const* activity = s_activity.load();
            dbgln("Oberfläche reagiert seit {} ms nicht. Gerade: {}. Systemlast der letzten 10 s: {}.", silent_for, activity ? activity : "nichts Bestimmtes", system_pressure());
        }
    }).detach();
}

}
