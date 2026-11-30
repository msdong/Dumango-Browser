/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/JsonArray.h>
#include <AK/LexicalPath.h>
#include <LibCore/File.h>
#include <LibFileSystem/FileSystem.h>
#include <LibWebView/Application.h>
#include <LibWebView/ExtensionHost.h>
#include <LibWebView/Extensions.h>
#include <LibWebView/Utilities.h>

namespace WebView {

NonnullOwnPtr<ExtensionHost> ExtensionHost::create(ByteString storage_directory)
{
    return adopt_own(*new ExtensionHost(move(storage_directory)));
}

ExtensionHost::ExtensionHost(ByteString storage_directory)
    : m_storage_directory(move(storage_directory))
{
}

static bool is_persistent_area(StringView name)
{
    return name == "local"sv || name == "sync"sv;
}

ByteString ExtensionHost::file_for(StringView extension_id, StringView area) const
{
    return LexicalPath::join(m_storage_directory, ByteString::formatted("{}.{}.json", extension_id, area)).string();
}

ExtensionHost::Area& ExtensionHost::area(String const& extension_id, StringView name)
{
    auto key = MUST(String::formatted("{}/{}", extension_id, name));
    auto& area = m_areas.ensure(key);
    if (area.loaded)
        return area;
    area.loaded = true;
    // NB: The session area lives as long as the browser runs, as in Chrome.
    if (!is_persistent_area(name) || m_storage_directory.is_empty())
        return area;
    auto file = Core::File::open(file_for(extension_id, name), Core::File::OpenMode::Read);
    if (file.is_error())
        return area;
    auto contents = file.value()->read_until_eof();
    if (contents.is_error())
        return area;
    if (auto json = JsonValue::from_string(StringView { contents.value().bytes() }); !json.is_error() && json.value().is_object())
        area.items = json.value().as_object();
    return area;
}

ErrorOr<void> ExtensionHost::save(String const& extension_id, StringView name, Area const& area) const
{
    if (!is_persistent_area(name) || m_storage_directory.is_empty())
        return {};
    return write_json_file(file_for(extension_id, name), area.items);
}

void ExtensionHost::forget_extension(StringView extension_id)
{
    for (auto name : { "local"sv, "sync"sv, "session"sv }) {
        m_areas.remove(MUST(String::formatted("{}/{}", extension_id, name)));
        if (is_persistent_area(name) && !m_storage_directory.is_empty())
            (void)FileSystem::remove(file_for(extension_id, name), FileSystem::RecursionMode::Disallowed);
    }
}

static Optional<StringView> area_name(JsonValue const& argument)
{
    if (!argument.is_object())
        return {};
    auto name = argument.as_object().get_string("area"sv);
    if (!name.has_value())
        return {};
    for (auto known : { "local"sv, "sync"sv, "session"sv }) {
        if (name->bytes_as_string_view() == known)
            return known;
    }
    return {};
}

// https://developer.chrome.com/docs/extensions/reference/api/storage#method-StorageArea-get: null means all items, a
// string one key, an array some keys, and an object keys with the defaults for those that are missing.
void ExtensionHost::storage_get(String const& extension_id, JsonValue const& argument, Reply reply)
{
    auto name = area_name(argument);
    if (!name.has_value())
        return reply({}, "Unbekannter Speicherbereich"_string);
    auto const& items = area(extension_id, *name).items;
    auto keys = argument.as_object().get("keys"sv);
    JsonObject result;
    if (!keys.has_value() || keys->is_null()) {
        result = items;
    } else if (keys->is_string()) {
        if (auto value = items.get(keys->as_string()); value.has_value())
            result.set(keys->as_string(), *value);
    } else if (keys->is_array()) {
        keys->as_array().for_each([&](JsonValue const& key) {
            if (!key.is_string())
                return;
            if (auto value = items.get(key.as_string()); value.has_value())
                result.set(key.as_string(), *value);
        });
    } else if (keys->is_object()) {
        keys->as_object().for_each_member([&](String const& key, JsonValue const& fallback) {
            auto value = items.get(key);
            result.set(key, value.has_value() ? *value : fallback);
        });
    }
    reply(result.serialized(), {});
}

void ExtensionHost::storage_set(String const& extension_id, JsonValue const& argument, Reply reply)
{
    auto name = area_name(argument);
    auto new_items = argument.is_object() ? argument.as_object().get_object("items"sv) : Optional<JsonObject const&> {};
    if (!name.has_value() || !new_items.has_value())
        return reply({}, "Ungültige Daten für den Speicher"_string);
    auto& stored = area(extension_id, *name);
    auto updated = stored.items;
    JsonObject changes;
    new_items->for_each_member([&](String const& key, JsonValue const& value) {
        JsonObject change;
        if (auto old_value = updated.get(key); old_value.has_value())
            change.set("oldValue"sv, *old_value);
        change.set("newValue"sv, value);
        changes.set(key, move(change));
        updated.set(key, value);
    });
    auto extension = Application::extension_store().find(extension_id);
    auto unlimited = extension.has_value() && extension->manifest.permissions.contains_slow("unlimitedStorage"_string);
    auto serialized = updated.serialized();
    if (serialized.bytes().size() > (unlimited ? unlimited_storage_quota : storage_quota))
        return reply({}, "Der Speicher der Erweiterung ist voll"_string);
    stored.items = move(updated);
    if (auto saved = save(extension_id, *name, stored); saved.is_error())
        return reply({}, "Der Speicher konnte nicht geschrieben werden"_string);
    reply({}, {});
    if (on_storage_changed && !changes.is_empty())
        on_storage_changed(extension_id, MUST(String::from_utf8(*name)), changes);
}

void ExtensionHost::storage_remove(String const& extension_id, JsonValue const& argument, Reply reply, bool clear)
{
    auto name = area_name(argument);
    if (!name.has_value())
        return reply({}, "Unbekannter Speicherbereich"_string);
    auto& stored = area(extension_id, *name);
    Vector<String> keys;
    if (clear) {
        stored.items.for_each_member([&](String const& key, JsonValue const&) { keys.append(key); });
    } else if (auto value = argument.as_object().get("keys"sv); value.has_value()) {
        if (value->is_string())
            keys.append(value->as_string());
        else if (value->is_array())
            value->as_array().for_each([&](JsonValue const& key) {
                if (key.is_string())
                    keys.append(key.as_string());
            });
    }
    JsonObject changes;
    for (auto const& key : keys) {
        auto old_value = stored.items.get(key);
        if (!old_value.has_value())
            continue;
        JsonObject change;
        change.set("oldValue"sv, *old_value);
        changes.set(key, move(change));
        stored.items.remove(key);
    }
    if (auto saved = save(extension_id, *name, stored); saved.is_error())
        return reply({}, "Der Speicher konnte nicht geschrieben werden"_string);
    reply({}, {});
    if (on_storage_changed && !changes.is_empty())
        on_storage_changed(extension_id, MUST(String::from_utf8(*name)), changes);
}

void ExtensionHost::handle_call(String const& extension_id, StringView method, JsonValue const& argument, Reply reply)
{
    if (method == "storage.get"sv)
        return storage_get(extension_id, argument, move(reply));
    if (method == "storage.set"sv)
        return storage_set(extension_id, argument, move(reply));
    if (method == "storage.remove"sv)
        return storage_remove(extension_id, argument, move(reply), false);
    if (method == "storage.clear"sv)
        return storage_remove(extension_id, argument, move(reply), true);
    // NB: Without a background page there is no one to answer a message yet.
    if (method == "runtime.sendMessage"sv || method == "runtime.reply"sv)
        return reply({}, {});
    reply({}, MUST(String::formatted("{} wird noch nicht unterstützt", method)));
}

}
