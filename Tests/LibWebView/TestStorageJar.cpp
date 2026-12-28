/*
 * Copyright (c) 2026, Luke Wilde <luke@ladybird.org>
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/NonnullOwnPtr.h>
#include <AK/QuickSort.h>
#include <AK/Vector.h>
#include <LibCore/EventLoop.h>
#include <LibCore/System.h>
#include <LibDatabase/Database.h>
#include <LibTest/TemporaryDirectory.h>
#include <LibTest/TestCase.h>
#include <LibWebView/CanonicalTraversable.h>
#include <LibWebView/ProfileSavingLock.h>
#include <LibWebView/StorageJar.h>

static NonnullRefPtr<WebView::CanonicalSessionHistoryEntry> initial_history_entry()
{
    return MUST(WebView::CanonicalSessionHistoryEntry::create_from_descriptor(Web::HTML::create_initial_session_history_entry_descriptor({}, {}, {})));
}

TEST_CASE(storage_round_trips_on_fresh_database)
{
    auto database = TRY_OR_FAIL(Database::Database::create_memory_backed());
    EXPECT_EQ(TRY_OR_FAIL(WebView::StorageJar::migrate_schema(*database)), Database::MigrationOutcome::Success);

    auto jar = TRY_OR_FAIL(WebView::StorageJar::create(*database));

    EXPECT_EQ(jar->get_item(WebView::StorageEndpointType::LocalStorage, "https://example.com"_string, "foo"_utf16), Optional<Utf16String> {});
    jar->set_item(WebView::StorageEndpointType::LocalStorage, "https://example.com"_string, "foo"_utf16, "bar"_utf16);
    EXPECT_EQ(jar->get_item(WebView::StorageEndpointType::LocalStorage, "https://example.com"_string, "foo"_utf16), Optional<Utf16String> { "bar"_utf16 });

    EXPECT_EQ(TRY_OR_FAIL(database->schema_version("WebStorage"sv)), Optional<u32> { 2u });
}

TEST_CASE(newer_storage_schema_reports_database_too_new)
{
    auto database = TRY_OR_FAIL(Database::Database::create_memory_backed());

    TRY_OR_FAIL(database->execute_raw("CREATE TABLE SchemaVersions (store TEXT PRIMARY KEY, version INTEGER NOT NULL);"));
    TRY_OR_FAIL(database->execute_raw("INSERT INTO SchemaVersions (store, version) VALUES ('WebStorage', 99);"));

    EXPECT_EQ(TRY_OR_FAIL(WebView::StorageJar::migrate_schema(*database)), Database::MigrationOutcome::DatabaseTooNew);
    EXPECT_EQ(TRY_OR_FAIL(WebView::StorageJar::migrate_schema(*database, Database::MigrationMode::CheckOnly)), Database::MigrationOutcome::DatabaseTooNew);
}

TEST_CASE(storage_schema_version_2_database_migrates_cleanly)
{
    auto database = TRY_OR_FAIL(Database::Database::create_memory_backed());

    // Databases written while schema version 2 shipped must still migrate, not be rejected as too new.
    TRY_OR_FAIL(database->execute_raw(R"#(
        CREATE TABLE WebStorage (
            storage_endpoint INTEGER,
            storage_key TEXT,
            bottle_key TEXT,
            bottle_value TEXT,
            last_access_time INTEGER,
            PRIMARY KEY(storage_endpoint, storage_key, bottle_key)
        );
    )#"));
    TRY_OR_FAIL(database->execute_raw("CREATE TABLE SchemaVersions (store TEXT PRIMARY KEY, version INTEGER NOT NULL);"));
    TRY_OR_FAIL(database->execute_raw("INSERT INTO SchemaVersions (store, version) VALUES ('WebStorage', 2);"));

    EXPECT_EQ(TRY_OR_FAIL(WebView::StorageJar::migrate_schema(*database)), Database::MigrationOutcome::Success);

    auto jar = TRY_OR_FAIL(WebView::StorageJar::create(*database));
    jar->set_item(WebView::StorageEndpointType::LocalStorage, "https://example.com"_string, "foo"_utf16, "bar"_utf16);
    EXPECT_EQ(jar->get_item(WebView::StorageEndpointType::LocalStorage, "https://example.com"_string, "foo"_utf16), Optional<Utf16String> { "bar"_utf16 });
}

TEST_CASE(storage_usage_tracks_item_sizes)
{
    auto jar = WebView::StorageJar::create();

    jar->set_item(WebView::StorageEndpointType::LocalStorage, "https://example.com"_string, "key"_utf16, "value"_utf16);
    EXPECT_EQ(jar->usage("https://example.com"_string), 8u);

    jar->set_item(WebView::StorageEndpointType::LocalStorage, "https://example.com"_string, "key"_utf16, "v"_utf16);
    EXPECT_EQ(jar->usage("https://example.com"_string), 4u);

    jar->remove_item(WebView::StorageEndpointType::LocalStorage, "https://example.com"_string, "key"_utf16);
    EXPECT_EQ(jar->usage("https://example.com"_string), 0u);
}

TEST_CASE(storage_usage_counts_utf8_bytes_not_code_units)
{
    auto jar = WebView::StorageJar::create();

    jar->set_item(WebView::StorageEndpointType::LocalStorage, "https://example.com"_string, "k"_utf16, "\u00e9"_utf16);
    EXPECT_EQ(jar->usage("https://example.com"_string), 3u);

    jar->set_item(WebView::StorageEndpointType::LocalStorage, "https://example.com"_string, "k"_utf16, "\U0001f600"_utf16);
    EXPECT_EQ(jar->usage("https://example.com"_string), 5u);
}

TEST_CASE(legacy_cloning_a_canonical_traversable_creates_an_independent_copy)
{
    WebView::CanonicalTraversable source { {}, initial_history_entry() };
    WebView::CanonicalTraversable clone { {}, initial_history_entry() };

    source.session_storage().set_item(WebView::StorageEndpointType::SessionStorage, "https://a.example"_string, "key"_utf16, "source"_utf16);
    source.session_storage().set_item(WebView::StorageEndpointType::SessionStorage, "https://b.example"_string, "other"_utf16, "preserved"_utf16);

    clone.clone_session_storage_from(source);
    clone.session_storage().set_item(WebView::StorageEndpointType::SessionStorage, "https://a.example"_string, "key"_utf16, "clone"_utf16);

    EXPECT_EQ(source.session_storage().get_item(WebView::StorageEndpointType::SessionStorage, "https://a.example"_string, "key"_utf16), Optional<Utf16String> { "source"_utf16 });
    EXPECT_EQ(clone.session_storage().get_item(WebView::StorageEndpointType::SessionStorage, "https://a.example"_string, "key"_utf16), Optional<Utf16String> { "clone"_utf16 });
    EXPECT_EQ(clone.session_storage().get_item(WebView::StorageEndpointType::SessionStorage, "https://b.example"_string, "other"_utf16), Optional<Utf16String> { "preserved"_utf16 });
}

TEST_CASE(storage_quota_is_enforced_per_storage_key)
{
    auto jar = WebView::StorageJar::create();

    auto large_value = Utf16String::repeated('x', Web::StorageAPI::StorageEndpoint::LOCAL_STORAGE_QUOTA / 2 - 16);

    EXPECT(jar->set_item(WebView::StorageEndpointType::LocalStorage, "https://example.com"_string, "a"_utf16, large_value).has<Optional<Utf16String>>());
    EXPECT(jar->set_item(WebView::StorageEndpointType::LocalStorage, "https://example.com"_string, "b"_utf16, large_value).has<Optional<Utf16String>>());

    // A third value exceeds the quota for this storage key.
    EXPECT(jar->set_item(WebView::StorageEndpointType::LocalStorage, "https://example.com"_string, "c"_utf16, large_value).has<WebView::StorageOperationError>());

    // A different storage key has its own quota.
    EXPECT(jar->set_item(WebView::StorageEndpointType::LocalStorage, "https://other.example"_string, "a"_utf16, large_value).has<Optional<Utf16String>>());
}

// Access times have microsecond resolution, so a moment "after" the last write needs a pause on both sides.
static UnixDateTime a_moment_later()
{
    MUST(Core::System::sleep_ms(2));
    auto since = UnixDateTime::now();
    MUST(Core::System::sleep_ms(2));
    return since;
}

TEST_CASE(set_emits_once_per_change)
{
    auto jar = WebView::StorageJar::create();
    Vector<WebView::StorageChange> changes;
    jar->on_change = [&changes](WebView::StorageChange const& change) { changes.append(change); };

    jar->set_item(WebView::StorageEndpointType::LocalStorage, "https://example.com"_string, "a"_utf16, "1"_utf16);
    EXPECT_EQ(changes.size(), 1u);
    EXPECT_EQ(changes[0].type, WebView::StorageChange::Type::Set);
    EXPECT_EQ(changes[0].storage_endpoint, WebView::StorageEndpointType::LocalStorage);
    EXPECT_EQ(changes[0].storage_key, "https://example.com"_string);
    EXPECT_EQ(changes[0].key, Optional<Utf16String> { "a"_utf16 });
    EXPECT_EQ(changes[0].old_value, Optional<Utf16String> {});
    EXPECT_EQ(changes[0].new_value, Optional<Utf16String> { "1"_utf16 });

    jar->set_item(WebView::StorageEndpointType::LocalStorage, "https://example.com"_string, "a"_utf16, "1"_utf16);
    EXPECT_EQ(changes.size(), 1u);

    jar->set_item(WebView::StorageEndpointType::LocalStorage, "https://example.com"_string, "a"_utf16, "2"_utf16);
    EXPECT_EQ(changes.size(), 2u);
    EXPECT_EQ(changes[1].old_value, Optional<Utf16String> { "1"_utf16 });
    EXPECT_EQ(changes[1].new_value, Optional<Utf16String> { "2"_utf16 });

    // A refused write changes nothing, so it reports nothing.
    auto too_large = Utf16String::repeated('x', Web::StorageAPI::StorageEndpoint::LOCAL_STORAGE_QUOTA);
    EXPECT(jar->set_item(WebView::StorageEndpointType::LocalStorage, "https://example.com"_string, "b"_utf16, too_large).has<WebView::StorageOperationError>());
    EXPECT_EQ(changes.size(), 2u);
}

TEST_CASE(remove_emits_only_for_existing)
{
    auto jar = WebView::StorageJar::create();
    Vector<WebView::StorageChange> changes;
    jar->on_change = [&changes](WebView::StorageChange const& change) { changes.append(change); };

    jar->remove_item(WebView::StorageEndpointType::LocalStorage, "https://example.com"_string, "a"_utf16);
    EXPECT_EQ(changes.size(), 0u);

    jar->set_item(WebView::StorageEndpointType::LocalStorage, "https://example.com"_string, "a"_utf16, "1"_utf16);
    jar->remove_item(WebView::StorageEndpointType::LocalStorage, "https://example.com"_string, "a"_utf16);
    EXPECT_EQ(changes.size(), 2u);
    EXPECT_EQ(changes[1].type, WebView::StorageChange::Type::Removed);
    EXPECT_EQ(changes[1].key, Optional<Utf16String> { "a"_utf16 });
    EXPECT_EQ(changes[1].old_value, Optional<Utf16String> { "1"_utf16 });
    EXPECT_EQ(changes[1].new_value, Optional<Utf16String> {});
}

TEST_CASE(clear_emits_only_when_nonempty)
{
    auto jar = WebView::StorageJar::create();
    Vector<WebView::StorageChange> changes;
    jar->on_change = [&changes](WebView::StorageChange const& change) { changes.append(change); };

    jar->clear_storage_key(WebView::StorageEndpointType::LocalStorage, "https://example.com"_string);
    EXPECT_EQ(changes.size(), 0u);

    jar->set_item(WebView::StorageEndpointType::LocalStorage, "https://example.com"_string, "a"_utf16, "1"_utf16);
    jar->clear_storage_key(WebView::StorageEndpointType::LocalStorage, "https://example.com"_string);
    EXPECT_EQ(changes.size(), 2u);
    EXPECT_EQ(changes[1].type, WebView::StorageChange::Type::Cleared);
    EXPECT_EQ(changes[1].storage_key, "https://example.com"_string);
    EXPECT_EQ(changes[1].key, Optional<Utf16String> {});
}

TEST_CASE(remove_items_accessed_since_emits_reset_per_affected_bottle)
{
    auto jar = WebView::StorageJar::create();
    jar->set_item(WebView::StorageEndpointType::LocalStorage, "https://a.example"_string, "k"_utf16, "1"_utf16);
    jar->set_item(WebView::StorageEndpointType::LocalStorage, "https://b.example"_string, "k"_utf16, "2"_utf16);
    jar->set_item(WebView::StorageEndpointType::SessionStorage, "https://b.example"_string, "k"_utf16, "3"_utf16);

    auto since = a_moment_later();
    jar->mark_accessed(WebView::StorageEndpointType::LocalStorage, "https://b.example"_string);

    Vector<WebView::StorageChange> changes;
    jar->on_change = [&changes](WebView::StorageChange const& change) { changes.append(change); };
    jar->remove_items_accessed_since(since);

    EXPECT_EQ(changes.size(), 1u);
    EXPECT_EQ(changes[0].type, WebView::StorageChange::Type::Reset);
    EXPECT_EQ(changes[0].storage_endpoint, WebView::StorageEndpointType::LocalStorage);
    EXPECT_EQ(changes[0].storage_key, "https://b.example"_string);
    EXPECT_EQ(jar->get_item(WebView::StorageEndpointType::LocalStorage, "https://a.example"_string, "k"_utf16), Optional<Utf16String> { "1"_utf16 });
    EXPECT_EQ(jar->get_item(WebView::StorageEndpointType::LocalStorage, "https://b.example"_string, "k"_utf16), Optional<Utf16String> {});
    EXPECT_EQ(jar->get_item(WebView::StorageEndpointType::SessionStorage, "https://b.example"_string, "k"_utf16), Optional<Utf16String> { "3"_utf16 });
}

// Opening a bottle stamps the bottle, not each of its items, yet clearing what was used since a moment still takes the
// whole bottle, and only that one.
TEST_CASE(remove_items_accessed_since_takes_opened_bottles_persisted)
{
    auto database = TRY_OR_FAIL(Database::Database::create_memory_backed());
    EXPECT_EQ(TRY_OR_FAIL(WebView::StorageJar::migrate_schema(*database)), Database::MigrationOutcome::Success);
    auto jar = TRY_OR_FAIL(WebView::StorageJar::create(*database));
    jar->set_item(WebView::StorageEndpointType::Caches, "https://a.example"_string, "k"_utf16, "1"_utf16);
    jar->set_item(WebView::StorageEndpointType::Caches, "https://b.example"_string, "k"_utf16, "2"_utf16);
    jar->set_item(WebView::StorageEndpointType::Caches, "https://b.example"_string, "l"_utf16, "3"_utf16);

    auto since = a_moment_later();
    EXPECT_EQ(jar->estimate_storage_size_accessed_since(since).since_requested_time, 0u);
    jar->mark_accessed(WebView::StorageEndpointType::Caches, "https://b.example"_string);
    EXPECT(jar->estimate_storage_size_accessed_since(since).since_requested_time > 0u);

    // A second jar on the same database finds the table it keeps the accesses in.
    auto second_jar = TRY_OR_FAIL(WebView::StorageJar::create(*database));

    Vector<WebView::StorageChange> changes;
    jar->on_change = [&changes](WebView::StorageChange const& change) { changes.append(change); };
    jar->remove_items_accessed_since(since);

    EXPECT_EQ(changes.size(), 1u);
    EXPECT_EQ(changes[0].type, WebView::StorageChange::Type::Reset);
    EXPECT_EQ(changes[0].storage_key, "https://b.example"_string);
    EXPECT_EQ(jar->get_item(WebView::StorageEndpointType::Caches, "https://a.example"_string, "k"_utf16), Optional<Utf16String> { "1"_utf16 });
    EXPECT_EQ(jar->get_item(WebView::StorageEndpointType::Caches, "https://b.example"_string, "k"_utf16), Optional<Utf16String> {});
    EXPECT_EQ(jar->get_item(WebView::StorageEndpointType::Caches, "https://b.example"_string, "l"_utf16), Optional<Utf16String> {});

    // What the site writes again is new, and was not opened since.
    jar->set_item(WebView::StorageEndpointType::Caches, "https://b.example"_string, "k"_utf16, "4"_utf16);
    auto later = a_moment_later();
    jar->remove_items_accessed_since(later);
    EXPECT_EQ(jar->get_item(WebView::StorageEndpointType::Caches, "https://b.example"_string, "k"_utf16), Optional<Utf16String> { "4"_utf16 });
}

static void get_item_does_not_mark_accessed_in(WebView::StorageJar& jar)
{
    jar.set_item(WebView::StorageEndpointType::LocalStorage, "https://example.com"_string, "k"_utf16, "1"_utf16);
    auto since = a_moment_later();

    EXPECT_EQ(jar.get_item(WebView::StorageEndpointType::LocalStorage, "https://example.com"_string, "k"_utf16), Optional<Utf16String> { "1"_utf16 });
    jar.remove_items_accessed_since(since);
    EXPECT_EQ(jar.get_item(WebView::StorageEndpointType::LocalStorage, "https://example.com"_string, "k"_utf16), Optional<Utf16String> { "1"_utf16 });

    jar.mark_accessed(WebView::StorageEndpointType::LocalStorage, "https://example.com"_string);
    jar.remove_items_accessed_since(since);
    EXPECT_EQ(jar.get_item(WebView::StorageEndpointType::LocalStorage, "https://example.com"_string, "k"_utf16), Optional<Utf16String> {});
}

TEST_CASE(get_item_does_not_mark_accessed_transient)
{
    auto jar = WebView::StorageJar::create();
    get_item_does_not_mark_accessed_in(*jar);
}

TEST_CASE(get_item_does_not_mark_accessed_persisted)
{
    auto database = TRY_OR_FAIL(Database::Database::create_memory_backed());
    EXPECT_EQ(TRY_OR_FAIL(WebView::StorageJar::migrate_schema(*database)), Database::MigrationOutcome::Success);
    auto jar = TRY_OR_FAIL(WebView::StorageJar::create(*database));
    get_item_does_not_mark_accessed_in(*jar);
}

static void bottle_usage_is_per_endpoint_in(WebView::StorageJar& jar)
{
    jar.set_item(WebView::StorageEndpointType::LocalStorage, "https://example.com"_string, "key"_utf16, "value"_utf16);
    jar.set_item(WebView::StorageEndpointType::SessionStorage, "https://example.com"_string, "k"_utf16, "\u00e9"_utf16);

    EXPECT_EQ(jar.bottle_usage(WebView::StorageEndpointType::LocalStorage, "https://example.com"_string), 8u);
    EXPECT_EQ(jar.bottle_usage(WebView::StorageEndpointType::SessionStorage, "https://example.com"_string), 3u);
    EXPECT_EQ(jar.bottle_usage(WebView::StorageEndpointType::LocalStorage, "https://other.example"_string), 0u);
    EXPECT_EQ(jar.usage("https://example.com"_string), 11u);
}

TEST_CASE(bottle_usage_is_per_endpoint_transient)
{
    auto jar = WebView::StorageJar::create();
    bottle_usage_is_per_endpoint_in(*jar);
}

TEST_CASE(bottle_usage_is_per_endpoint_persisted)
{
    auto database = TRY_OR_FAIL(Database::Database::create_memory_backed());
    EXPECT_EQ(TRY_OR_FAIL(WebView::StorageJar::migrate_schema(*database)), Database::MigrationOutcome::Success);
    auto jar = TRY_OR_FAIL(WebView::StorageJar::create(*database));
    bottle_usage_is_per_endpoint_in(*jar);
}

static void get_all_items_returns_every_pair_in(WebView::StorageJar& jar)
{
    jar.set_item(WebView::StorageEndpointType::LocalStorage, "https://example.com"_string, "a"_utf16, "1"_utf16);
    jar.set_item(WebView::StorageEndpointType::LocalStorage, "https://example.com"_string, "b"_utf16, "2"_utf16);
    jar.set_item(WebView::StorageEndpointType::SessionStorage, "https://example.com"_string, "c"_utf16, "3"_utf16);

    auto items = jar.get_all_items(WebView::StorageEndpointType::LocalStorage, "https://example.com"_string);
    EXPECT_EQ(items.size(), 2u);
    HashMap<Utf16String, Utf16String> by_key;
    for (auto const& item : items)
        by_key.set(item.key, item.value);
    EXPECT_EQ(by_key.get("a"_utf16), Optional<Utf16String> { "1"_utf16 });
    EXPECT_EQ(by_key.get("b"_utf16), Optional<Utf16String> { "2"_utf16 });
    EXPECT(jar.get_all_items(WebView::StorageEndpointType::LocalStorage, "https://other.example"_string).is_empty());
}

TEST_CASE(get_all_items_returns_every_pair_transient)
{
    auto jar = WebView::StorageJar::create();
    get_all_items_returns_every_pair_in(*jar);
}

TEST_CASE(get_all_items_returns_every_pair_persisted)
{
    auto database = TRY_OR_FAIL(Database::Database::create_memory_backed());
    EXPECT_EQ(TRY_OR_FAIL(WebView::StorageJar::migrate_schema(*database)), Database::MigrationOutcome::Success);
    auto jar = TRY_OR_FAIL(WebView::StorageJar::create(*database));
    get_all_items_returns_every_pair_in(*jar);
}

static void check_removing_items_for_a_site(WebView::StorageJar& jar)
{
    using WebView::StorageEndpointType;
    jar.set_item(StorageEndpointType::LocalStorage, "https://example.com"_string, "a"_utf16, "1"_utf16);
    jar.set_item(StorageEndpointType::LocalStorage, "https://www.example.com"_string, "b"_utf16, "2"_utf16);
    jar.set_item(StorageEndpointType::SessionStorage, "http://shop.example.com:8080"_string, "c"_utf16, "3"_utf16);
    // Another site, and one whose name only ends like the site's.
    jar.set_item(StorageEndpointType::LocalStorage, "https://example.org"_string, "d"_utf16, "4"_utf16);
    jar.set_item(StorageEndpointType::LocalStorage, "https://notexample.com"_string, "e"_utf16, "5"_utf16);

    EXPECT_EQ(jar.remove_items_for_site("example.com"sv), 3uz);

    EXPECT(!jar.get_item(StorageEndpointType::LocalStorage, "https://example.com"_string, "a"_utf16).has_value());
    EXPECT(!jar.get_item(StorageEndpointType::LocalStorage, "https://www.example.com"_string, "b"_utf16).has_value());
    EXPECT(!jar.get_item(StorageEndpointType::SessionStorage, "http://shop.example.com:8080"_string, "c"_utf16).has_value());
    EXPECT_EQ(jar.get_item(StorageEndpointType::LocalStorage, "https://example.org"_string, "d"_utf16), "4"_utf16);
    EXPECT_EQ(jar.get_item(StorageEndpointType::LocalStorage, "https://notexample.com"_string, "e"_utf16), "5"_utf16);

    // Nothing is left to remove.
    EXPECT_EQ(jar.remove_items_for_site("example.com"sv), 0uz);
}

TEST_CASE(removing_items_for_a_site_clears_its_origins_in_memory)
{
    auto jar = WebView::StorageJar::create();
    check_removing_items_for_a_site(*jar);
}

TEST_CASE(removing_items_for_a_site_clears_its_origins_on_disk)
{
    auto database = MUST(Database::Database::create_memory_backed());
    MUST(WebView::StorageJar::migrate_schema(*database));
    auto jar = MUST(WebView::StorageJar::create(*database));
    check_removing_items_for_a_site(*jar);
}

static void check_usage_by_site(WebView::StorageJar& jar)
{
    using WebView::StorageEndpointType;
    jar.set_item(StorageEndpointType::LocalStorage, "https://example.com"_string, "a"_utf16, "1"_utf16);
    jar.set_item(StorageEndpointType::LocalStorage, "https://www.example.com"_string, "b"_utf16, "22"_utf16);
    jar.set_item(StorageEndpointType::LocalStorage, "http://localhost:8000"_string, "c"_utf16, "3"_utf16);

    auto usage = jar.usage_by_site();
    EXPECT_EQ(usage.size(), 2uz);
    EXPECT_EQ(usage.get("example.com"sv)->storage_areas, 2uz);
    EXPECT_EQ(usage.get("example.com"sv)->size, jar.usage("https://example.com"_string) + jar.usage("https://www.example.com"_string));
    EXPECT_EQ(usage.get("localhost"sv)->storage_areas, 1uz);
}

TEST_CASE(storage_usage_is_reported_per_site_in_memory)
{
    auto jar = WebView::StorageJar::create();
    check_usage_by_site(*jar);
}

TEST_CASE(storage_usage_is_reported_per_site_on_disk)
{
    auto database = MUST(Database::Database::create_memory_backed());
    MUST(WebView::StorageJar::migrate_schema(*database));
    auto jar = MUST(WebView::StorageJar::create(*database));
    check_usage_by_site(*jar);
}

TEST_CASE(storage_size_is_estimated_on_another_thread)
{
    Core::EventLoop event_loop;
    Test::TemporaryDirectory directory { "TestStorageJar"sv };
    auto database = MUST(Database::Database::create(directory.path().string(), "Storage"sv));
    EXPECT_EQ(MUST(WebView::StorageJar::migrate_schema(*database, Database::MigrationMode::Apply)), Database::MigrationOutcome::Success);
    auto jar = MUST(WebView::StorageJar::create(*database));
    jar->set_item(Web::StorageAPI::StorageEndpointType::LocalStorage, "https://old.example"_string, "key"_utf16, "value"_utf16);
    MUST(Core::System::sleep_ms(2));
    auto since = UnixDateTime::now();
    jar->set_item(Web::StorageAPI::StorageEndpointType::Caches, "https://new.example"_string, "key"_utf16, "value"_utf16);

    Optional<Requests::CacheSizes> sizes;
    jar->estimate_storage_size_accessed_since(since, [&](auto estimated) { sizes = estimated; });
    event_loop.spin_until([&] { return sizes.has_value(); });

    EXPECT_EQ(sizes->total, 2 * ("https://old.example"sv.length() + "keyvalue"sv.length()));
    EXPECT_EQ(sizes->since_requested_time, sizes->total / 2);
    EXPECT_EQ(jar->estimate_storage_size_accessed_since(since).since_requested_time, sizes->since_requested_time);

    // Removing everything takes every bottle, whenever it was used.
    jar->remove_items_accessed_since(UnixDateTime::earliest());
    EXPECT_EQ(jar->estimate_storage_size_accessed_since(UnixDateTime::earliest()).total, 0u);
}

TEST_CASE(what_is_not_written_yet_can_be_read)
{
    using enum Web::StorageAPI::StorageEndpointType;
    Core::EventLoop event_loop;
    Test::TemporaryDirectory directory { "TestStorageJar"sv };
    auto path = directory.path().string();
    auto const key = "https://example.com"_string;
    auto sorted_keys = [&](auto& jar, auto endpoint) {
        auto keys = jar.get_all_keys(endpoint, key);
        quick_sort(keys, [](auto const& a, auto const& b) { return a.to_utf8() < b.to_utf8(); });
        return keys;
    };
    auto check = [&](auto& jar) {
        EXPECT_EQ(sorted_keys(jar, LocalStorage), (Vector { "a"_utf16, "c"_utf16 }));
        EXPECT_EQ(jar.get_all_items(LocalStorage, key).size(), 2u);
        EXPECT_EQ(jar.get_item(LocalStorage, key, "a"_utf16), Optional<Utf16String> { "newer"_utf16 });
        EXPECT(!jar.get_item(LocalStorage, key, "b"_utf16).has_value());
        EXPECT_EQ(jar.bottle_usage(LocalStorage, key), "anewerc3"sv.length());
        // Cleared, then written to again.
        EXPECT_EQ(sorted_keys(jar, SessionStorage), (Vector { "y"_utf16 }));
        EXPECT(!jar.get_item(SessionStorage, key, "x"_utf16).has_value());
        EXPECT_EQ(jar.bottle_usage(SessionStorage, key), 2u);
        EXPECT_EQ(sorted_keys(jar, Caches), (Vector { "kept"_utf16, "new"_utf16 }));
        EXPECT_EQ(jar.usage(key), 8u + 2u + "keptnew"sv.length() + 8u * 3 / 4);
        EXPECT_EQ(jar.usage_by_site().get("example.com"sv)->storage_areas, 3u);
    };

    {
        auto database = MUST(Database::Database::create(path, "Storage"sv));
        EXPECT_EQ(MUST(WebView::StorageJar::migrate_schema(*database, Database::MigrationMode::Apply)), Database::MigrationOutcome::Success);
        auto jar = MUST(WebView::StorageJar::create(*database));
        jar->set_item(LocalStorage, key, "a"_utf16, "old"_utf16);
        jar->set_item(LocalStorage, key, "b"_utf16, "2"_utf16);
        jar->set_item(SessionStorage, key, "x"_utf16, "1"_utf16);
        jar->set_item(Caches, key, "kept"_utf16, "1234"_utf16);
        jar->set_item(Caches, key, "gone"_utf16, "1234"_utf16);
        MUST(database->start_writing_in_background());

        // Nothing can be written while another connection does, as when the disk takes its time.
        auto other = MUST(Database::Database::create(path, "Storage"sv));
        MUST(other->execute_raw("BEGIN IMMEDIATE;"));
        jar->set_item(LocalStorage, key, "a"_utf16, "new"_utf16);
        jar->set_item(LocalStorage, key, "a"_utf16, "newer"_utf16);
        jar->remove_item(LocalStorage, key, "b"_utf16);
        jar->set_item(LocalStorage, key, "c"_utf16, "3"_utf16);
        jar->set_item(SessionStorage, key, "z"_utf16, "1"_utf16);
        jar->clear_storage_key(SessionStorage, key);
        jar->set_item(SessionStorage, key, "y"_utf16, "2"_utf16);
        jar->remove_item(Caches, key, "gone"_utf16);
        jar->set_item(Caches, key, "new"_utf16, "5678"_utf16);
        check(*jar);

        Optional<WebView::StorageReader::Values> values;
        jar->read_items(Caches, key, { "kept"_utf16, "gone"_utf16, "new"_utf16 }, [&](auto read) -> Function<void()> {
            return [&values, read = move(read)] mutable { values = move(read); };
        });
        event_loop.spin_until([&] { return values.has_value(); });
        EXPECT_EQ(*values, (WebView::StorageReader::Values { "1234"_utf16, {}, "5678"_utf16 }));

        MUST(other->execute_raw("COMMIT;"));
        database->wait_for_writes();
        check(*jar);
        event_loop.pump(Core::EventLoop::WaitMode::PollForEvents);
        check(*jar);
    }

    auto database = MUST(Database::Database::create(path, "Storage"sv));
    auto jar = MUST(WebView::StorageJar::create(*database));
    check(*jar);

    // Deleting recent data takes what was just written with it.
    MUST(database->start_writing_in_background());
    auto since = UnixDateTime::now();
    jar->set_item(IndexedDB, key, "late"_utf16, "1"_utf16);
    jar->remove_items_accessed_since(since);
    EXPECT(jar->get_all_keys(IndexedDB, key).is_empty());
    EXPECT_EQ(jar->bottle_usage(IndexedDB, key), 0u);
}

TEST_CASE(a_start_waits_until_the_browser_before_it_has_saved)
{
    Test::TemporaryDirectory directory { "TestProfileSavingLock"sv };
    auto path = directory.path().string();

    EXPECT(WebView::ProfileSavingLock::wait_until_saved(path, AK::Duration::zero()));
    auto lock = WebView::ProfileSavingLock::try_acquire(path);
    EXPECT(lock);
    EXPECT(!WebView::ProfileSavingLock::try_acquire(path));
    EXPECT(!WebView::ProfileSavingLock::wait_until_saved(path, AK::Duration::from_milliseconds(30)));
    lock = nullptr;
    EXPECT(WebView::ProfileSavingLock::wait_until_saved(path, AK::Duration::zero()));
}
