/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/AnyOf.h>
#include <AK/Base64.h>
#include <AK/HashTable.h>
#include <AK/Hex.h>
#include <AK/JsonArray.h>
#include <AK/Memory.h>
#include <AK/QuickSort.h>
#include <AK/Random.h>
#include <AK/StringBuilder.h>
#include <LibCompress/Zlib.h>
#include <LibCrypto/Cipher/AESGCM.h>
#include <LibCrypto/Hash/Hash.h>
#include <LibCrypto/KDF/Argon2.h>
#include <LibWebView/Sync.h>

namespace WebView::Sync {

static constexpr u32 FORMAT_VERSION = 1;
static constexpr auto FILE_MAGIC = "DSYNC1"sv;
static constexpr size_t KEY_SIZE = 32;
static constexpr size_t SALT_SIZE = 16;
// A device's file holds at most this much once opened, which keeps a damaged or hostile file from using up memory.
static constexpr size_t MAXIMUM_PLAINTEXT_SIZE = 256 * 1024 * 1024;

String digest(ReadonlyBytes key, JsonValue const& value)
{
    auto serialized = value.serialized();
    Crypto::Hash::Hasher hasher { Crypto::Hash::HashKind::SHA256 };
    hasher.update(key);
    hasher.update(serialized.bytes());
    return MUST(String::from_byte_string(encode_hex(hasher.finish().bytes())));
}

// The newer of two records of an item. Of two of the same time, every device picks the same one.
static bool is_newer(Record const& candidate, Record const& current)
{
    if (candidate.modified != current.modified)
        return candidate.modified > current.modified;
    if (candidate.deleted != current.deleted)
        return !candidate.deleted;
    if (candidate.deleted)
        return false;
    return candidate.data.serialized() > current.data.serialized();
}

static void merge_into(Collection& merged, Collection const& other)
{
    for (auto const& [id, record] : other) {
        auto existing = merged.find(id);
        if (existing == merged.end() || is_newer(record, existing->value))
            merged.set(id, record);
    }
}

static void prune_tombstones(Collection& merged, i64 now)
{
    merged.remove_all_matching([&](auto const&, Record const& record) {
        return record.deleted && now - record.modified > TOMBSTONE_LIFETIME_MS;
    });
}

MergeResult merge(HashMap<String, JsonValue> const& local, SeenCollection const& seen, Vector<Collection const*> const& remotes, ReadonlyBytes digest_key, i64 now, ItemTime const& first_sync_time)
{
    MergeResult result;
    HashMap<String, String> local_digests;
    // NB: The device that starts a sync has nobody to defer to; its items count as they are.
    auto others_have_items = any_of(remotes, [](auto const* remote) { return !remote->is_empty(); });
    auto is_first_sync = seen.is_empty() && first_sync_time && others_have_items;

    // What this device has, and since when.
    for (auto const& [id, data] : local) {
        auto local_digest = digest(digest_key, data);
        auto modified = is_first_sync ? min(first_sync_time(data), now) : now;
        if (auto last = seen.get(id); last.has_value() && !last->deleted && last->digest == local_digest)
            modified = last->modified;
        result.merged.set(id, { modified, false, data });
        local_digests.set(id, move(local_digest));
    }
    // What was removed here since the last sync, or before it and not yet forgotten.
    for (auto const& [id, last] : seen) {
        if (local.contains(id))
            continue;
        result.merged.set(id, { last.deleted ? last.modified : now, true, {} });
    }

    for (auto const* remote : remotes)
        merge_into(result.merged, *remote);
    prune_tombstones(result.merged, now);

    for (auto const& [id, record] : result.merged) {
        if (record.deleted) {
            if (local.contains(id))
                result.removed.append(id);
            result.seen.set(id, { record.modified, true, {} });
            continue;
        }
        auto record_digest = digest(digest_key, record.data);
        if (auto local_digest = local_digests.get(id); !local_digest.has_value() || *local_digest != record_digest)
            result.changed.set(id, record.data);
        result.seen.set(id, { record.modified, false, move(record_digest) });
    }
    quick_sort(result.removed);
    return result;
}

Collection merge_remote_only(Vector<Collection const*> const& remotes, i64 now)
{
    Collection merged;
    for (auto const* remote : remotes)
        merge_into(merged, *remote);
    prune_tombstones(merged, now);
    return merged;
}

JsonObject serialize_collection(Collection const& collection)
{
    // NB: The items are written in a fixed order, so that a file only changes when what it holds does.
    Vector<String> ids;
    for (auto const& it : collection)
        ids.append(it.key);
    quick_sort(ids);

    JsonObject object;
    for (auto const& id : ids) {
        auto const& record = collection.get(id).value();
        JsonObject item;
        item.set("m"sv, record.modified);
        if (record.deleted)
            item.set("d"sv, true);
        else
            item.set("v"sv, record.data);
        object.set(id, move(item));
    }
    return object;
}

Collection parse_collection(JsonObject const& object)
{
    Collection collection;
    object.for_each_member([&](String const& id, JsonValue const& value) {
        if (!value.is_object())
            return;
        auto const& item = value.as_object();
        auto modified = item.get_i64("m"sv);
        if (!modified.has_value())
            return;
        Record record;
        record.modified = *modified;
        record.deleted = item.get_bool("d"sv).value_or(false);
        if (!record.deleted) {
            auto data = item.get("v"sv);
            if (!data.has_value() || data->is_null())
                return;
            record.data = *data;
        }
        collection.set(id, move(record));
    });
    return collection;
}

JsonObject serialize_seen(SeenCollection const& seen)
{
    JsonObject object;
    for (auto const& [id, item] : seen) {
        JsonObject entry;
        entry.set("m"sv, item.modified);
        if (item.deleted)
            entry.set("d"sv, true);
        else
            entry.set("h"sv, item.digest);
        object.set(id, move(entry));
    }
    return object;
}

SeenCollection parse_seen(JsonObject const& object)
{
    SeenCollection seen;
    object.for_each_member([&](String const& id, JsonValue const& value) {
        if (!value.is_object())
            return;
        auto const& entry = value.as_object();
        auto modified = entry.get_i64("m"sv);
        if (!modified.has_value())
            return;
        SeenItem item;
        item.modified = *modified;
        item.deleted = entry.get_bool("d"sv).value_or(false);
        if (!item.deleted) {
            auto hash = entry.get_string("h"sv);
            if (!hash.has_value())
                return;
            item.digest = *hash;
        }
        seen.set(id, move(item));
    });
    return seen;
}

// NB: The favicon of a bookmark is not synced: each device finds it again when the site is visited.
static void flatten_bookmark_level(JsonArray const& items, StringView parent, HashMap<String, JsonValue>& flat)
{
    size_t position = 0;
    items.for_each([&](JsonValue const& value) {
        if (!value.is_object())
            return;
        auto const& item = value.as_object();
        auto id = item.get_string("id"sv);
        auto type = item.get_string("type"sv);
        if (!id.has_value() || !type.has_value() || !type->is_one_of("bookmark"sv, "folder"sv) || flat.contains(*id))
            return;

        JsonObject record;
        record.set("type"sv, *type);
        record.set("parent"sv, parent);
        record.set("position"sv, position++);
        if (auto title = item.get_string("title"sv); title.has_value())
            record.set("title"sv, *title);
        if (*type == "bookmark"sv) {
            auto url = item.get_string("url"sv);
            if (!url.has_value())
                return;
            record.set("url"sv, *url);
        }
        record.set("dateAdded"sv, item.get_i64("dateAdded"sv).value_or(0));
        flat.set(*id, move(record));

        if (*type == "folder"sv) {
            if (auto children = item.get_array("children"sv); children.has_value())
                flatten_bookmark_level(*children, *id, flat);
        }
    });
}

HashMap<String, JsonValue> flatten_bookmarks(JsonArray const& tree)
{
    HashMap<String, JsonValue> flat;
    flatten_bookmark_level(tree, ""sv, flat);
    return flat;
}

JsonArray build_bookmark_tree(Collection const& collection)
{
    struct Node {
        String id;
        String parent;
        u64 position { 0 };
        JsonObject const* record { nullptr };
    };
    HashMap<String, Node> nodes;
    for (auto const& [id, record] : collection) {
        if (record.deleted || !record.data.is_object())
            continue;
        auto const& object = record.data.as_object();
        auto type = object.get_string("type"sv);
        if (!type.has_value() || !type->is_one_of("bookmark"sv, "folder"sv))
            continue;
        if (*type == "bookmark"sv && !object.get_string("url"sv).has_value())
            continue;
        nodes.set(id, { id, object.get_string("parent"sv).value_or({}), object.get_u64("position"sv).value_or(0), &object });
    }

    // An item whose folder is gone, or is no folder, or lies inside the item itself, goes to the top level.
    auto is_folder = [&](String const& id) {
        auto node = nodes.get(id);
        return node.has_value() && node->record->get_string("type"sv) == "folder"sv;
    };
    for (auto& [id, node] : nodes) {
        if (node.parent.is_empty())
            continue;
        if (!is_folder(node.parent)) {
            node.parent = {};
            continue;
        }
        auto ancestor = node.parent;
        for (size_t depth = 0; !ancestor.is_empty(); ++depth) {
            if (ancestor == id || depth > nodes.size()) {
                node.parent = {};
                break;
            }
            ancestor = nodes.get(ancestor)->parent;
        }
    }

    HashMap<String, Vector<Node const*>> children_of;
    for (auto const& [id, node] : nodes)
        children_of.ensure(node.parent).append(&node);
    for (auto& [parent, children] : children_of) {
        quick_sort(children, [](auto const* a, auto const* b) {
            if (a->position != b->position)
                return a->position < b->position;
            return a->id < b->id;
        });
    }

    Function<JsonArray(String const&)> build_level = [&](String const& parent) {
        JsonArray items;
        auto children = children_of.get(parent);
        if (!children.has_value())
            return items;
        // NB: Two devices that had the same bookmark before their first sync have it twice; the second of the same
        //     address and title in a folder is left out, which every device does alike, so that it goes everywhere.
        HashTable<String> bookmarks_here;
        for (auto const* node : *children) {
            auto const& record = *node->record;
            if (record.get_string("type"sv) == "bookmark"sv) {
                auto key = MUST(String::formatted("{}\n{}", record.get_string("url"sv).value(), record.get_string("title"sv).value_or({})));
                if (bookmarks_here.set(key) != HashSetResult::InsertedNewEntry)
                    continue;
            }
            JsonObject item;
            item.set("id"sv, node->id);
            auto date_added = record.get_i64("dateAdded"sv).value_or(0);
            item.set("dateAdded"sv, date_added);
            item.set("lastModified"sv, date_added);
            auto type = record.get_string("type"sv).value();
            item.set("type"sv, type);
            if (auto title = record.get_string("title"sv); title.has_value())
                item.set("title"sv, *title);
            if (type == "bookmark"sv)
                item.set("url"sv, record.get_string("url"sv).value());
            else
                item.set("children"sv, build_level(node->id));
            items.must_append(move(item));
        }
        return items;
    };
    return build_level({});
}

static ErrorOr<ByteBuffer> random_bytes(size_t size)
{
    auto bytes = TRY(ByteBuffer::create_uninitialized(size));
    fill_with_random(bytes.bytes());
    return bytes;
}

ErrorOr<Keyring> keyring_from_data_key(ReadonlyBytes data_key)
{
    if (data_key.size() != KEY_SIZE)
        return Error::from_string_literal("The sync key has the wrong size");
    Keyring keyring;
    keyring.data_key = TRY(ByteBuffer::copy(data_key));
    // NB: The digests of the local state use a key of their own, derived from the data key, so they reveal nothing
    //     about what the files hold.
    Crypto::Hash::Hasher hasher { Crypto::Hash::HashKind::SHA256 };
    hasher.update("Dumango Sync digest"sv);
    hasher.update(data_key);
    keyring.digest_key = TRY(ByteBuffer::copy(hasher.finish().bytes()));
    return keyring;
}

static ErrorOr<ByteBuffer> derive_password_key(StringView password, ReadonlyBytes salt, Crypto::KDF::Argon2Parameters const& parameters)
{
    return Crypto::KDF::argon2id(password.bytes(), salt, parameters, KEY_SIZE);
}

ErrorOr<JsonObject> create_meta(StringView password, Keyring& keyring)
{
    if (password.length() < MINIMUM_PASSWORD_LENGTH)
        return Error::from_string_literal("The sync password is too short");

    Crypto::KDF::Argon2Parameters parameters;
    auto salt = TRY(random_bytes(SALT_SIZE));
    auto data_key = TRY(random_bytes(KEY_SIZE));
    auto password_key = TRY(derive_password_key(password, salt, parameters));
    auto sealed_key = Crypto::Cipher::aes_256_gcm_seal(password_key, data_key);
    secure_zero(password_key.data(), password_key.size());
    if (sealed_key.is_error()) {
        secure_zero(data_key.data(), data_key.size());
        return sealed_key.release_error();
    }
    keyring = TRY(keyring_from_data_key(data_key));
    secure_zero(data_key.data(), data_key.size());

    JsonObject kdf;
    kdf.set("algorithm"sv, "argon2id"sv);
    kdf.set("passes"sv, parameters.passes);
    kdf.set("lanes"sv, parameters.lanes);
    kdf.set("memoryKiB"sv, parameters.memory_kib);

    JsonObject meta;
    meta.set("format"sv, FORMAT_VERSION);
    meta.set("app"sv, "Dumango Browser"sv);
    meta.set("kdf"sv, move(kdf));
    meta.set("salt"sv, TRY(encode_base64url(salt, AK::OmitPadding::Yes)));
    meta.set("key"sv, TRY(encode_base64url(sealed_key.value(), AK::OmitPadding::Yes)));
    return meta;
}

ErrorOr<Optional<Keyring>> open_meta(JsonObject const& meta, StringView password)
{
    if (meta.get_u32("format"sv) != FORMAT_VERSION)
        return Error::from_string_literal("The sync uses a format this browser does not know");
    auto kdf = meta.get_object("kdf"sv);
    auto salt_text = meta.get_string("salt"sv);
    auto key_text = meta.get_string("key"sv);
    if (!kdf.has_value() || kdf->get_string("algorithm"sv) != "argon2id"sv || !salt_text.has_value() || !key_text.has_value())
        return Error::from_string_literal("The sync's sync.json is damaged");

    Crypto::KDF::Argon2Parameters parameters;
    parameters.passes = kdf->get_u32("passes"sv).value_or(parameters.passes);
    parameters.lanes = kdf->get_u32("lanes"sv).value_or(parameters.lanes);
    parameters.memory_kib = kdf->get_u32("memoryKiB"sv).value_or(parameters.memory_kib);
    // NB: Parameters far beyond the recommended ones would stall the browser, or use up its memory.
    if (parameters.passes < 1 || parameters.passes > 16 || parameters.lanes < 1 || parameters.lanes > 16
        || parameters.memory_kib < 8 * parameters.lanes || parameters.memory_kib > 1024 * 1024)
        return Error::from_string_literal("The sync's sync.json is damaged");

    auto salt = TRY(decode_base64url(*salt_text));
    auto sealed_key = TRY(decode_base64url(*key_text));
    auto password_key = TRY(derive_password_key(password, salt, parameters));
    auto data_key = Crypto::Cipher::aes_256_gcm_open(password_key, sealed_key);
    secure_zero(password_key.data(), password_key.size());
    if (data_key.is_error())
        return Optional<Keyring> {};
    auto keyring = keyring_from_data_key(data_key.value());
    secure_zero(data_key.value().data(), data_key.value().size());
    return Optional<Keyring> { TRY(move(keyring)) };
}

bool is_valid_device_id(StringView id)
{
    if (id.length() != 32)
        return false;
    for (auto c : id) {
        if (!is_ascii_hex_digit(c) || is_ascii_upper_alpha(c))
            return false;
    }
    return true;
}

ErrorOr<ByteBuffer> seal_device_file(DeviceFile const& file, Keyring const& keyring)
{
    JsonObject collections;
    for (auto const& [name, collection] : file.collections)
        collections.set(name, serialize_collection(collection));

    JsonObject json;
    json.set("format"sv, FORMAT_VERSION);
    json.set("device"sv, file.device_id);
    json.set("deviceName"sv, file.device_name);
    json.set("written"sv, file.written);
    json.set("collections"sv, move(collections));

    auto plaintext = json.serialized();
    auto compressed = TRY(Compress::ZlibCompressor::compress_all(plaintext.bytes()));
    auto sealed = TRY(Crypto::Cipher::aes_256_gcm_seal(keyring.data_key, compressed));
    secure_zero(compressed.data(), compressed.size());

    ByteBuffer output;
    TRY(output.try_append(FILE_MAGIC.bytes()));
    TRY(output.try_append(sealed));
    return output;
}

ErrorOr<DeviceFile> open_device_file(ReadonlyBytes bytes, Keyring const& keyring)
{
    if (!bytes.starts_with(FILE_MAGIC.bytes()))
        return Error::from_string_literal("The file is no sync file of Dumango Browser");
    auto compressed = TRY(Crypto::Cipher::aes_256_gcm_open(keyring.data_key, bytes.slice(FILE_MAGIC.length())));
    auto plaintext = Compress::ZlibDecompressor::decompress_all(compressed);
    secure_zero(compressed.data(), compressed.size());
    if (plaintext.is_error() || plaintext.value().size() > MAXIMUM_PLAINTEXT_SIZE)
        return Error::from_string_literal("The sync file is damaged");
    auto json = JsonValue::from_string(StringView { plaintext.value().bytes() });
    secure_zero(plaintext.value().data(), plaintext.value().size());
    if (json.is_error() || !json.value().is_object())
        return Error::from_string_literal("The sync file is damaged");
    auto const& object = json.value().as_object();
    if (object.get_u32("format"sv) != FORMAT_VERSION)
        return Error::from_string_literal("The sync file has a format this browser does not know");

    DeviceFile file;
    file.device_id = object.get_string("device"sv).value_or({});
    file.device_name = object.get_string("deviceName"sv).value_or({});
    file.written = object.get_i64("written"sv).value_or(0);
    if (auto collections = object.get_object("collections"sv); collections.has_value()) {
        for (auto name : COLLECTIONS) {
            if (auto collection = collections->get_object(name); collection.has_value())
                file.collections.set(MUST(String::from_utf8(name)), parse_collection(*collection));
        }
    }
    return file;
}

}
