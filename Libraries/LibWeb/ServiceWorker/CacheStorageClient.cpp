/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/HashMap.h>
#include <LibGC/RootVector.h>
#include <LibWeb/ServiceWorker/CacheStorage.h>
#include <LibWeb/ServiceWorker/CacheStorageClient.h>

namespace Web::ServiceWorker {

static thread_local CacheStorageClient* s_cache_storage_client = nullptr;

void set_cache_storage_client_for_this_thread(CacheStorageClient* client)
{
    s_cache_storage_client = client;
}

CacheStorageClient* cache_storage_client_for_this_thread()
{
    return s_cache_storage_client;
}

static thread_local HashMap<u64, Vector<CacheStorage*>>* s_cache_storages_by_area = nullptr;

void register_cache_storage(StorageAPI::StorageAreaId area_id, CacheStorage& storage)
{
    if (!s_cache_storages_by_area)
        s_cache_storages_by_area = new HashMap<u64, Vector<CacheStorage*>>;
    s_cache_storages_by_area->ensure(area_id.value()).append(&storage);
}

void unregister_cache_storage(StorageAPI::StorageAreaId area_id, CacheStorage& storage)
{
    if (!s_cache_storages_by_area)
        return;
    auto storages = s_cache_storages_by_area->find(area_id.value());
    if (storages == s_cache_storages_by_area->end())
        return;
    storages->value.remove_all_matching([&](auto* candidate) { return candidate == &storage; });
    if (storages->value.is_empty())
        s_cache_storages_by_area->remove(storages);
}

// NB: Reading or writing caches allocates, which may collect another CacheStorage of the list, whose finalizer takes it
//     out of the list. So nothing goes through the list itself while it calls into its entries.
static GC::RootVector<GC::Ref<CacheStorage>> cache_storages_of_area(StorageAPI::StorageAreaId area_id)
{
    GC::RootVector<GC::Ref<CacheStorage>> result;
    if (!s_cache_storages_by_area)
        return result;
    if (auto storages = s_cache_storages_by_area->find(area_id.value()); storages != s_cache_storages_by_area->end()) {
        for (auto* storage : storages->value)
            result.append(*storage);
    }
    return result;
}

void store_changed_caches_of_this_thread()
{
    if (!s_cache_storages_by_area)
        return;
    GC::RootVector<GC::Ref<CacheStorage>> all_storages;
    for (auto& [area, storages] : *s_cache_storages_by_area) {
        for (auto* storage : storages)
            all_storages.append(*storage);
    }
    for (auto& storage : all_storages)
        storage->store_changed_caches();
}

void cache_storage_area_did_change(StorageAPI::StorageAreaId area_id, Optional<Utf16String> const& name, Optional<Utf16String> const& value)
{
    for (auto& storage : cache_storages_of_area(area_id))
        storage->apply_stored_change(name, value);
}

void cache_storage_area_did_reset(StorageAPI::StorageAreaId area_id, Vector<Utf16String> const& names, Vector<Utf16String> const& values)
{
    for (auto& storage : cache_storages_of_area(area_id))
        storage->apply_stored_reset(names, values);
}

}
