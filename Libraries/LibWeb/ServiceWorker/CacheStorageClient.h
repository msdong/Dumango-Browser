/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/ByteBuffer.h>
#include <AK/Optional.h>
#include <AK/Utf16String.h>
#include <AK/Vector.h>
#include <LibWeb/Export.h>
#include <LibWeb/Forward.h>
#include <LibWebCommon/StorageAPI/StorageAreaId.h>

namespace Web::ServiceWorker {

// The caches of a storage key as the browser process keeps them in the profile: one entry per cache, named as the cache
// and holding its requests and responses.
struct StoredCaches {
    StorageAPI::StorageAreaId area_id;
    Vector<Utf16String> names;
    Vector<Utf16String> values;
};

// What a thread that runs script uses to keep its caches: the window's process talks to the browser process over its
// own connection, and each worker thread over its own. A thread without one keeps its caches in memory only.
class WEB_API CacheStorageClient {
public:
    virtual ~CacheStorageClient() = default;

    // The names alone; what they hold is read with read_caches(), as it may be hundreds of megabytes.
    virtual Optional<StoredCaches> load_caches(HTML::EnvironmentSettingsObject&) = 0;
    // The values of the first of the names, at least one and as many as one answer has room for, and nothing for a name
    // that is gone. Empty if the browser process cannot be asked.
    virtual Vector<Optional<Utf16String>> read_caches(StorageAPI::StorageAreaId, Vector<Utf16String> names) = 0;
    // The registrations of service workers of the environment's storage key, one entry per scope. Only a window's
    // thread keeps them; a worker's has none.
    virtual Optional<StoredCaches> load_registrations(HTML::EnvironmentSettingsObject&) { return {}; }
    // The IndexedDB databases of the environment's storage key, one entry per database. Only a window's thread keeps
    // them; a worker's keeps its databases in memory.
    virtual Optional<StoredCaches> load_indexed_databases(HTML::EnvironmentSettingsObject&) { return {}; }
    // Asks the browser process for something of the origin private file system of the environment's storage key. The
    // request and the response are as Libraries/LibWebView/FileSystemStore reads and writes them.
    virtual Optional<ByteBuffer> file_system_request(HTML::EnvironmentSettingsObject&, ByteBuffer const&) { return {}; }
    virtual void store_cache(StorageAPI::StorageAreaId, Utf16String const& name, Utf16String const& value) = 0;
    virtual void remove_cache(StorageAPI::StorageAreaId, Utf16String const& name) = 0;
};

WEB_API void set_cache_storage_client_for_this_thread(CacheStorageClient*);

// What the browser process relays when another process, such as a service worker's, changed caches of the area. A
// change of an area no cache storage of this thread holds is dropped.
WEB_API void cache_storage_area_did_change(StorageAPI::StorageAreaId, Optional<Utf16String> const& name, Optional<Utf16String> const& value);
WEB_API void cache_storage_area_did_reset(StorageAPI::StorageAreaId, Vector<Utf16String> const& names, Vector<Utf16String> const& values);
WEB_API CacheStorageClient* cache_storage_client_for_this_thread();
// Writes what the caches of this thread changed and have not written yet, as when a page goes away.
WEB_API void store_changed_caches_of_this_thread();
void register_cache_storage(StorageAPI::StorageAreaId, CacheStorage&);
void unregister_cache_storage(StorageAPI::StorageAreaId, CacheStorage&);

}
