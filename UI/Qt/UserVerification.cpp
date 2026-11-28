/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <UI/Qt/UserVerification.h>

#include <QCoreApplication>
#include <QMetaObject>
#include <QPointer>

#if defined(AK_OS_LINUX)
#    include <LibThreading/Thread.h>
// NB: GIO names a field "signals", which Qt defines as a keyword of its own.
#    pragma push_macro("signals")
#    undef signals
#    include <gio/gio.h>
#    pragma pop_macro("signals")
#    include <unistd.h>
#endif

namespace Ladybird {

#if defined(AK_OS_LINUX)
// The action the browser's package installs, which wants the user's own password every time.
static constexpr auto verify_user_action_id = "org.dumango.browser.verify-user";

// https://www.freedesktop.org/software/polkit/docs/latest/eggdbus-interface-org.freedesktop.PolicyKit1.Authority.html#eggdbus-method-org.freedesktop.PolicyKit1.Authority.CheckAuthorization
static UserVerificationResult check_with_polkit()
{
    GError* error = nullptr;
    auto* bus = g_bus_get_sync(G_BUS_TYPE_SYSTEM, nullptr, &error);
    if (!bus) {
        g_clear_error(&error);
        return UserVerificationResult::Unavailable;
    }

    GVariantBuilder subject;
    g_variant_builder_init(&subject, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&subject, "{sv}", "pid", g_variant_new_uint32(static_cast<u32>(getpid())));
    // NB: polkit looks up the start time itself, which ties the check to this very process.
    g_variant_builder_add(&subject, "{sv}", "start-time", g_variant_new_uint64(0));
    GVariantBuilder details;
    g_variant_builder_init(&details, G_VARIANT_TYPE("a{ss}"));

    static constexpr u32 allow_user_interaction = 1;
    auto* reply = g_dbus_connection_call_sync(bus, "org.freedesktop.PolicyKit1", "/org/freedesktop/PolicyKit1/Authority",
        "org.freedesktop.PolicyKit1.Authority", "CheckAuthorization",
        g_variant_new("((sa{sv})sa{ss}us)", "unix-process", &subject, verify_user_action_id, &details, allow_user_interaction, ""),
        G_VARIANT_TYPE("((bba{ss}))"), G_DBUS_CALL_FLAGS_NONE, G_MAXINT, nullptr, &error);
    g_object_unref(bus);
    if (!reply) {
        // Such as a system without polkit, or a build whose package did not install the action.
        g_clear_error(&error);
        return UserVerificationResult::Unavailable;
    }

    gboolean is_authorized = false;
    gboolean is_challenge = false;
    g_variant_get(reply, "((bb@a{ss}))", &is_authorized, &is_challenge, nullptr);
    g_variant_unref(reply);
    if (is_authorized)
        return UserVerificationResult::Verified;
    // A challenge despite the interaction allowed means no authentication agent could ask the user.
    return is_challenge ? UserVerificationResult::Unavailable : UserVerificationResult::Declined;
}
#endif

void verify_user(QObject& context, Function<void(UserVerificationResult)> on_result)
{
    struct Pending {
        QPointer<QObject> context;
        Function<void(UserVerificationResult)> on_result;
    };
    auto* pending = new Pending { &context, move(on_result) };
    // NB: The application outlives every check; whether the context does is only known on the main thread.
    auto deliver = [](Pending* pending, UserVerificationResult result) {
        QMetaObject::invokeMethod(QCoreApplication::instance(), [pending, result] {
            if (pending->context)
                pending->on_result(result);
            delete pending;
        }, Qt::QueuedConnection);
    };

#if defined(AK_OS_LINUX)
    // The system's dialog waits for the user, so the check runs on a thread of its own.
    auto thread = Threading::Thread::construct("User verification"sv, [pending, deliver]() -> intptr_t {
        deliver(pending, check_with_polkit());
        return 0;
    });
    thread->start();
    thread->detach();
#else
    // FIXME: Windows Hello and the Local Authentication framework of macOS.
    deliver(pending, UserVerificationResult::Unavailable);
#endif
}

}
