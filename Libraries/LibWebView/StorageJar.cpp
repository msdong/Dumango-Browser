/*
 * Copyright (c) 2025, Aliaksandr Kalenik <kalenik.aliaksandr@gmail.com>
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/AnyOf.h>
#include <AK/Array.h>
#include <AK/HashTable.h>
#include <AK/NonnullOwnPtr.h>
#include <AK/StdLibExtras.h>
#include <LibCore/EventLoop.h>
#include <LibDatabase/Database.h>
#include <LibFileSystem/FileSystem.h>
#include <LibThreading/ThreadPool.h>
#include <LibURL/Parser.h>
#include <LibWebCommon/StorageAPI/StorageKey.h>
#include <LibWebView/StorageAreaRegistry.h>
#include <LibWebView/StorageJar.h>

using Web::StorageAPI::quota_for;
using Web::StorageAPI::storage_quota_size;

namespace WebView {

static constexpr u32 WEB_STORAGE_SCHEMA_BASELINE_VERSION = 2u;

// NB: Cache Storage keeps whole responses. A site's renderer holds it to a gigabyte of bodies, which take up more as
//     stored text, so the browser holds each site to twice that in case a renderer does not keep to its own limit.
static constexpr u64 CACHE_STORAGE_BOTTLE_LIMIT = 2ull * 1024 * 1024 * 1024;

static Optional<u64> bottle_limit(StorageEndpointType storage_endpoint)
{
    if (auto quota = quota_for(storage_endpoint); quota.has_value())
        return quota;
    if (storage_endpoint == StorageEndpointType::Caches)
        return CACHE_STORAGE_BOTTLE_LIMIT;
    return {};
}

// NB: Caches and databases are where sites keep large values. However many sites (or subdomains of one site) write,
//     their values never take the last of the disk, nor of the memory that a private window keeps them in.
static constexpr u64 LARGE_WRITE_THRESHOLD = 64 * 1024;
static constexpr u64 MINIMUM_FREE_DISK_SPACE = 1ull * 1024 * 1024 * 1024;
static constexpr u64 MAXIMUM_FREE_DISK_SPACE_RESERVE = 8ull * 1024 * 1024 * 1024;
static constexpr u64 TRANSIENT_LARGE_VALUE_LIMIT = 2ull * 1024 * 1024 * 1024;

static bool keeps_large_values(StorageEndpointType storage_endpoint)
{
    return storage_endpoint == StorageEndpointType::Caches || storage_endpoint == StorageEndpointType::IndexedDB;
}

// NB: SQLite keeps an item's last access time behind its value, so looking at it reads the whole value from disk, for all
//     sites a gigabyte or more. An item whose bottle was opened since the time counts without a look at its own time, so
//     these ask for the bottle first, with a CASE as SQLite looks at both sides of an OR, and what is about all items
//     never asks for a time at all.
static constexpr auto ACCESSED_SINCE_CONDITION = "CASE WHEN (storage_endpoint, storage_key) IN (SELECT storage_endpoint, storage_key FROM WebStorageAccess WHERE last_access_time >= ?1) THEN 1 ELSE last_access_time >= ?1 END"sv;
static constexpr auto STORAGE_SIZE_STATEMENT = "SELECT COALESCE(SUM(COALESCE(OCTET_LENGTH(storage_key), 0) + COALESCE(OCTET_LENGTH(bottle_key), 0) + COALESCE(OCTET_LENGTH(bottle_value), 0)), 0) FROM WebStorage"sv;

static ErrorOr<Requests::CacheSizes> estimate_storage_sizes(Database::Database& database, Database::StatementID total_size, Database::StatementID size_accessed_since, UnixDateTime since)
{
    Requests::CacheSizes sizes;
    TRY(database.try_execute_statement(total_size, [&](auto statement_id) -> ErrorOr<void> {
        sizes.total = static_cast<u64>(database.result_column<i64>(statement_id, 0));
        return {};
    }));
    if (since <= UnixDateTime::earliest()) {
        sizes.since_requested_time = sizes.total;
        return sizes;
    }
    TRY(database.try_execute_statement(
        size_accessed_since,
        [&](auto statement_id) -> ErrorOr<void> {
            sizes.since_requested_time = static_cast<u64>(database.result_column<i64>(statement_id, 0));
            return {};
        },
        since));
    return sizes;
}

ErrorOr<Database::MigrationOutcome> StorageJar::migrate_schema(Database::Database& database, Database::MigrationMode mode)
{
    auto migrations = to_array<Database::Migration>({
        {
            .version = WEB_STORAGE_SCHEMA_BASELINE_VERSION,
            .sql = R"#(
                CREATE TABLE IF NOT EXISTS WebStorage (
                    storage_endpoint INTEGER,
                    storage_key TEXT,
                    bottle_key TEXT,
                    bottle_value TEXT,
                    last_access_time INTEGER,
                    PRIMARY KEY(storage_endpoint, storage_key, bottle_key)
                );
            )#"sv,
        },
    });

    return database.migrate("WebStorage"sv, migrations, mode);
}

ErrorOr<NonnullOwnPtr<StorageJar>> StorageJar::create(Database::Database& database)
{
    Statements statements {};

    // NB: Opening a bottle used to stamp the access time on each of its items. SQLite rewrites a whole item for that,
    //     so a cache of a few hundred megabytes was written out again each time a worker opened it, while the browser
    //     waited and took no input. A bottle's last access now takes one small row, and an item keeps the time it was
    //     written. The table is no schema change: an earlier version leaves it alone and stamps its items as before.
    auto create_bottle_access = TRY(database.prepare_statement(R"#(
        CREATE TABLE IF NOT EXISTS WebStorageAccess (
            storage_endpoint INTEGER,
            storage_key TEXT,
            last_access_time INTEGER,
            PRIMARY KEY(storage_endpoint, storage_key)
        ) WITHOUT ROWID;
    )#"sv));
    database.execute_statement(create_bottle_access, {});

    statements.get_item = TRY(database.prepare_statement("SELECT bottle_value FROM WebStorage WHERE storage_endpoint = ? AND storage_key = ? AND bottle_key = ?;"sv));
    statements.set_item = TRY(database.prepare_statement("INSERT OR REPLACE INTO WebStorage (storage_endpoint, storage_key, bottle_key, bottle_value, last_access_time) VALUES (?, ?, ?, ?, ?);"sv));
    statements.delete_item = TRY(database.prepare_statement("DELETE FROM WebStorage WHERE storage_endpoint = ? AND storage_key = ? AND bottle_key = ?;"sv));
    // NB: An item counts as accessed when it was written or when its bottle was last opened.
    statements.delete_items_accessed_since = TRY(database.prepare_statement(ByteString::formatted("DELETE FROM WebStorage WHERE {};", ACCESSED_SINCE_CONDITION)));
    statements.delete_bottle_accesses_since = TRY(database.prepare_statement("DELETE FROM WebStorageAccess WHERE last_access_time >= ?;"sv));
    statements.bottles_accessed_since = TRY(database.prepare_statement(ByteString::formatted("SELECT DISTINCT storage_endpoint, storage_key FROM WebStorage WHERE {};", ACCESSED_SINCE_CONDITION)));
    statements.mark_accessed = TRY(database.prepare_statement("INSERT INTO WebStorageAccess (last_access_time, storage_endpoint, storage_key) VALUES (?, ?, ?) ON CONFLICT(storage_endpoint, storage_key) DO UPDATE SET last_access_time = excluded.last_access_time;"sv));
    statements.clear = TRY(database.prepare_statement("DELETE FROM WebStorage WHERE storage_endpoint = ? AND storage_key = ?;"sv));
    statements.clear_bottle_access = TRY(database.prepare_statement("DELETE FROM WebStorageAccess WHERE storage_endpoint = ? AND storage_key = ?;"sv));
    statements.get_keys = TRY(database.prepare_statement("SELECT bottle_key FROM WebStorage WHERE storage_endpoint = ? AND storage_key = ?;"sv));
    statements.get_items = TRY(database.prepare_statement("SELECT bottle_key, bottle_value FROM WebStorage WHERE storage_endpoint = ? AND storage_key = ?;"sv));
    statements.item_size = TRY(database.prepare_statement("SELECT COALESCE(OCTET_LENGTH(bottle_value), 0) FROM WebStorage WHERE storage_endpoint = ? AND storage_key = ? AND bottle_key = ?;"sv));
    statements.calculate_bottle_size = TRY(database.prepare_statement("SELECT COALESCE(SUM(OCTET_LENGTH(bottle_key)), 0), COALESCE(SUM(OCTET_LENGTH(bottle_value)), 0) FROM WebStorage WHERE storage_endpoint = ? AND storage_key = ?;"sv));
    statements.all_bottles = TRY(database.prepare_statement("SELECT DISTINCT storage_endpoint, storage_key FROM WebStorage;"sv));
    statements.total_size = TRY(database.prepare_statement(STORAGE_SIZE_STATEMENT));
    statements.size_accessed_since = TRY(database.prepare_statement(ByteString::formatted("{} WHERE {};", STORAGE_SIZE_STATEMENT, ACCESSED_SINCE_CONDITION)));
    statements.delete_all_items = TRY(database.prepare_statement("DELETE FROM WebStorage;"sv));
    statements.delete_all_bottle_accesses = TRY(database.prepare_statement("DELETE FROM WebStorageAccess;"sv));

    return adopt_own(*new StorageJar { database, statements });
}

NonnullOwnPtr<StorageJar> StorageJar::create()
{
    return adopt_own(*new StorageJar);
}

StorageJar::StorageJar(Database::Database& database, Statements const& statements)
{
    m_persisted_storage.emplace(database, statements);
    database.on_writes_finished = [this](u64 last_finished_write) {
        m_persisted_storage->did_finish_writes(last_finished_write);
    };
}

StorageJar::~StorageJar()
{
    if (m_persisted_storage.has_value())
        m_persisted_storage->database->on_writes_finished = nullptr;
    StorageAreaRegistry::the().remove_areas_of({}, *this);
}

void StorageJar::notify(StorageChange const& change)
{
    // The registry hears of every change to every jar, by construction: nothing installed and nothing to forget.
    StorageAreaRegistry::the().did_change({}, *this, change);
    if (on_change)
        on_change(change);
}

Optional<Utf16String> StorageJar::get_item(StorageEndpointType storage_endpoint, String const& storage_key, Utf16String const& bottle_key)
{
    StorageLocation storage_location { storage_endpoint, storage_key, bottle_key };

    if (m_persisted_storage.has_value())
        return m_persisted_storage->get_item(storage_location);
    return m_transient_storage.get_item(storage_location);
}

Vector<StorageItem> StorageJar::get_all_items(StorageEndpointType storage_endpoint, String const& storage_key)
{
    if (m_persisted_storage.has_value())
        return m_persisted_storage->get_items(storage_endpoint, storage_key);
    return m_transient_storage.get_items(storage_endpoint, storage_key);
}

void StorageJar::read_items(StorageEndpointType storage_endpoint, String const& storage_key, Vector<Utf16String> keys, StorageReader::Prepare prepare)
{
    if (m_persisted_storage.has_value()) {
        if (auto const& path = m_persisted_storage->database->database_path(); path.has_value()) {
            if (!m_reader)
                m_reader = make<StorageReader>(*path);
            auto unwritten = m_persisted_storage->unwritten_items(storage_endpoint, storage_key, keys);
            m_reader->read(storage_endpoint, storage_key, move(keys), move(unwritten), move(prepare));
            return;
        }
    }

    auto finish = prepare(StorageReader::read_what_fits(keys, [&](auto const& key) {
        return get_item(storage_endpoint, storage_key, key);
    }));
    finish();
}

StorageSetResult StorageJar::set_item(StorageEndpointType storage_endpoint, String const& storage_key, Utf16String const& bottle_key, Utf16String const& bottle_value)
{
    StorageLocation storage_location { storage_endpoint, storage_key, bottle_key };

    if (keeps_large_values(storage_endpoint)) {
        auto size = storage_quota_size(bottle_key) + storage_quota_size(bottle_value);
        if (size >= LARGE_WRITE_THRESHOLD && !has_room_for_large_value(size)) {
            dbgln("StorageJar: refused to store {} bytes for a site, as the disk or memory is close to full", size);
            return StorageOperationError::QuotaExceededError;
        }
    }

    // NB: No one reads the old value of a cache entry: the mirrors of Cache Storage only take the new one, and a stored
    //     response can be tens of megabytes, which reading back would cost the browser's main thread on every write.
    auto report_old_value = storage_endpoint != StorageEndpointType::Caches;
    auto result = m_persisted_storage.has_value()
        ? m_persisted_storage->set_item(storage_location, bottle_value, report_old_value)
        : m_transient_storage.set_item(storage_location, bottle_value);

    // A refused write and a write of the value already there change nothing, so neither is reported.
    if (auto const* old_value = result.get_pointer<Optional<Utf16String>>(); old_value && *old_value != bottle_value)
        notify({ StorageChange::Type::Set, storage_endpoint, storage_key, bottle_key, *old_value, bottle_value });
    return result;
}

bool StorageJar::has_room_for_large_value(u64 size)
{
    if (!m_persisted_storage.has_value()) {
        u64 usage = 0;
        for (auto const& bottle : m_transient_storage.bottles()) {
            if (keeps_large_values(bottle.storage_endpoint))
                usage += m_transient_storage.bottle_usage(bottle.storage_endpoint, bottle.storage_key);
        }
        return usage + size <= TRANSIENT_LARGE_VALUE_LIMIT;
    }

    auto const& database_path = m_persisted_storage->database->database_path();
    if (!database_path.has_value())
        return true;
    auto disk_space = FileSystem::compute_disk_space(database_path->parent());
    if (disk_space.is_error())
        return true;
    auto reserve = clamp(disk_space.value().total_bytes / 50, MINIMUM_FREE_DISK_SPACE, MAXIMUM_FREE_DISK_SPACE_RESERVE);
    return disk_space.value().free_bytes > size + reserve;
}

void StorageJar::remove_item(StorageEndpointType storage_endpoint, String const& storage_key, Utf16String const& key)
{
    StorageLocation storage_location { storage_endpoint, storage_key, key };

    // NB: As when one is set, no one reads the old value of a cache entry, so it is not read back to be removed.
    Optional<Utf16String> old_value;
    if (storage_endpoint != StorageEndpointType::Caches) {
        old_value = get_item(storage_endpoint, storage_key, key);
        if (!old_value.has_value())
            return;
    }

    if (m_persisted_storage.has_value())
        m_persisted_storage->delete_item(storage_location);
    else
        m_transient_storage.delete_item(storage_location);
    notify({ StorageChange::Type::Removed, storage_endpoint, storage_key, key, move(old_value), {} });
}

void StorageJar::remove_items_accessed_since(UnixDateTime since)
{
    auto affected_bottles = m_persisted_storage.has_value()
        ? m_persisted_storage->delete_items_accessed_since(since)
        : m_transient_storage.delete_items_accessed_since(since);

    for (auto const& bottle : affected_bottles)
        notify({ StorageChange::Type::Reset, bottle.storage_endpoint, bottle.storage_key, {}, {}, {} });
}

static bool serialized_origin_belongs_to_site(StringView serialized_origin, StringView site)
{
    auto url = URL::Parser::basic_parse(serialized_origin);
    if (!url.has_value() || !url->host().has_value())
        return false;
    auto host = url->serialized_host();
    return host == site || (host.length() > site.length() && host.ends_with(site) && host[host.length() - site.length() - 1] == '.');
}

// A storage key is the serialization of an origin, such as https://www.example.com, and for an origin another site
// embeds also that site after a caret. Deleting a site's data deletes what other sites keep in its pages too.
bool storage_key_belongs_to_site(String const& storage_key, StringView site)
{
    auto parts = Web::StorageAPI::parts_of_storage_key_string(storage_key);
    if (serialized_origin_belongs_to_site(parts.origin, site))
        return true;
    return parts.top_level_site.has_value() && serialized_origin_belongs_to_site(*parts.top_level_site, site);
}

Optional<String> site_of_storage_key(String const& storage_key)
{
    // NB: Storage that another site keeps in a site's pages counts for the site of the pages.
    auto parts = Web::StorageAPI::parts_of_storage_key_string(storage_key);
    auto url = URL::Parser::basic_parse(parts.top_level_site.value_or(parts.origin));
    // NB: A local file or a page with an opaque origin is of no site the user could find, so what it embeds counts for its own site.
    if (parts.top_level_site.has_value() && (!url.has_value() || !url->host().has_value() || url->serialized_host().is_empty()))
        url = URL::Parser::basic_parse(parts.origin);
    if (!url.has_value() || !url->host().has_value())
        return {};

    // NB: An address, or a name with no registrable domain such as localhost, is a site of its own.
    auto site = url->host()->registrable_domain();
    if (!site.has_value())
        site = MUST(String::from_utf8(url->serialized_host()));
    return site;
}

size_t StorageJar::remove_items_for_site(StringView site)
{
    if (site.is_empty())
        return 0;

    auto bottles = m_persisted_storage.has_value() ? m_persisted_storage->bottles() : m_transient_storage.bottles();
    size_t removed = 0;
    for (auto const& bottle : bottles) {
        if (!storage_key_belongs_to_site(bottle.storage_key, site))
            continue;
        if (m_persisted_storage.has_value())
            m_persisted_storage->clear(bottle.storage_endpoint, bottle.storage_key);
        else
            m_transient_storage.clear(bottle.storage_endpoint, bottle.storage_key);
        notify({ StorageChange::Type::Cleared, bottle.storage_endpoint, bottle.storage_key, {}, {}, {} });
        ++removed;
    }
    return removed;
}

size_t StorageJar::remove_items_for_origin(StringView serialized_origin)
{
    if (serialized_origin.is_empty())
        return 0;

    auto bottles = m_persisted_storage.has_value() ? m_persisted_storage->bottles() : m_transient_storage.bottles();
    size_t removed = 0;
    for (auto const& bottle : bottles) {
        if (Web::StorageAPI::parts_of_storage_key_string(bottle.storage_key).origin != serialized_origin)
            continue;
        if (m_persisted_storage.has_value())
            m_persisted_storage->clear(bottle.storage_endpoint, bottle.storage_key);
        else
            m_transient_storage.clear(bottle.storage_endpoint, bottle.storage_key);
        notify({ StorageChange::Type::Cleared, bottle.storage_endpoint, bottle.storage_key, {}, {}, {} });
        ++removed;
    }
    return removed;
}

HashMap<String, StorageSiteUsage> StorageJar::usage_by_site()
{
    HashMap<String, StorageSiteUsage> usage;

    auto bottles = m_persisted_storage.has_value() ? m_persisted_storage->bottles() : m_transient_storage.bottles();
    for (auto const& bottle : bottles) {
        auto site = site_of_storage_key(bottle.storage_key);
        if (!site.has_value())
            continue;

        auto& site_usage = usage.ensure(site.release_value());
        ++site_usage.storage_areas;
        site_usage.size += bottle_usage(bottle.storage_endpoint, bottle.storage_key);
    }

    return usage;
}

void StorageJar::clear_storage_key(StorageEndpointType storage_endpoint, String const& storage_key)
{
    if (get_all_keys(storage_endpoint, storage_key).is_empty())
        return;

    if (m_persisted_storage.has_value())
        m_persisted_storage->clear(storage_endpoint, storage_key);
    else
        m_transient_storage.clear(storage_endpoint, storage_key);
    notify({ StorageChange::Type::Cleared, storage_endpoint, storage_key, {}, {}, {} });
}

void StorageJar::mark_accessed(StorageEndpointType storage_endpoint, String const& storage_key)
{
    if (m_persisted_storage.has_value())
        m_persisted_storage->mark_accessed(storage_endpoint, storage_key);
    else
        m_transient_storage.mark_accessed(storage_endpoint, storage_key);
}

Vector<Utf16String> StorageJar::get_all_keys(StorageEndpointType storage_endpoint, String const& storage_key)
{
    if (m_persisted_storage.has_value())
        return m_persisted_storage->get_keys(storage_endpoint, storage_key);
    return m_transient_storage.get_keys(storage_endpoint, storage_key);
}

u64 StorageJar::usage(String const& storage_key)
{
    if (m_persisted_storage.has_value())
        return m_persisted_storage->usage(storage_key);
    return m_transient_storage.usage(storage_key);
}

u64 StorageJar::bottle_usage(StorageEndpointType storage_endpoint, String const& storage_key)
{
    if (m_persisted_storage.has_value())
        return m_persisted_storage->bottle_usage(storage_endpoint, storage_key);
    return m_transient_storage.bottle_usage(storage_endpoint, storage_key);
}

Requests::CacheSizes StorageJar::estimate_storage_size_accessed_since(UnixDateTime since) const
{
    if (m_persisted_storage.has_value())
        return m_persisted_storage->estimate_storage_size_accessed_since(since);
    return m_transient_storage.estimate_storage_size_accessed_since(since);
}

void StorageJar::estimate_storage_size_accessed_since(UnixDateTime since, Function<void(Requests::CacheSizes)> on_estimated) const
{
    auto path = m_persisted_storage.has_value() ? m_persisted_storage->database->database_path() : Optional<LexicalPath> {};
    if (!path.has_value()) {
        on_estimated(estimate_storage_size_accessed_since(since));
        return;
    }

    // NB: This has a connection of its own, as the StorageReader's has pages and workers waiting.
    Threading::ThreadPool::the().submit([path = path.release_value(), since, on_estimated = move(on_estimated), event_loop = Core::EventLoop::current_weak()] mutable {
        auto estimate = [&] -> ErrorOr<Requests::CacheSizes> {
            auto database = TRY(Database::Database::create(path.dirname(), path.title()));
            TRY(database->set_busy_timeout(5000));
            auto total_size = TRY(database->prepare_statement(STORAGE_SIZE_STATEMENT));
            auto size_accessed_since = TRY(database->prepare_statement(ByteString::formatted("{} WHERE {};", STORAGE_SIZE_STATEMENT, ACCESSED_SINCE_CONDITION)));
            return estimate_storage_sizes(*database, total_size, size_accessed_since, since);
        };
        auto sizes = estimate();
        if (sizes.is_error())
            warnln("Unable to estimate the size of the web storage: {}", sizes.error());

        auto origin_event_loop = event_loop->take();
        if (!origin_event_loop.is_alive())
            return;
        origin_event_loop->deferred_invoke([on_estimated = move(on_estimated), sizes = sizes.is_error() ? Requests::CacheSizes {} : sizes.release_value()] {
            on_estimated(sizes);
        });
    });
}

void StorageJar::clone_from(StorageJar const& other)
{
    VERIFY(!m_persisted_storage.has_value());
    VERIFY(!other.m_persisted_storage.has_value());
    m_transient_storage = other.m_transient_storage;
}

Optional<Utf16String> StorageJar::TransientStorage::get_item(StorageLocation const& key)
{
    auto bottle = m_bottles.get({ key.storage_endpoint, key.storage_key });
    if (!bottle.has_value())
        return {};

    if (auto entry = bottle->items.get(key.bottle_key); entry.has_value())
        return entry->value;

    return {};
}

Vector<StorageItem> StorageJar::TransientStorage::get_items(StorageEndpointType storage_endpoint, String const& storage_key)
{
    Vector<StorageItem> items;
    auto bottle = m_bottles.get({ storage_endpoint, storage_key });
    if (!bottle.has_value())
        return items;

    items.ensure_capacity(bottle->items.size());
    for (auto const& [bottle_key, entry] : bottle->items)
        items.unchecked_append({ bottle_key, entry.value });
    return items;
}

StorageSetResult StorageJar::TransientStorage::set_item(StorageLocation const& key, Utf16String const& value)
{
    auto& bottle = m_bottles.ensure({ key.storage_endpoint, key.storage_key });

    Optional<Utf16String> old_value;
    auto current_size = bottle.usage;

    if (auto entry = bottle.items.get(key.bottle_key); entry.has_value()) {
        old_value = entry->value;
        current_size -= entry->quota_size;
    }

    auto new_size = storage_quota_size(key.bottle_key) + storage_quota_size(value);
    if (auto quota = bottle_limit(key.storage_endpoint); quota.has_value() && current_size + new_size > *quota)
        return StorageOperationError::QuotaExceededError;

    bottle.items.set(key.bottle_key, { value, UnixDateTime::now(), new_size });
    bottle.usage = current_size + new_size;
    return old_value;
}

void StorageJar::TransientStorage::delete_item(StorageLocation const& key)
{
    auto bottle = m_bottles.get({ key.storage_endpoint, key.storage_key });
    if (!bottle.has_value())
        return;

    if (auto entry = bottle->items.take(key.bottle_key); entry.has_value())
        bottle->usage -= entry->quota_size;
}

Vector<StorageBottleLocation> StorageJar::TransientStorage::delete_items_accessed_since(UnixDateTime since)
{
    Vector<StorageBottleLocation> affected_bottles;
    for (auto& [location, bottle] : m_bottles) {
        auto removed = bottle.items.remove_all_matching([&](auto const&, auto const& entry) {
            if (entry.last_access_time < since)
                return false;
            bottle.usage -= entry.quota_size;
            return true;
        });
        if (removed)
            affected_bottles.append(location);
    }
    return affected_bottles;
}

void StorageJar::TransientStorage::mark_accessed(StorageEndpointType storage_endpoint, String const& storage_key)
{
    auto bottle = m_bottles.get({ storage_endpoint, storage_key });
    if (!bottle.has_value())
        return;

    auto now = UnixDateTime::now();
    for (auto& entry : bottle->items)
        entry.value.last_access_time = now;
}

u64 StorageJar::TransientStorage::bottle_usage(StorageEndpointType storage_endpoint, String const& storage_key)
{
    auto bottle = m_bottles.get({ storage_endpoint, storage_key });
    return bottle.has_value() ? bottle->usage : 0;
}

Vector<StorageBottleLocation> StorageJar::TransientStorage::bottles() const
{
    Vector<StorageBottleLocation> locations;
    locations.ensure_capacity(m_bottles.size());
    for (auto const& [location, bottle] : m_bottles) {
        if (!bottle.items.is_empty())
            locations.unchecked_append(location);
    }
    return locations;
}

void StorageJar::TransientStorage::clear(StorageEndpointType storage_endpoint, String const& storage_key)
{
    m_bottles.remove({ storage_endpoint, storage_key });
}

Vector<Utf16String> StorageJar::TransientStorage::get_keys(StorageEndpointType storage_endpoint, String const& storage_key)
{
    auto bottle = m_bottles.get({ storage_endpoint, storage_key });
    if (!bottle.has_value())
        return {};
    return bottle->items.keys();
}

Requests::CacheSizes StorageJar::TransientStorage::estimate_storage_size_accessed_since(UnixDateTime since) const
{
    Requests::CacheSizes sizes;

    for (auto const& [location, bottle] : m_bottles) {
        for (auto const& [bottle_key, entry] : bottle.items) {
            auto size = location.storage_key.byte_count() + entry.quota_size;
            sizes.total += size;

            if (entry.last_access_time >= since)
                sizes.since_requested_time += size;
        }
    }

    return sizes;
}

StorageJar::PersistedStorage::PersistedStorage(Database::Database& database, Statements const& statements)
    : database(database)
    , statements(statements)
{
}

StorageJar::PersistedStorage::~PersistedStorage() = default;

void StorageJar::PersistedStorage::did_ask_to_write(u64 write, StorageBottleLocation location, Optional<Utf16String> key, Optional<Utf16String> value)
{
    // NB: Without a thread to write on, it is written already.
    if (write == 0)
        return;
    auto& bottle = m_unwritten.ensure(location);
    if (key.has_value()) {
        bottle.items.set(*key, { move(value), write });
    } else {
        bottle.items.clear();
        bottle.clearing_write = write;
    }
    m_unwritten_changes.enqueue({ write, move(location), move(key) });
}

void StorageJar::PersistedStorage::did_finish_writes(u64 last_finished_write)
{
    while (!m_unwritten_changes.is_empty() && m_unwritten_changes.head().write <= last_finished_write) {
        auto change = m_unwritten_changes.dequeue();
        auto bottle = m_unwritten.find(change.bottle);
        if (bottle == m_unwritten.end())
            continue;
        // NB: Only the last write to an item brings the database to what is kept here.
        if (!change.key.has_value()) {
            if (bottle->value.clearing_write == change.write)
                bottle->value.clearing_write.clear();
        } else if (auto item = bottle->value.items.find(*change.key); item != bottle->value.items.end() && item->value.write == change.write) {
            bottle->value.items.remove(item);
        }
        if (bottle->value.items.is_empty() && !bottle->value.clearing_write.has_value())
            m_unwritten.remove(bottle);
    }
}

StorageReader::Unwritten StorageJar::PersistedStorage::unwritten_items(StorageEndpointType storage_endpoint, String const& storage_key, ReadonlySpan<Utf16String> keys) const
{
    StorageReader::Unwritten unwritten;
    auto bottle = m_unwritten.find({ storage_endpoint, storage_key });
    if (bottle == m_unwritten.end())
        return unwritten;
    for (auto const& key : keys) {
        if (auto item = bottle->value.items.find(key); item != bottle->value.items.end())
            unwritten.set(key, item->value.value);
        else if (bottle->value.clearing_write.has_value())
            unwritten.set(key, {});
    }
    return unwritten;
}

StorageJar::PersistedStorage::BottleSize& StorageJar::PersistedStorage::bottle_size(StorageBottleLocation const& location)
{
    return m_bottle_sizes.ensure(location, [&] {
        BottleSize size;
        database->execute_statement(
            statements.calculate_bottle_size,
            [&](auto statement_id) -> ErrorOr<void> {
                size.keys = static_cast<u64>(database->result_column<i64>(statement_id, 0));
                size.values = static_cast<u64>(database->result_column<i64>(statement_id, 1));
                return {};
            },
            to_underlying(location.storage_endpoint),
            location.storage_key);
        return size;
    });
}

Optional<u64> StorageJar::PersistedStorage::size_of_value(StorageLocation const& key)
{
    if (auto bottle = m_unwritten.find({ key.storage_endpoint, key.storage_key }); bottle != m_unwritten.end()) {
        if (auto item = bottle->value.items.find(key.bottle_key); item != bottle->value.items.end())
            return item->value.value.map([](auto const& value) { return storage_quota_size(value); });
        if (bottle->value.clearing_write.has_value())
            return {};
    }

    Optional<u64> size;
    database->execute_statement(
        statements.item_size,
        [&](auto statement_id) -> ErrorOr<void> {
            size = static_cast<u64>(database->result_column<i64>(statement_id, 0));
            return {};
        },
        to_underlying(key.storage_endpoint),
        key.storage_key,
        key.bottle_key);
    return size;
}

Optional<Utf16String> StorageJar::PersistedStorage::get_item(StorageLocation const& key)
{
    if (auto bottle = m_unwritten.find({ key.storage_endpoint, key.storage_key }); bottle != m_unwritten.end()) {
        if (auto item = bottle->value.items.find(key.bottle_key); item != bottle->value.items.end())
            return item->value.value;
        if (bottle->value.clearing_write.has_value())
            return {};
    }

    Optional<Utf16String> result;

    database->execute_statement(
        statements.get_item,
        [&](auto statement_id) -> ErrorOr<void> {
            result = database->result_column<Utf16String>(statement_id, 0);
            return {};
        },
        to_underlying(key.storage_endpoint),
        key.storage_key,
        key.bottle_key);

    return result;
}

Vector<StorageItem> StorageJar::PersistedStorage::get_items(StorageEndpointType storage_endpoint, String const& storage_key)
{
    Vector<StorageItem> items;
    auto bottle = m_unwritten.find({ storage_endpoint, storage_key });
    auto has_unwritten = bottle != m_unwritten.end();

    if (!has_unwritten || !bottle->value.clearing_write.has_value()) {
        database->execute_statement(
            statements.get_items,
            [&](auto statement_id) -> ErrorOr<void> {
                auto key = database->result_column<Utf16String>(statement_id, 0);
                if (!has_unwritten || !bottle->value.items.contains(key))
                    items.append({ move(key), database->result_column<Utf16String>(statement_id, 1) });
                return {};
            },
            to_underlying(storage_endpoint),
            storage_key);
    }
    if (has_unwritten) {
        for (auto const& [key, item] : bottle->value.items) {
            if (item.value.has_value())
                items.append({ key, *item.value });
        }
    }

    return items;
}

StorageSetResult StorageJar::PersistedStorage::set_item(StorageLocation const& key, Utf16String const& value, bool report_old_value)
{
    StorageBottleLocation location { key.storage_endpoint, key.storage_key };
    auto& bottle = bottle_size(location);

    Optional<Utf16String> old_value;
    Optional<u64> old_value_size;
    if (report_old_value) {
        old_value = get_item(key);
        old_value_size = old_value.map([](auto const& old) { return storage_quota_size(old); });
    } else {
        old_value_size = size_of_value(key);
    }

    auto key_size = storage_quota_size(key.bottle_key);
    auto keys = bottle.keys + (old_value_size.has_value() ? 0 : key_size);
    auto values = bottle.values - min(bottle.values, old_value_size.value_or(0)) + storage_quota_size(value);
    if (auto quota = bottle_limit(key.storage_endpoint); quota.has_value() && keys + values > *quota)
        return StorageOperationError::QuotaExceededError;

    bottle = { keys, values };
    auto write = database->execute_write(
        statements.set_item,
        to_underlying(key.storage_endpoint),
        key.storage_key,
        key.bottle_key,
        value,
        UnixDateTime::now());
    did_ask_to_write(write, move(location), key.bottle_key, value);

    return old_value;
}

void StorageJar::PersistedStorage::delete_item(StorageLocation const& key)
{
    StorageBottleLocation location { key.storage_endpoint, key.storage_key };
    auto& bottle = bottle_size(location);
    if (auto value_size = size_of_value(key); value_size.has_value()) {
        bottle.keys -= min(bottle.keys, storage_quota_size(key.bottle_key));
        bottle.values -= min(bottle.values, *value_size);
    }

    auto write = database->execute_write(
        statements.delete_item,
        to_underlying(key.storage_endpoint),
        key.storage_key,
        key.bottle_key);
    did_ask_to_write(write, move(location), key.bottle_key, {});
}

Vector<StorageBottleLocation> StorageJar::PersistedStorage::delete_items_accessed_since(UnixDateTime since)
{
    // NB: The user asked for this, and what goes depends on the times in the database, so it waits for the disk.
    auto forget_unwritten = [&] {
        database->wait_for_writes();
        m_unwritten.clear();
        m_unwritten_changes.clear();
        m_bottle_sizes.clear();
    };
    forget_unwritten();

    if (since <= UnixDateTime::earliest()) {
        auto all_bottles = bottles();
        database->execute_write(statements.delete_all_items);
        database->execute_write(statements.delete_all_bottle_accesses);
        forget_unwritten();
        return all_bottles;
    }

    Vector<StorageBottleLocation> affected_bottles;

    database->execute_statement(
        statements.bottles_accessed_since,
        [&](auto statement_id) -> ErrorOr<void> {
            affected_bottles.append({ static_cast<StorageEndpointType>(database->result_column<i64>(statement_id, 0)), database->result_column<String>(statement_id, 1) });
            return {};
        },
        since);

    database->execute_write(statements.delete_items_accessed_since, since);
    database->execute_write(statements.delete_bottle_accesses_since, since);
    forget_unwritten();
    return affected_bottles;
}

void StorageJar::PersistedStorage::mark_accessed(StorageEndpointType storage_endpoint, String const& storage_key)
{
    database->execute_write(
        statements.mark_accessed,
        UnixDateTime::now(),
        to_underlying(storage_endpoint),
        storage_key);
}

u64 StorageJar::PersistedStorage::bottle_usage(StorageEndpointType storage_endpoint, String const& storage_key)
{
    auto const& size = bottle_size({ storage_endpoint, storage_key });
    return size.keys + size.values;
}

Vector<StorageBottleLocation> StorageJar::PersistedStorage::bottles() const
{
    HashTable<StorageBottleLocation> locations;
    database->execute_statement(
        statements.all_bottles,
        [&](auto statement_id) -> ErrorOr<void> {
            locations.set({ static_cast<StorageEndpointType>(database->result_column<i64>(statement_id, 0)), database->result_column<String>(statement_id, 1) });
            return {};
        });
    for (auto const& [location, bottle] : m_unwritten) {
        auto has_items = any_of(bottle.items, [](auto const& item) { return item.value.value.has_value(); });
        if (has_items)
            locations.set(location);
        else if (bottle.clearing_write.has_value())
            locations.remove(location);
    }

    Vector<StorageBottleLocation> result;
    result.ensure_capacity(locations.size());
    for (auto const& location : locations)
        result.unchecked_append(location);
    return result;
}

void StorageJar::PersistedStorage::clear(StorageEndpointType storage_endpoint, String const& storage_key)
{
    auto write = database->execute_write(
        statements.clear,
        to_underlying(storage_endpoint),
        storage_key);
    database->execute_write(
        statements.clear_bottle_access,
        to_underlying(storage_endpoint),
        storage_key);
    m_bottle_sizes.set({ storage_endpoint, storage_key }, {});
    did_ask_to_write(write, { storage_endpoint, storage_key }, {}, {});
}

Vector<Utf16String> StorageJar::PersistedStorage::get_keys(StorageEndpointType storage_endpoint, String const& storage_key)
{
    Vector<Utf16String> keys;
    auto bottle = m_unwritten.find({ storage_endpoint, storage_key });
    auto has_unwritten = bottle != m_unwritten.end();

    if (!has_unwritten || !bottle->value.clearing_write.has_value()) {
        database->execute_statement(
            statements.get_keys,
            [&](auto statement_id) -> ErrorOr<void> {
                auto key = database->result_column<Utf16String>(statement_id, 0);
                if (!has_unwritten || !bottle->value.items.contains(key))
                    keys.append(move(key));
                return {};
            },
            to_underlying(storage_endpoint),
            storage_key);
    }
    if (has_unwritten) {
        for (auto const& [key, item] : bottle->value.items) {
            if (item.value.has_value())
                keys.append(key);
        }
    }

    return keys;
}

u64 StorageJar::PersistedStorage::usage(String const& storage_key)
{
    // NB: Cache Storage keeps its entries as Base64, which takes up a third more than the bytes the site stored.
    static_assert(to_underlying(StorageEndpointType::Count) == 5);
    u64 usage = 0;
    for (u8 endpoint = 0; endpoint < to_underlying(StorageEndpointType::Count); ++endpoint) {
        auto storage_endpoint = static_cast<StorageEndpointType>(endpoint);
        auto const& size = bottle_size({ storage_endpoint, storage_key });
        usage += size.keys + (storage_endpoint == StorageEndpointType::Caches ? size.values * 3 / 4 : size.values);
    }
    return usage;
}

Requests::CacheSizes StorageJar::PersistedStorage::estimate_storage_size_accessed_since(UnixDateTime since) const
{
    auto sizes = estimate_storage_sizes(*database, statements.total_size, statements.size_accessed_since, since);
    if (sizes.is_error()) {
        warnln("Unable to estimate the size of the web storage: {}", sizes.error());
        return {};
    }
    return sizes.release_value();
}

u64 StorageJar::TransientStorage::usage(String const& storage_key)
{
    u64 current_size_in_bytes = 0;
    for (auto const& [location, bottle] : m_bottles) {
        if (location.storage_key == storage_key)
            current_size_in_bytes += bottle.usage;
    }
    return current_size_in_bytes;
}

}
