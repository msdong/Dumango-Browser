/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/ByteString.h>
#include <AK/NonnullOwnPtr.h>
#include <LibCore/EventLoop.h>
#include <LibCore/File.h>
#include <LibThreading/Thread.h>
#include <LibWebView/SystemAuthentication.h>

#if defined(AK_OS_LINUX)
#    include <dbus/dbus.h>
#    include <unistd.h>
#endif

namespace WebView::SystemAuthentication {

#if defined(AK_OS_LINUX)
static constexpr auto action_id = "org.dumango.browser.unlock-passwords";
static constexpr auto policy_path = "/usr/share/polkit-1/actions/org.dumango.browser.policy"sv;

bool is_available()
{
    return Core::File::open(policy_path, Core::File::OpenMode::Read).is_error() == false;
}

// The start time of this process, as polkit identifies a process by it together with its ID.
static u64 process_start_time()
{
    auto file = Core::File::open("/proc/self/stat"sv, Core::File::OpenMode::Read);
    if (file.is_error())
        return 0;
    auto contents = file.value()->read_until_eof();
    if (contents.is_error())
        return 0;
    StringView text { contents.value() };
    auto after_name = text.find_last(')');
    if (!after_name.has_value())
        return 0;
    // NB: The fields after the name start with the state, the third field of the line; the start time is the 22nd.
    auto fields = text.substring_view(*after_name + 2).split_view(' ');
    return fields.size() > 19 ? fields[19].to_number<u64>().value_or(0) : 0;
}

static bool ask_polkit()
{
    DBusError error;
    dbus_error_init(&error);
    auto* connection = dbus_bus_get_private(DBUS_BUS_SYSTEM, &error);
    if (!connection) {
        dbus_error_free(&error);
        return false;
    }
    auto* message = dbus_message_new_method_call("org.freedesktop.PolicyKit1", "/org/freedesktop/PolicyKit1/Authority", "org.freedesktop.PolicyKit1.Authority", "CheckAuthorization");
    DBusMessageIter arguments, subject, details_dict, entry, variant;
    dbus_message_iter_init_append(message, &arguments);

    // The subject: this process, by its ID and start time.
    dbus_message_iter_open_container(&arguments, DBUS_TYPE_STRUCT, nullptr, &subject);
    char const* kind = "unix-process";
    dbus_message_iter_append_basic(&subject, DBUS_TYPE_STRING, &kind);
    dbus_message_iter_open_container(&subject, DBUS_TYPE_ARRAY, "{sv}", &details_dict);
    dbus_uint32_t pid = getpid();
    dbus_uint64_t start_time = process_start_time();
    char const* pid_key = "pid";
    dbus_message_iter_open_container(&details_dict, DBUS_TYPE_DICT_ENTRY, nullptr, &entry);
    dbus_message_iter_append_basic(&entry, DBUS_TYPE_STRING, &pid_key);
    dbus_message_iter_open_container(&entry, DBUS_TYPE_VARIANT, "u", &variant);
    dbus_message_iter_append_basic(&variant, DBUS_TYPE_UINT32, &pid);
    dbus_message_iter_close_container(&entry, &variant);
    dbus_message_iter_close_container(&details_dict, &entry);
    char const* start_time_key = "start-time";
    dbus_message_iter_open_container(&details_dict, DBUS_TYPE_DICT_ENTRY, nullptr, &entry);
    dbus_message_iter_append_basic(&entry, DBUS_TYPE_STRING, &start_time_key);
    dbus_message_iter_open_container(&entry, DBUS_TYPE_VARIANT, "t", &variant);
    dbus_message_iter_append_basic(&variant, DBUS_TYPE_UINT64, &start_time);
    dbus_message_iter_close_container(&entry, &variant);
    dbus_message_iter_close_container(&details_dict, &entry);
    dbus_message_iter_close_container(&subject, &details_dict);
    dbus_message_iter_close_container(&arguments, &subject);

    char const* action = action_id;
    dbus_message_iter_append_basic(&arguments, DBUS_TYPE_STRING, &action);
    DBusMessageIter details;
    dbus_message_iter_open_container(&arguments, DBUS_TYPE_ARRAY, "{ss}", &details);
    dbus_message_iter_close_container(&arguments, &details);
    dbus_uint32_t allow_user_interaction = 1;
    dbus_message_iter_append_basic(&arguments, DBUS_TYPE_UINT32, &allow_user_interaction);
    char const* cancellation_id = "";
    dbus_message_iter_append_basic(&arguments, DBUS_TYPE_STRING, &cancellation_id);

    // NB: The user may take a while at the fingerprint reader or the password field.
    auto* reply = dbus_connection_send_with_reply_and_block(connection, message, 5 * 60 * 1000, &error);
    dbus_message_unref(message);
    auto authorized = false;
    if (reply) {
        DBusMessageIter result, fields;
        if (dbus_message_iter_init(reply, &result) && dbus_message_iter_get_arg_type(&result) == DBUS_TYPE_STRUCT) {
            dbus_message_iter_recurse(&result, &fields);
            dbus_bool_t is_authorized = false;
            if (dbus_message_iter_get_arg_type(&fields) == DBUS_TYPE_BOOLEAN)
                dbus_message_iter_get_basic(&fields, &is_authorized);
            authorized = is_authorized;
        }
        dbus_message_unref(reply);
    }
    dbus_error_free(&error);
    dbus_connection_close(connection);
    dbus_connection_unref(connection);
    return authorized;
}

static bool ask_system() { return ask_polkit(); }
#elif defined(AK_OS_WINDOWS)
// FIXME: Ask Windows Hello through UserConsentVerifier, by its ABI interfaces, as the browser builds without exceptions.
bool is_available()
{
    return false;
}

static bool ask_system()
{
    return false;
}
#else
bool is_available()
{
    return false;
}

static bool ask_system()
{
    return false;
}
#endif

void verify_user(Function<void(bool confirmed)> on_done)
{
    if (!is_available()) {
        on_done(false);
        return;
    }
    auto& event_loop = Core::EventLoop::current();
    auto callback = make<Function<void(bool)>>(move(on_done));
    auto thread = Threading::Thread::construct("System authentication"sv, [&event_loop, callback = move(callback)]() mutable -> intptr_t {
        auto confirmed = ask_system();
        event_loop.deferred_invoke([callback = move(callback), confirmed]() mutable {
            (*callback)(confirmed);
        });
        return 0;
    });
    thread->start();
    thread->detach();
}

}
