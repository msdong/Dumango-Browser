/*
 * Copyright (c) 2025, Aliaksandr Kalenik <kalenik.aliaksandr@gmail.com>
 * Copyright (c) 2026, Tim Flynn <trflynn89@ladybird.org>
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <LibWeb/Bindings/Wrappable.h>
#include <LibWeb/Export.h>
#include <LibWeb/ServiceWorker/Cache.h>
#include <LibWeb/ServiceWorker/NameToCacheMap.h>
#include <LibWeb/WebIDL/Promise.h>
#include <LibWebCommon/StorageAPI/StorageAreaId.h>

namespace Web::ServiceWorker {

// https://w3c.github.io/ServiceWorker/#cachestorage-interface
class CacheStorage : public Bindings::GCAllocatedWrappable {
    WEB_WRAPPABLE(CacheStorage, Bindings::GCAllocatedWrappable);
    GC_DECLARE_ALLOCATOR(CacheStorage);

public:
    void match(JS::Realm&, Fetch::RequestInfo, MultiCacheQueryOptions, GC::Ref<WebIDL::Promise>);
    void has(JS::Realm&, Utf16String const& cache_name, GC::Ref<WebIDL::Promise>);
    void open(JS::Realm&, Utf16String const& cache_name, GC::Ref<WebIDL::Promise>);
    void delete_(JS::Realm&, Utf16String const& cache_name, GC::Ref<WebIDL::Promise>);
    void keys(JS::Realm&, GC::Ref<WebIDL::Promise>);
    bool contains_cache(Utf16String const& cache_name);

    // The bytes the responses of all caches of the storage key take up, which a quota limits.
    u64 usage_in_bytes() const;
    static constexpr u64 quota_in_bytes = 1024ull * 1024 * 1024;
    bool delete_cache(Utf16String const& cache_name);
    // Deletes every cache, as when the user deletes the data of the site. Returns how many there were.
    WEB_API size_t delete_all_caches();
    Vector<Utf16String> cache_keys();
    GC::Ref<RequestResponseList> get_or_create_cache(Utf16String const& cache_name);

    // A cache changed: the profile keeps it, once the bodies of all its responses are read.
    void cache_did_change(JS::Realm&, GC::Ref<RequestResponseList>);
    // Another process changed a cache in the profile: a name with no value removes it, no name clears them all.
    void apply_stored_change(Optional<Utf16String> const& name, Optional<Utf16String> const& value);
    // Writes the caches that changed since they were last written, without waiting for the moment to gather changes.
    void store_changed_caches();
    void set_cache_list(Utf16String const& cache_name, GC::Ref<RequestResponseList>);
    // Another process replaced all the caches in the profile with these.
    void apply_stored_reset(Vector<Utf16String> const& names, Vector<Utf16String> const& values);

private:
    explicit CacheStorage(GC::Ptr<HTML::EnvironmentSettingsObject>);

    bool reject_without_storage_key(JS::Realm&, GC::Ref<WebIDL::Promise>) const;
    void ensure_loaded();
    void load_stored(Vector<Utf16String> const& names, Vector<Utf16String> const& values);
    // Reads what the names hold from the profile and takes it in. Returns whether all of it could be read.
    bool read_stored(Vector<Utf16String> const& names);
    void take_in_stored(Utf16String const& name, Utf16String const& value);
    void remove_unlisted_entries(Vector<Utf16String> const& names);
    void build_cache_from_manifest(Utf16String const& cache_name, Vector<u64> entry_ids);
    void remove_stored_cache(Utf16String const& cache_name);
    void store(Utf16String const& cache_name, RequestResponseList const&);

    virtual void visit_edges(GC::Cell::Visitor&) override;
    virtual void finalize() override;

    NameToCacheMap& relevant_name_to_cache_map();

    NameToCacheMap m_relevant_name_to_cache_map;

    // The environment whose storage key the caches belong to, and where the browser process keeps them.
    GC::Ptr<HTML::EnvironmentSettingsObject> m_settings;
    bool m_loaded { false };
    Optional<StorageAPI::StorageAreaId> m_area_id;

    // NB: A site fills its caches one response at a time, so the changed caches are written together a moment later
    //     instead of once for every response.
    //     A cache stored for the first time is written at once, so the other pages and workers of the site see it.
    HashTable<Utf16String> m_changed_caches;
    HashTable<Utf16String> m_stored_caches;

    // NB: Each request and response is an entry of its own in the profile, written once, and each cache an entry that
    //     lists them. A cache an earlier version kept whole stays that way until it changes.
    HashMap<u64, GC::Ref<RequestResponse>> m_stored_entries;
    HashMap<Utf16String, Vector<u64>> m_stored_manifests;
    HashTable<Utf16String> m_whole_stored_caches;
    GC::Ptr<Platform::Timer> m_store_timer;
};

}
