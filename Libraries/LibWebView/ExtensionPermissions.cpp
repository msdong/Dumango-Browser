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
#include <LibWebView/HeadlessWebView.h>
#include <LibWebView/ViewImplementation.h>
#include <LibWebView/WebContentPage.h>

namespace WebView {

static Vector<String> strings_of(JsonObject const& object, StringView key)
{
    Vector<String> strings;
    if (auto array = object.get_array(key); array.has_value()) {
        array->for_each([&](JsonValue const& value) {
            if (value.is_string() && !strings.contains_slow(value.as_string()))
                strings.append(value.as_string());
        });
    }
    return strings;
}

static String describe_permission(StringView permission)
{
    if (permission == "tabs"sv)
        return "Adressen und Titel deiner Tabs sehen"_string;
    if (permission == "notifications"sv)
        return "Benachrichtigungen zeigen"_string;
    if (permission == "clipboardRead"sv || permission == "clipboardWrite"sv)
        return "Die Zwischenablage nutzen"_string;
    if (permission == "storage"sv || permission == "unlimitedStorage"sv)
        return "Eigene Daten im Profil speichern"_string;
    if (permission == "declarativeNetRequest"sv || permission == "declarativeNetRequestWithHostAccess"sv)
        return "Inhalte auf Seiten blockieren und Anfragen umleiten"_string;
    if (permission == "declarativeNetRequestFeedback"sv)
        return "Sehen, welche Anfragen sie blockiert hat"_string;
    return MUST(String::formatted("Die Berechtigung „{}“ nutzen", permission));
}

void ExtensionHost::revoke_all_grants(String const& extension_id)
{
    auto& store = Application::extension_store();
    auto extension = store.find(extension_id);
    if (!extension.has_value() || (extension->granted_permissions.is_empty() && extension->granted_host_permissions.is_empty()))
        return;
    auto permissions = extension->granted_permissions;
    auto hosts = extension->granted_host_permissions;
    if (store.revoke_optional(extension_id, permissions, hosts).is_error())
        return;
    JsonArray permission_list;
    for (auto const& permission : permissions)
        permission_list.must_append(permission);
    JsonArray origin_list;
    for (auto const& host : hosts)
        origin_list.must_append(host);
    JsonObject removed;
    removed.set("permissions"sv, move(permission_list));
    removed.set("origins"sv, move(origin_list));
    JsonArray args;
    args.must_append(move(removed));
    broadcast_event(extension_id, "permissions.removed"sv, move(args));
    m_background_hosts.remove(extension_id);
    start_background_page(extension_id);
}

// https://developer.chrome.com/docs/extensions/reference/api/permissions#method-request
void ExtensionHost::permissions_call(String const& extension_id, Caller const& caller, StringView method, JsonValue const& argument, Reply reply)
{
    auto& store = Application::extension_store();
    auto extension = store.find(extension_id);
    if (!extension.has_value())
        return reply({}, "Die Erweiterung ist nicht mehr da"_string);
    auto object = argument.is_object() ? argument.as_object() : JsonObject {};
    auto permissions = strings_of(object, "permissions"sv);
    auto origins = strings_of(object, "origins"sv);
    auto const& manifest = extension->manifest;

    if (method == "permissions.remove"sv) {
        if (store.revoke_optional(extension_id, permissions, origins).is_error())
            return reply("false"_string, {});
        JsonObject removed;
        removed.set("permissions"sv, object.get("permissions"sv).value_or(JsonArray {}));
        removed.set("origins"sv, object.get("origins"sv).value_or(JsonArray {}));
        JsonArray args;
        args.must_append(move(removed));
        broadcast_event(extension_id, "permissions.removed"sv, move(args));
        // NB: The background page starts again without the hosts taken back, unless it asked itself.
        auto background = store.background_url(extension_id);
        if (!background.has_value() || !background->equals(caller.document_url, URL::ExcludeFragment::Yes)) {
            m_background_hosts.remove(extension_id);
            start_background_page(extension_id);
        }
        return reply("true"_string, {});
    }

    // NB: Only what the manifest offers as optional can be asked for, as in Chrome.
    Vector<String> missing_permissions;
    for (auto const& permission : permissions) {
        if (manifest.permissions.contains_slow(permission))
            continue;
        if (!manifest.optional_permissions.contains_slow(permission))
            return reply({}, MUST(String::formatted("Die Berechtigung „{}“ steht nicht unter optional_permissions im Manifest", permission)));
        missing_permissions.append(permission);
    }
    Vector<String> missing_origins;
    for (auto const& origin : origins) {
        if (manifest.host_permissions.contains_slow(origin))
            continue;
        if (!manifest.optional_host_permissions.contains_slow(origin))
            return reply({}, MUST(String::formatted("Die Adresse „{}“ steht nicht unter optional_host_permissions im Manifest", origin)));
        missing_origins.append(origin);
    }
    if (missing_permissions.is_empty() && missing_origins.is_empty())
        return reply("true"_string, {});

    // NB: The user is asked only while using one of the extension's pages, right after an action of theirs there.
    if (!caller.is_extension_page || !caller.page->consume_transient_user_activation())
        return reply({}, "Berechtigungen können nur nach einer Aktion des Nutzers angefragt werden"_string);
    auto& view = caller.page->view();
    if (!view.on_request_extension_permission)
        return reply("false"_string, {});

    Vector<String> access;
    if (!missing_origins.is_empty())
        access.append(MUST(String::formatted("Inhalte dieser Websites lesen und ändern: {}", MUST(String::join(", "sv, missing_origins)))));
    for (auto const& permission : missing_permissions)
        access.append(describe_permission(permission));

    view.on_request_extension_permission(manifest.name, access, [this, extension_id, missing_permissions = move(missing_permissions), missing_origins = move(missing_origins), reply = move(reply)](bool granted) mutable {
        if (!granted)
            return reply("false"_string, {});
        auto& store = Application::extension_store();
        if (store.grant_optional(extension_id, missing_permissions, missing_origins).is_error())
            return reply("false"_string, {});
        // NB: The background page starts again, so the hosts it may reach are the granted ones.
        m_background_hosts.remove(extension_id);
        start_background_page(extension_id);
        JsonArray permission_list;
        for (auto const& permission : missing_permissions)
            permission_list.must_append(permission);
        JsonArray origin_list;
        for (auto const& origin : missing_origins)
            origin_list.must_append(origin);
        JsonObject added;
        added.set("permissions"sv, move(permission_list));
        added.set("origins"sv, move(origin_list));
        JsonArray args;
        args.must_append(move(added));
        broadcast_event(extension_id, "permissions.added"sv, move(args));
        reply("true"_string, {});
    });
}

}
