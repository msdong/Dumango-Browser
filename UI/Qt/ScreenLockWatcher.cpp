/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <UI/Qt/ScreenLockWatcher.h>

#include <QAbstractNativeEventFilter>
#include <QCoreApplication>
#include <QMetaObject>

#if defined(AK_OS_LINUX)
#    include <LibThreading/Thread.h>
// NB: GIO names a field "signals", which Qt defines as a keyword of its own.
#    pragma push_macro("signals")
#    undef signals
#    include <gio/gio.h>
#    pragma pop_macro("signals")
#elif defined(AK_OS_WINDOWS)
#    include <AK/Windows.h>
// NB: AK/Windows.h leaves out the parameter annotations that wtsapi32.h uses.
#    define IN
#    include <wtsapi32.h>
#    undef IN
#endif

namespace Ladybird {

static Function<void()>* s_on_lock = nullptr;

static void deliver_lock()
{
    QMetaObject::invokeMethod(QCoreApplication::instance(), [] {
        if (s_on_lock && *s_on_lock)
            (*s_on_lock)();
    }, Qt::QueuedConnection);
}

#if defined(AK_OS_LINUX)
// The screen savers of GNOME and of the freedesktop specification, which KDE and others follow, say ActiveChanged(true)
// when the screen locks; logind says Lock to the session, such as on a command to lock all sessions.
static void on_screen_saver_signal(GDBusConnection*, char const*, char const*, char const*, char const* signal_name, GVariant* parameters, gpointer)
{
    if (g_strcmp0(signal_name, "ActiveChanged") == 0) {
        gboolean active = false;
        if (g_variant_is_of_type(parameters, G_VARIANT_TYPE("(b)")))
            g_variant_get(parameters, "(b)", &active);
        if (active)
            deliver_lock();
    } else if (g_strcmp0(signal_name, "Lock") == 0) {
        deliver_lock();
    } else if (g_strcmp0(signal_name, "PrepareForSleep") == 0) {
        // The system is about to sleep or hibernate.
        gboolean sleeping = false;
        if (g_variant_is_of_type(parameters, G_VARIANT_TYPE("(b)")))
            g_variant_get(parameters, "(b)", &sleeping);
        if (sleeping)
            deliver_lock();
    }
}

static void watch_on_own_thread()
{
    // NB: The signals arrive on a main loop of this thread's own, whatever the interface's event loop is.
    auto thread = Threading::Thread::construct("Screen lock"sv, []() -> intptr_t {
        auto* context = g_main_context_new();
        g_main_context_push_thread_default(context);
        if (auto* session = g_bus_get_sync(G_BUS_TYPE_SESSION, nullptr, nullptr)) {
            for (auto const* interface : { "org.gnome.ScreenSaver", "org.freedesktop.ScreenSaver" })
                g_dbus_connection_signal_subscribe(session, nullptr, interface, "ActiveChanged", nullptr, nullptr, G_DBUS_SIGNAL_FLAGS_NONE, on_screen_saver_signal, nullptr, nullptr);
        }
        if (auto* system = g_bus_get_sync(G_BUS_TYPE_SYSTEM, nullptr, nullptr)) {
            g_dbus_connection_signal_subscribe(system, "org.freedesktop.login1", "org.freedesktop.login1.Session", "Lock", nullptr, nullptr, G_DBUS_SIGNAL_FLAGS_NONE, on_screen_saver_signal, nullptr, nullptr);
            g_dbus_connection_signal_subscribe(system, "org.freedesktop.login1", "org.freedesktop.login1.Manager", "PrepareForSleep", "/org/freedesktop/login1", nullptr, G_DBUS_SIGNAL_FLAGS_NONE, on_screen_saver_signal, nullptr, nullptr);
        }
        auto* loop = g_main_loop_new(context, false);
        g_main_loop_run(loop);
        return 0;
    });
    thread->start();
    thread->detach();
}
#elif defined(AK_OS_WINDOWS)
// Windows tells a window that registered for it when the session locks.
class SessionLockFilter final : public QAbstractNativeEventFilter {
public:
    virtual bool nativeEventFilter(QByteArray const& event_type, void* message, qintptr*) override
    {
        if (event_type != "windows_generic_MSG")
            return false;
        auto const* msg = static_cast<MSG const*>(message);
        // The screen locks, another user takes over the console, or the system goes to sleep.
        if (msg->message == WM_WTSSESSION_CHANGE && (msg->wParam == WTS_SESSION_LOCK || msg->wParam == WTS_CONSOLE_DISCONNECT || msg->wParam == WTS_REMOTE_DISCONNECT || msg->wParam == WTS_SESSION_LOGOFF))
            deliver_lock();
        if (msg->message == WM_POWERBROADCAST && msg->wParam == PBT_APMSUSPEND)
            deliver_lock();
        return false;
    }
};
#endif

void watch_screen_lock(Function<void()> on_lock)
{
    if (s_on_lock)
        return;
    s_on_lock = new Function<void()>(move(on_lock));
#if defined(AK_OS_LINUX)
    watch_on_own_thread();
#elif defined(AK_OS_WINDOWS)
    QCoreApplication::instance()->installNativeEventFilter(new SessionLockFilter);
#endif
}

#if defined(AK_OS_WINDOWS)
// NB: The notifications go to a window, so each browser window registers for them as it is created.
void register_window_for_screen_lock(void* window)
{
    WTSRegisterSessionNotification(static_cast<HWND>(window), NOTIFY_FOR_THIS_SESSION);
}
#endif

}
