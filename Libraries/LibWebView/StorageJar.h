/*
 * Copyright (c) 2025, Aliaksandr Kalenik <kalenik.aliaksandr@gmail.com>
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/Function.h>
#include <AK/HashMap.h>
#include <AK/Queue.h>
#include <AK/String.h>
#include <AK/Time.h>
#include <AK/Traits.h>
#include <AK/Utf16String.h>
#include <LibDatabase/Forward.h>
#include <LibRequests/CacheSizes.h>
#include <LibWebCommon/StorageAPI/StorageEndpoint.h>
#include <LibWebCommon/WebView/StorageSetResult.h>
#include <LibWebView/Forward.h>
#include <LibWebView/StorageReader.h>

namespace WebView {

using StorageEndpointType = Web::StorageAPI::StorageEndpointType;

struct StorageLocation {
    bool operator==(StorageLocation const&) const = default;

    StorageEndpointType storage_endpoint;
    String storage_key;
    Utf16String bottle_key;
};

struct StorageBottleLocation {
    bool operator==(StorageBottleLocation const&) const = default;

    StorageEndpointType storage_endpoint;
    String storage_key;
};

}

template<>
struct AK::Traits<WebView::StorageBottleLocation> : public AK::DefaultTraits<WebView::StorageBottleLocation> {
    static unsigned hash(WebView::StorageBottleLocation const& key)
    {
        return pair_int_hash(to_underlying(key.storage_endpoint), key.storage_key.hash());
    }
};

namespace WebView {

// One change the jar applied, reported to whoever mirrors the bottle it happened in. Set and Removed name the key and
// carry the value it had before (and, for Set, after). Cleared names only the bottle. Reset says the bottle's content
// changed in a way too costly to enumerate key by key, so a mirror has to reload it.
struct StorageChange {
    enum class Type : u8 {
        Set,
        Removed,
        Cleared,
        Reset,
    };

    Type type;
    StorageEndpointType storage_endpoint;
    String storage_key;
    Optional<Utf16String> key;
    Optional<Utf16String> old_value;
    Optional<Utf16String> new_value;
};

// What the origins of one site stored, the site being a registrable domain or a host of its own.
struct StorageSiteUsage {
    size_t storage_areas { 0 };
    u64 size { 0 };
};

struct StorageItem {
    Utf16String key;
    Utf16String value;
};

// Whether the storage key is one of the site's, as an origin of the site or one that another site embeds in its pages.
WEBVIEW_API bool storage_key_belongs_to_site(String const& storage_key, StringView site);
// The site that the storage of the key counts for: the site of the pages it is kept in.
WEBVIEW_API Optional<String> site_of_storage_key(String const& storage_key);

class WEBVIEW_API StorageJar {
    AK_MAKE_NONCOPYABLE(StorageJar);
    AK_MAKE_NONMOVABLE(StorageJar);

public:
    AK_ALLOC_WITH_KMALLOC;

    static ErrorOr<Database::MigrationOutcome> migrate_schema(Database::Database&, Database::MigrationMode = Database::MigrationMode::Apply);

    static ErrorOr<NonnullOwnPtr<StorageJar>> create(Database::Database&);
    static NonnullOwnPtr<StorageJar> create();

    ~StorageJar();

    // Called after every change this jar applies, whoever asked for it, after the StorageAreaRegistry has heard of
    // it. The registry is told directly, so nothing here can be unhooked by mistake.
    Function<void(StorageChange const&)> on_change;

    Optional<Utf16String> get_item(StorageEndpointType storage_endpoint, String const& storage_key, Utf16String const& bottle_key);
    Vector<StorageItem> get_all_items(StorageEndpointType storage_endpoint, String const& storage_key);
    StorageSetResult set_item(StorageEndpointType storage_endpoint, String const& storage_key, Utf16String const& bottle_key, Utf16String const& bottle_value);
    // Reads the values off this thread, as StorageReader::read_what_fits() does. The storage of a private window is in
    // memory, so its values are ready at once, before this returns.
    void read_items(StorageEndpointType storage_endpoint, String const& storage_key, Vector<Utf16String> keys, StorageReader::Prepare);
    void remove_item(StorageEndpointType storage_endpoint, String const& storage_key, Utf16String const& key);
    void remove_items_accessed_since(UnixDateTime);
    // Clears what every origin of the site stored, the site being a registrable domain or a host of its own. Returns how
    // many storage areas lost their data.
    size_t remove_items_for_site(StringView site);
    // The storage of the origin, in every partition it is kept in.
    size_t remove_items_for_origin(StringView serialized_origin);
    HashMap<String, StorageSiteUsage> usage_by_site();
    void clear_storage_key(StorageEndpointType storage_endpoint, String const& storage_key);
    Vector<Utf16String> get_all_keys(StorageEndpointType storage_endpoint, String const& storage_key);
    // Reads don't reach the jar once a process mirrors a bottle, so a mirror marks the bottle accessed when it loads it.
    void mark_accessed(StorageEndpointType storage_endpoint, String const& storage_key);
    u64 usage(String const& storage_key);
    u64 bottle_usage(StorageEndpointType storage_endpoint, String const& storage_key);
    Requests::CacheSizes estimate_storage_size_accessed_since(UnixDateTime since) const;
    // The same off this thread, as with large caches it can take the disk seconds.
    void estimate_storage_size_accessed_since(UnixDateTime since, Function<void(Requests::CacheSizes)> on_estimated) const;

    void clone_from(StorageJar const&);

private:
    bool has_room_for_large_value(u64 size);

    struct Statements {
        Database::StatementID get_item { 0 };
        Database::StatementID set_item { 0 };
        Database::StatementID delete_item { 0 };
        Database::StatementID delete_items_accessed_since { 0 };
        Database::StatementID delete_bottle_accesses_since { 0 };
        Database::StatementID bottles_accessed_since { 0 };
        Database::StatementID mark_accessed { 0 };
        Database::StatementID clear { 0 };
        Database::StatementID clear_bottle_access { 0 };
        Database::StatementID get_keys { 0 };
        Database::StatementID get_items { 0 };
        Database::StatementID item_size { 0 };
        Database::StatementID calculate_bottle_size { 0 };
        Database::StatementID total_size { 0 };
        Database::StatementID size_accessed_since { 0 };
        Database::StatementID delete_all_items { 0 };
        Database::StatementID delete_all_bottle_accesses { 0 };
        Database::StatementID all_bottles { 0 };
    };

    class TransientStorage {
    public:
        Optional<Utf16String> get_item(StorageLocation const& key);
        Vector<StorageItem> get_items(StorageEndpointType storage_endpoint, String const& storage_key);
        StorageSetResult set_item(StorageLocation const& key, Utf16String const& value);
        void delete_item(StorageLocation const& key);
        // Returns the bottles that lost at least one item.
        Vector<StorageBottleLocation> delete_items_accessed_since(UnixDateTime);
        Vector<StorageBottleLocation> bottles() const;
        void clear(StorageEndpointType storage_endpoint, String const& storage_key);
        Vector<Utf16String> get_keys(StorageEndpointType storage_endpoint, String const& storage_key);
        void mark_accessed(StorageEndpointType storage_endpoint, String const& storage_key);
        u64 usage(String const& storage_key);
        u64 bottle_usage(StorageEndpointType storage_endpoint, String const& storage_key);
        Requests::CacheSizes estimate_storage_size_accessed_since(UnixDateTime since) const;

    private:
        struct Entry {
            Utf16String value;
            UnixDateTime last_access_time;
            // Bytes this entry contributes toward its storage key's quota: Its bottle key plus its value.
            u64 quota_size { 0 };
        };

        struct Bottle {
            HashMap<Utf16String, Entry> items;
            // The sum of the quota sizes of the items, so a set need not add them up again.
            u64 usage { 0 };
        };

        HashMap<StorageBottleLocation, Bottle> m_bottles;
    };

    // NB: The database writes on a thread of its own, so what is not written yet is kept here, and laid over what is read.
    struct PersistedStorage {
        struct UnwrittenItem {
            // Nothing for an item that was removed.
            Optional<Utf16String> value;
            u64 write { 0 };
        };
        struct UnwrittenBottle {
            HashMap<Utf16String, UnwrittenItem> items;
            // While this write waits, no item in the database counts.
            Optional<u64> clearing_write;
        };
        struct UnwrittenChange {
            u64 write { 0 };
            StorageBottleLocation bottle;
            // Nothing if the whole bottle was cleared.
            Optional<Utf16String> key;
        };
        struct BottleSize {
            u64 keys { 0 };
            u64 values { 0 };
        };

        PersistedStorage(Database::Database&, Statements const&);
        ~PersistedStorage();

        Optional<Utf16String> get_item(StorageLocation const& key);
        Vector<StorageItem> get_items(StorageEndpointType storage_endpoint, String const& storage_key);
        StorageSetResult set_item(StorageLocation const& key, Utf16String const& value, bool report_old_value = true);
        void delete_item(StorageLocation const& key);
        // Returns the bottles that lost at least one item.
        Vector<StorageBottleLocation> delete_items_accessed_since(UnixDateTime);
        Vector<StorageBottleLocation> bottles() const;
        void clear(StorageEndpointType storage_endpoint, String const& storage_key);
        Vector<Utf16String> get_keys(StorageEndpointType storage_endpoint, String const& storage_key);
        void mark_accessed(StorageEndpointType storage_endpoint, String const& storage_key);
        u64 usage(String const& storage_key);
        u64 bottle_usage(StorageEndpointType storage_endpoint, String const& storage_key);
        Requests::CacheSizes estimate_storage_size_accessed_since(UnixDateTime since) const;

        // What of the keys the database does not have as it should yet.
        StorageReader::Unwritten unwritten_items(StorageEndpointType, String const& storage_key, ReadonlySpan<Utf16String> keys) const;
        void did_finish_writes(u64 last_finished_write);

        NonnullRefPtr<Database::Database> database;
        Statements statements;

    private:
        void did_ask_to_write(u64 write, StorageBottleLocation, Optional<Utf16String> key, Optional<Utf16String> value);
        BottleSize& bottle_size(StorageBottleLocation const&);
        Optional<u64> size_of_value(StorageLocation const&);

        HashMap<StorageBottleLocation, UnwrittenBottle> m_unwritten;
        Queue<UnwrittenChange> m_unwritten_changes;
        // NB: Adding up a bottle reads through all of it, so that is done once. A bottle with unwritten items is in here.
        HashMap<StorageBottleLocation, BottleSize> m_bottle_sizes;
    };

    StorageJar() = default;
    StorageJar(Database::Database&, Statements const&);

    void notify(StorageChange const&);

    Optional<PersistedStorage> m_persisted_storage;
    TransientStorage m_transient_storage;
    OwnPtr<StorageReader> m_reader;
};

}
