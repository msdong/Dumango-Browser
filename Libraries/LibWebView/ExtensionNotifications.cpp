/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/JsonArray.h>
#include <AK/JsonObject.h>
#include <LibWebView/Application.h>
#include <LibWebView/ExtensionHost.h>
#include <LibWebView/Extensions.h>
#include <LibWebView/NotificationManager.h>

namespace WebView {

// NB: Long texts are cut, as the platforms show only a few lines anyway.
static constexpr size_t maximum_text_length = 1000;

static Utf16String text_of(JsonObject const& object, StringView key)
{
    auto text = object.get_string(key).value_or({});
    auto utf16 = Utf16String::from_utf8_with_replacement_character(text);
    if (utf16.length_in_code_units() > maximum_text_length)
        return Utf16String::from_utf16(utf16.utf16_view().substring_view(0, maximum_text_length));
    return utf16;
}

// https://developer.chrome.com/docs/extensions/reference/api/notifications
void ExtensionHost::notifications_call(String const& extension_id, StringView method, JsonValue const& argument, Reply reply)
{
    auto extension = Application::extension_store().find(extension_id);
    if (!extension.has_value() || !extension->manifest.has_permission("notifications"sv))
        return reply({}, "Die Erweiterung hat keine Berechtigung für Benachrichtigungen"_string);
    auto object = argument.is_object() ? argument.as_object() : JsonObject {};
    auto& manager = NotificationManager::the();
    if (method == "notifications.create"sv) {
        auto id = object.get_string("id"sv).value_or({});
        if (id.is_empty() || id.bytes().size() > 500)
            return reply({}, "Ungültige Kennung der Benachrichtigung"_string);
        manager.show_for_extension(extension_id, extension->manifest.name, id, text_of(object, "title"sv), text_of(object, "message"sv), object.get_bool("requireInteraction"sv).value_or(false));
        return reply({}, {});
    }
    if (method == "notifications.clear"sv) {
        auto id = object.get_string("id"sv).value_or({});
        return reply(manager.close_for_extension(extension_id, id) ? "true"_string : "false"_string, {});
    }
    if (method == "notifications.getAll"sv) {
        JsonObject all;
        for (auto const& id : manager.extension_notification_ids(extension_id))
            all.set(id, true);
        return reply(all.serialized(), {});
    }
    reply({}, MUST(String::formatted("{} wird noch nicht unterstützt", method)));
}

void ExtensionHost::listen_for_notification_events()
{
    NotificationManager::the().on_extension_notification_event = [this](String const& extension_id, String const& notification_id, StringView event, bool by_user) {
        JsonArray args;
        args.must_append(notification_id);
        if (event == "closed"sv) {
            args.must_append(by_user);
            broadcast_event(extension_id, "notifications.closed"sv, move(args));
            return;
        }
        broadcast_event(extension_id, "notifications.clicked"sv, move(args));
    };
}

}
