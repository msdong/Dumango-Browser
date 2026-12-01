/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/ByteBuffer.h>
#include <AK/HashMap.h>
#include <AK/JsonObject.h>
#include <AK/JsonValue.h>
#include <AK/Optional.h>
#include <AK/String.h>
#include <AK/Vector.h>
#include <LibWebView/Forward.h>

// Syncing a profile's bookmarks, passwords, settings and reading list between devices. Every device writes one file of
// its own to a place the user chose (a folder or a WebDAV server), and reads those of the others. The files are sealed
// with a key that only the devices know, so the place sees nothing of what they hold.
namespace WebView::Sync {

// The collections that can be synced, by the name they have in the files.
constexpr auto BOOKMARKS = "bookmarks"sv;
constexpr auto PASSWORDS = "passwords"sv;
constexpr auto SETTINGS = "settings"sv;
constexpr auto READING_LIST = "readingList"sv;
constexpr Array COLLECTIONS { BOOKMARKS, PASSWORDS, SETTINGS, READING_LIST };

// A removed item is remembered this long, so that devices that sync less often hear of it too.
constexpr i64 TOMBSTONE_LIFETIME_MS = 180ll * 24 * 60 * 60 * 1000;

// One item of a collection as the devices know it: when it last changed, and what it is, or that it was removed.
struct Record {
    i64 modified { 0 };
    bool deleted { false };
    JsonValue data;
};
using Collection = HashMap<String, Record>;

// What this device last synced of an item: only a keyed digest of it, never the item itself, so that the local state
// holds no password.
struct SeenItem {
    i64 modified { 0 };
    bool deleted { false };
    String digest;
};
using SeenCollection = HashMap<String, SeenItem>;

struct MergeResult {
    Collection merged;
    SeenCollection seen;
    // What changes on this device: items to add or update, and items to remove.
    HashMap<String, JsonValue> changed;
    Vector<String> removed;
};

WEBVIEW_API String digest(ReadonlyBytes key, JsonValue const&);

// Merges the items of this device with the collections of all devices, the newest change of each item winning. An item
// that changed here since the last sync counts as changed now; one that is gone since then counts as removed now. At the
// first sync of a device, its items count as changed when they say they were, so that a new device does not overrule
// the others with what it starts out with.
using ItemTime = Function<i64(JsonValue const&)>;
WEBVIEW_API MergeResult merge(HashMap<String, JsonValue> const& local, SeenCollection const& seen, Vector<Collection const*> const& remotes, ReadonlyBytes digest_key, i64 now, ItemTime const& first_sync_time = {});

// The same for a collection this device cannot read now, such as locked passwords: the devices' collections are merged
// and passed on, and nothing changes here.
WEBVIEW_API Collection merge_remote_only(Vector<Collection const*> const& remotes, i64 now);

WEBVIEW_API JsonObject serialize_collection(Collection const&);
WEBVIEW_API Collection parse_collection(JsonObject const&);

WEBVIEW_API JsonObject serialize_seen(SeenCollection const&);
WEBVIEW_API SeenCollection parse_seen(JsonObject const&);

// Bookmarks are a tree; they are synced as one item per bookmark or folder, each with its folder and place in it.
WEBVIEW_API HashMap<String, JsonValue> flatten_bookmarks(JsonArray const& tree);
WEBVIEW_API JsonArray build_bookmark_tree(Collection const&);

// The key of a sync, which seals every device's file. It is made once and kept on the target in sync.json, sealed
// with a key that the sync password derives with Argon2id; the password itself is kept nowhere.
struct Keyring {
    ByteBuffer data_key;
    ByteBuffer digest_key;
};

// Makes the content of a new sync.json, and the keyring it holds.
WEBVIEW_API ErrorOr<JsonObject> create_meta(StringView password, Keyring&);
// Opens the keyring of a sync.json with the password. Gives nothing if the password is wrong.
WEBVIEW_API ErrorOr<Optional<Keyring>> open_meta(JsonObject const& meta, StringView password);
WEBVIEW_API ErrorOr<Keyring> keyring_from_data_key(ReadonlyBytes data_key);

constexpr size_t MINIMUM_PASSWORD_LENGTH = 10;

// A device's file: what it knows of every collection, sealed with the data key.
struct DeviceFile {
    String device_id;
    String device_name;
    i64 written { 0 };
    HashMap<String, Collection> collections;
};
WEBVIEW_API ErrorOr<ByteBuffer> seal_device_file(DeviceFile const&, Keyring const&);
WEBVIEW_API ErrorOr<DeviceFile> open_device_file(ReadonlyBytes, Keyring const&);

WEBVIEW_API bool is_valid_device_id(StringView);

}
