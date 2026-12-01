/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/JsonArray.h>
#include <AK/LexicalPath.h>
#include <LibCore/StandardPaths.h>
#include <LibCore/System.h>
#include <LibFileSystem/FileSystem.h>
#include <LibTest/TestCase.h>
#include <LibWebView/PasswordStore.h>
#include <LibWebView/ReadingList.h>
#include <LibWebView/Sync.h>
#include <LibWebView/SyncTransport.h>

using namespace WebView::Sync;

static ByteBuffer test_key()
{
    return MUST(ByteBuffer::copy("0123456789abcdef0123456789abcdef"sv.bytes()));
}

static HashMap<String, JsonValue> items(std::initializer_list<std::pair<StringView, StringView>> list)
{
    HashMap<String, JsonValue> result;
    for (auto const& [id, value] : list)
        result.set(MUST(String::from_utf8(id)), MUST(String::from_utf8(value)));
    return result;
}

static ByteString temporary_directory(StringView name)
{
    return LexicalPath::join(Core::StandardPaths::tempfile_directory(), ByteString::formatted("test-sync-{}-{}", name, Core::System::getpid())).string();
}

TEST_CASE(devices_end_up_with_the_items_of_both)
{
    auto key = test_key();
    auto a = merge(items({ { "1"sv, "eins"sv } }), {}, {}, key, 1000);
    auto b = merge(items({ { "2"sv, "zwei"sv } }), {}, { &a.merged }, key, 2000);

    EXPECT_EQ(b.merged.size(), 2u);
    EXPECT_EQ(b.changed.size(), 1u);
    EXPECT(b.changed.contains("1"sv));
    EXPECT(b.removed.is_empty());

    auto a_again = merge(items({ { "1"sv, "eins"sv } }), a.seen, { &a.merged, &b.merged }, key, 3000);
    EXPECT_EQ(a_again.changed.size(), 1u);
    EXPECT(a_again.changed.contains("2"sv));
}

TEST_CASE(the_newest_change_of_an_item_wins)
{
    auto key = test_key();
    auto a = merge(items({ { "1"sv, "alt"sv } }), {}, {}, key, 1000);
    auto b = merge({}, {}, { &a.merged }, key, 2000);

    // Both change the item; the change of b is the later one.
    auto a2 = merge(items({ { "1"sv, "von a"sv } }), a.seen, { &a.merged, &b.merged }, key, 3000);
    auto b2 = merge(items({ { "1"sv, "von b"sv } }), b.seen, { &a2.merged, &b.merged }, key, 4000);
    EXPECT(b2.changed.is_empty());
    EXPECT_EQ(b2.merged.get("1"sv)->data.as_string(), "von b"sv);

    auto a3 = merge(items({ { "1"sv, "von a"sv } }), a2.seen, { &a2.merged, &b2.merged }, key, 5000);
    EXPECT_EQ(a3.changed.get("1"sv)->as_string(), "von b"sv);
}

TEST_CASE(an_unchanged_item_keeps_its_time_and_does_not_overrule)
{
    auto key = test_key();
    auto a = merge(items({ { "1"sv, "alt"sv } }), {}, {}, key, 1000);
    auto b = merge({}, {}, { &a.merged }, key, 2000);
    auto b2 = merge(items({ { "1"sv, "neu"sv } }), b.seen, { &a.merged, &b.merged }, key, 3000);

    // a did not touch the item and syncs much later: b's change still wins.
    auto a2 = merge(items({ { "1"sv, "alt"sv } }), a.seen, { &a.merged, &b2.merged }, key, 9000);
    EXPECT_EQ(a2.changed.get("1"sv)->as_string(), "neu"sv);
    EXPECT_EQ(a2.merged.get("1"sv)->modified, 3000);
}

TEST_CASE(a_removal_reaches_the_other_devices)
{
    auto key = test_key();
    auto a = merge(items({ { "1"sv, "eins"sv }, { "2"sv, "zwei"sv } }), {}, {}, key, 1000);
    auto b = merge({}, {}, { &a.merged }, key, 2000);

    auto a2 = merge(items({ { "2"sv, "zwei"sv } }), a.seen, { &a.merged, &b.merged }, key, 3000);
    EXPECT(a2.merged.get("1"sv)->deleted);
    EXPECT(a2.removed.is_empty());

    auto b2 = merge(items({ { "1"sv, "eins"sv }, { "2"sv, "zwei"sv } }), b.seen, { &a2.merged, &b.merged }, key, 4000);
    EXPECT_EQ(b2.removed.size(), 1u);
    EXPECT_EQ(b2.removed[0], "1"sv);
}

TEST_CASE(an_item_changed_after_its_removal_stays)
{
    auto key = test_key();
    auto a = merge(items({ { "1"sv, "eins"sv } }), {}, {}, key, 1000);
    auto b = merge({}, {}, { &a.merged }, key, 2000);
    auto a2 = merge({}, a.seen, { &a.merged }, key, 3000);
    auto b2 = merge(items({ { "1"sv, "geändert"sv } }), b.seen, { &a2.merged, &b.merged }, key, 4000);
    EXPECT(b2.removed.is_empty());
    EXPECT(!b2.merged.get("1"sv)->deleted);
}

TEST_CASE(a_new_device_does_not_overrule_the_others)
{
    auto key = test_key();
    auto a = merge(items({ { "theme"sv, "dunkel"sv } }), {}, {}, key, 5000);
    ItemTime oldest = [](JsonValue const&) { return i64 { 0 }; };
    auto b = merge(items({ { "theme"sv, "hell"sv } }), {}, { &a.merged }, key, 9000, oldest);
    EXPECT_EQ(b.changed.get("theme"sv)->as_string(), "dunkel"sv);
}

TEST_CASE(old_removals_are_forgotten)
{
    auto key = test_key();
    Collection remote;
    remote.set("alt"_string, { 1000, true, {} });
    auto result = merge({}, {}, { &remote }, key, 1000 + TOMBSTONE_LIFETIME_MS + 1);
    EXPECT(result.merged.is_empty());
}

TEST_CASE(the_sync_password_opens_the_key)
{
    Keyring keyring;
    auto meta = MUST(create_meta("ein langes Sync-Passwort"sv, keyring));
    EXPECT(!meta.serialized().contains("Sync-Passwort"sv));

    auto opened = MUST(open_meta(meta, "ein langes Sync-Passwort"sv));
    EXPECT(opened.has_value());
    EXPECT_EQ(opened->data_key, keyring.data_key);

    auto wrong = MUST(open_meta(meta, "ein falsches Passwort"sv));
    EXPECT(!wrong.has_value());

    EXPECT(create_meta("kurz"sv, keyring).is_error());
}

TEST_CASE(a_device_file_is_sealed)
{
    auto data_key = test_key();
    auto keyring = MUST(keyring_from_data_key(data_key));
    DeviceFile file;
    file.device_id = "0123456789abcdef0123456789abcdef"_string;
    file.device_name = "Laptop"_string;
    file.written = 1234;
    Collection passwords;
    JsonObject login;
    login.set("password"sv, "geheim123"sv);
    passwords.set("l:https://example.com\nanna"_string, { 1000, false, login });
    passwords.set("weg"_string, { 2000, true, {} });
    file.collections.set("passwords"_string, move(passwords));

    auto sealed = MUST(seal_device_file(file, keyring));
    EXPECT(!StringView { sealed.data(), sealed.size() }.contains("geheim123"sv));
    EXPECT(!StringView { sealed.data(), sealed.size() }.contains("Laptop"sv));

    auto opened = MUST(open_device_file(sealed, keyring));
    EXPECT_EQ(opened.device_id, file.device_id);
    EXPECT_EQ(opened.device_name, "Laptop"sv);
    EXPECT_EQ(opened.written, 1234);
    auto const& collection = opened.collections.get("passwords"sv).value();
    EXPECT_EQ(collection.size(), 2u);
    EXPECT(collection.get("weg"sv)->deleted);
    EXPECT_EQ(collection.get("l:https://example.com\nanna"sv)->data.as_object().get_string("password"sv).value(), "geheim123"sv);

    // Another key, or a changed byte, opens nothing.
    auto other_key = MUST(ByteBuffer::copy("fedcba9876543210fedcba9876543210"sv.bytes()));
    auto other = MUST(keyring_from_data_key(other_key));
    EXPECT(open_device_file(sealed, other).is_error());
    sealed[sealed.size() - 3] ^= 1;
    EXPECT(open_device_file(sealed, keyring).is_error());
}

static JsonArray sample_bookmarks()
{
    auto json = MUST(JsonValue::from_string(R"([
        { "id": "a", "type": "bookmark", "url": "https://a.example/", "title": "A", "dateAdded": 1 },
        { "id": "f", "type": "folder", "title": "Ordner", "dateAdded": 2, "children": [
            { "id": "b", "type": "bookmark", "url": "https://b.example/", "title": "B", "dateAdded": 3 },
            { "id": "g", "type": "folder", "title": "Innen", "dateAdded": 4, "children": [] }
        ] }
    ])"sv));
    return json.as_array();
}

static Collection as_collection(HashMap<String, JsonValue> const& flat)
{
    Collection collection;
    for (auto const& [id, data] : flat)
        collection.set(id, { 1, false, data });
    return collection;
}

TEST_CASE(bookmarks_survive_flattening)
{
    auto flat = flatten_bookmarks(sample_bookmarks());
    EXPECT_EQ(flat.size(), 4u);
    EXPECT_EQ(flat.get("b"sv)->as_object().get_string("parent"sv).value(), "f"sv);

    auto tree = build_bookmark_tree(as_collection(flat));
    EXPECT_EQ(tree.size(), 2u);
    EXPECT_EQ(tree[0].as_object().get_string("id"sv).value(), "a"sv);
    auto const& folder = tree[1].as_object();
    EXPECT_EQ(folder.get_string("title"sv).value(), "Ordner"sv);
    EXPECT_EQ(folder.get_array("children"sv)->size(), 2u);

    // The tree it gives flattens to the same items again.
    auto again = flatten_bookmarks(tree);
    for (auto const& [id, data] : flat)
        EXPECT(again.get(id)->equals(data));
}

TEST_CASE(bookmarks_without_their_folder_go_to_the_top)
{
    auto flat = flatten_bookmarks(sample_bookmarks());
    auto collection = as_collection(flat);
    collection.set("f"_string, { 5, true, {} });
    // A folder inside itself goes to the top as well.
    auto inner = flat.get("g"sv)->as_object();
    inner.set("parent"sv, "g"sv);
    collection.set("g"_string, { 5, false, inner });

    auto tree = build_bookmark_tree(collection);
    EXPECT_EQ(tree.size(), 3u);
}

TEST_CASE(the_same_bookmark_twice_in_a_folder_is_kept_once)
{
    auto flat = flatten_bookmarks(sample_bookmarks());
    auto collection = as_collection(flat);
    auto copy = flat.get("a"sv)->as_object();
    collection.set("z"_string, { 1, false, copy });
    auto tree = build_bookmark_tree(collection);
    EXPECT_EQ(tree.size(), 2u);
}

TEST_CASE(a_folder_holds_the_files_of_the_devices)
{
    auto folder = temporary_directory("folder"sv);
    (void)FileSystem::remove(folder, FileSystem::RecursionMode::Allowed);
    MUST(Core::System::mkdir(folder, 0700));

    auto transport = create_folder_transport(folder);
    bool done = false;
    transport->prepare([&](Optional<TransportError> error) {
        EXPECT(!error.has_value());
        done = true;
    });
    EXPECT(done);

    auto name = "devices/0123456789abcdef0123456789abcdef.dsync"sv;
    transport->write(name, MUST(ByteBuffer::copy("Inhalt"sv.bytes())), [](Optional<TransportError> error) { EXPECT(!error.has_value()); });
    transport->read(name, [](TransportResult<Optional<ByteBuffer>> result) {
        auto const& bytes = result.get<Optional<ByteBuffer>>();
        EXPECT(bytes.has_value());
        EXPECT_EQ(StringView(bytes->data(), bytes->size()), "Inhalt"sv);
    });
    transport->read("sync.json"sv, [](TransportResult<Optional<ByteBuffer>> result) {
        EXPECT(!result.get<Optional<ByteBuffer>>().has_value());
    });
    transport->list_devices([](TransportResult<HashMap<String, String>> result) {
        auto const& devices = result.get<HashMap<String, String>>();
        EXPECT_EQ(devices.size(), 1u);
        EXPECT(devices.contains("0123456789abcdef0123456789abcdef"sv));
    });
    // Nothing outside its directory is read or written.
    transport->read("../../etc/passwd"sv, [](TransportResult<Optional<ByteBuffer>> result) {
        EXPECT(result.has<TransportError>());
    });
    transport->write("devices/../sync.json"sv, {}, [](Optional<TransportError> error) { EXPECT(error.has_value()); });

    MUST(FileSystem::remove(folder, FileSystem::RecursionMode::Allowed));
}

TEST_CASE(webdav_needs_https)
{
    EXPECT(check_webdav_url("https://cloud.example.org/dav/"sv) == OptionalNone {});
    EXPECT(check_webdav_url("http://localhost:8080/"sv) == OptionalNone {});
    EXPECT(check_webdav_url("http://cloud.example.org/dav/"sv).has_value());
    EXPECT(check_webdav_url("ftp://cloud.example.org/"sv).has_value());
}

TEST_CASE(synced_passwords_are_taken_over)
{
    auto directory = temporary_directory("passwords"sv);
    (void)FileSystem::remove(directory, FileSystem::RecursionMode::Allowed);
    {
        auto store = MUST(WebView::PasswordStore::create(directory));
        MUST(store.save("https://example.com"_string, "anna"_string, "alt"sv));
        MUST(store.save("https://example.org"_string, "ben"_string, "weg"sv));

        Vector<WebView::SyncedLoginChange> changes;
        changes.append({ "https://example.com"_string, "anna"_string, "neu"_string, UnixDateTime::from_milliseconds_since_epoch(1), UnixDateTime::from_milliseconds_since_epoch(2) });
        changes.append({ "https://example.org"_string, "ben"_string, {}, {}, {} });
        changes.append({ "https://example.net"_string, "carla"_string, "dazu"_string, UnixDateTime::from_milliseconds_since_epoch(3), UnixDateTime::from_milliseconds_since_epoch(4) });
        MUST(store.apply_sync(changes, { "https://nie.example"_string }, {}));
    }
    auto store = MUST(WebView::PasswordStore::create(directory));
    EXPECT_EQ(store.logins().size(), 2u);
    auto anna = store.logins_for("https://example.com"sv);
    EXPECT_EQ(MUST(store.password(anna[0]->id)), "neu"sv);
    EXPECT_EQ(anna[0]->changed_at.milliseconds_since_epoch(), 2);
    EXPECT(store.logins_for("https://example.org"sv).is_empty());
    EXPECT(store.is_never_saved("https://nie.example"sv));
    MUST(FileSystem::remove(directory, FileSystem::RecursionMode::Allowed));
}

TEST_CASE(synced_articles_are_taken_over)
{
    auto list = WebView::ReadingList::create({});
    WebView::ReadingListEntry kept;
    kept.url = "https://a.example/"_string;
    kept.title = "A"_string;
    kept.added_at = UnixDateTime::from_milliseconds_since_epoch(10);
    auto kept_id = list.add(kept);
    WebView::ReadingListEntry removed;
    removed.url = "https://b.example/"_string;
    removed.title = "B"_string;
    list.add(removed);

    Vector<WebView::ReadingListEntry> entries;
    WebView::ReadingListEntry changed = kept;
    changed.title = "A, neu"_string;
    changed.read = true;
    entries.append(changed);
    WebView::ReadingListEntry added;
    added.url = "https://c.example/"_string;
    added.title = "C"_string;
    added.added_at = UnixDateTime::from_milliseconds_since_epoch(20);
    entries.append(added);
    list.apply_sync(move(entries), { "https://b.example/"_string });

    EXPECT_EQ(list.entries().size(), 2u);
    EXPECT_EQ(list.entries()[0].url, "https://c.example/"sv);
    auto a = list.find_by_url("https://a.example/"sv);
    EXPECT_EQ(a->id, kept_id);
    EXPECT_EQ(a->title, "A, neu"sv);
    EXPECT(a->read);
}
