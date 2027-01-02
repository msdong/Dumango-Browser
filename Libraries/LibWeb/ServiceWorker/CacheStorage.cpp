/*
 * Copyright (c) 2025, Aliaksandr Kalenik <kalenik.aliaksandr@gmail.com>
 * Copyright (c) 2026, Tim Flynn <trflynn89@ladybird.org>
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/Random.h>
#include <LibGC/Heap.h>
#include <LibJS/Runtime/Array.h>
#include <LibJS/Runtime/PrimitiveString.h>
#include <LibWeb/Bindings/Wrappable.h>
#include <LibWeb/Bindings/WrapperWorld.h>
#include <LibWeb/HTML/Scripting/TemporaryExecutionContext.h>
#include <LibWeb/Platform/EventLoopPlugin.h>
#include <LibWeb/ServiceWorker/Cache.h>
#include <LibWeb/Fetch/Infrastructure/HTTP/Bodies.h>
#include <LibWeb/Fetch/Infrastructure/HTTP/ResponseView.h>
#include <LibWeb/HTML/Scripting/Environments.h>
#include <LibWeb/ServiceWorker/CachePersistence.h>
#include <LibWeb/Platform/Timer.h>
#include <LibWeb/ServiceWorker/CacheStorage.h>
#include <LibWeb/ServiceWorker/CacheStorageClient.h>
#include <LibWeb/StorageAPI/StorageKey.h>
#include <LibWeb/WebIDL/DOMException.h>
#include <LibWeb/WebIDL/Promise.h>

namespace Web::ServiceWorker {

GC_DEFINE_ALLOCATOR(CacheStorage);

CacheStorage::CacheStorage(GC::Ptr<HTML::EnvironmentSettingsObject> settings)
    : m_settings(settings)
{
}

void CacheStorage::visit_edges(GC::Cell::Visitor& visitor)
{
    Base::visit_edges(visitor);
    visitor.visit(m_relevant_name_to_cache_map);
    visitor.visit(m_settings);
    visitor.visit(m_store_timer);
    for (auto& [id, entry] : m_stored_entries)
        visitor.visit(entry);
}

void CacheStorage::finalize()
{
    Base::finalize();
    if (m_area_id.has_value())
        unregister_cache_storage(*m_area_id, *this);
}

// A response larger than this stays in memory only, and its site fetches it again after a restart.
static constexpr size_t maximum_stored_entry_length = 16 * MiB;
static constexpr auto store_delay = AK::Duration::from_milliseconds(500);

// NB: A change that another page or worker of the site made goes into the list a Cache object of this one holds, so
//     that the object sees it, rather than into a new list that object would never see.
void CacheStorage::set_cache_list(Utf16String const& cache_name, GC::Ref<RequestResponseList> list)
{
    if (auto existing = m_relevant_name_to_cache_map.get(cache_name); existing.has_value() && existing->ptr() != list.ptr()) {
        auto& elements = (*existing)->elements();
        elements.clear();
        for (auto& item : list->elements())
            elements.append(item);
        return;
    }
    m_relevant_name_to_cache_map.set(cache_name, list);
}

void CacheStorage::build_cache_from_manifest(Utf16String const& cache_name, Vector<u64> entry_ids)
{
    auto list = GC::Heap::the().allocate<RequestResponseList>();
    for (auto id : entry_ids) {
        if (auto entry = m_stored_entries.get(id); entry.has_value())
            list->elements().append(*entry);
    }
    set_cache_list(cache_name, list);
    m_stored_manifests.set(cache_name, move(entry_ids));
    m_whole_stored_caches.remove(cache_name);
    m_stored_caches.set(cache_name);
}

void CacheStorage::apply_stored_change(Optional<Utf16String> const& name, Optional<Utf16String> const& value)
{
    if (!name.has_value()) {
        m_relevant_name_to_cache_map.clear();
        m_stored_caches.clear();
        m_stored_entries.clear();
        m_stored_manifests.clear();
        m_whole_stored_caches.clear();
        return;
    }
    auto stored = parse_stored_name(*name);
    switch (stored.kind) {
    case StoredName::Kind::Entry:
        if (!value.has_value() || !m_settings) {
            m_stored_entries.remove(*stored.entry_id);
        } else if (auto entry = deserialize_entry(m_settings->realm(), *value)) {
            entry->stored_id = stored.entry_id;
            m_stored_entries.set(*stored.entry_id, *entry);
        }
        return;
    case StoredName::Kind::Manifest:
        if (!value.has_value() || !m_settings) {
            m_relevant_name_to_cache_map.remove(stored.cache_name);
            m_stored_caches.remove(stored.cache_name);
            m_stored_manifests.remove(stored.cache_name);
        } else if (auto ids = deserialize_manifest(*value); ids.has_value()) {
            build_cache_from_manifest(stored.cache_name, ids.release_value());
        }
        return;
    case StoredName::Kind::WholeCache:
        if (!value.has_value() || !m_settings) {
            m_whole_stored_caches.remove(stored.cache_name);
            // NB: Only a cache the profile keeps whole goes with it; one kept in entries changes with its manifest.
            if (!m_stored_manifests.contains(stored.cache_name)) {
                m_relevant_name_to_cache_map.remove(stored.cache_name);
                m_stored_caches.remove(stored.cache_name);
            }
            return;
        }
        m_whole_stored_caches.set(stored.cache_name);
        m_stored_caches.set(stored.cache_name);
        set_cache_list(stored.cache_name, deserialize_cache(m_settings->realm(), *value));
        return;
    case StoredName::Kind::Unknown:
        return;
    }
}

// NB: The entries come first, so that the caches that list them find them.
void CacheStorage::load_stored(Vector<Utf16String> const& names, Vector<Utf16String> const& values)
{
    for (auto pass : { StoredName::Kind::Entry, StoredName::Kind::Manifest, StoredName::Kind::WholeCache }) {
        for (size_t i = 0; i < names.size() && i < values.size(); ++i) {
            if (parse_stored_name(names[i]).kind == pass)
                take_in_stored(names[i], values[i]);
        }
    }
}

void CacheStorage::take_in_stored(Utf16String const& name, Utf16String const& value)
{
    // NB: An earlier version stored caches of any size; those are dropped now, and refilled by their site.
    if (value.length_in_code_units() > maximum_stored_entry_length && parse_stored_name(name).kind == StoredName::Kind::WholeCache) {
        if (auto* client = cache_storage_client_for_this_thread(); client && m_area_id.has_value())
            client->remove_cache(*m_area_id, name);
        return;
    }
    apply_stored_change(name, value);
}

// How many names one request asks for. The browser process answers for as many of them as it has room for.
static constexpr size_t names_per_read = 64;

bool CacheStorage::read_stored(Vector<Utf16String> const& names)
{
    auto* client = cache_storage_client_for_this_thread();
    if (!client || !m_area_id.has_value())
        return false;

    for (size_t position = 0; position < names.size();) {
        auto requested = names.span().slice(position).trim(names_per_read);
        auto values = client->read_caches(*m_area_id, Vector<Utf16String> { requested });
        if (values.is_empty() || values.size() > requested.size())
            return false;
        for (size_t i = 0; i < values.size(); ++i) {
            if (values[i].has_value())
                take_in_stored(requested[i], *values[i]);
        }
        position += values.size();
    }
    return true;
}

void CacheStorage::apply_stored_reset(Vector<Utf16String> const& names, Vector<Utf16String> const& values)
{
    apply_stored_change({}, {});
    load_stored(names, values);
}

// The caches the profile keeps for the storage key are read once, the first time the page uses one.
void CacheStorage::ensure_loaded()
{
    if (m_loaded)
        return;
    m_loaded = true;
    auto* client = cache_storage_client_for_this_thread();
    if (!client || !m_settings)
        return;
    auto stored = client->load_caches(*m_settings);
    if (!stored.has_value())
        return;
    m_area_id = stored->area_id;
    register_cache_storage(*m_area_id, *this);

    // NB: As in load_stored(), the entries come first, so that the caches that list them find them.
    Vector<Utf16String> entries;
    Vector<Utf16String> manifests;
    Vector<Utf16String> whole_caches;
    for (auto const& name : stored->names) {
        switch (parse_stored_name(name).kind) {
        case StoredName::Kind::Entry:
            entries.append(name);
            break;
        case StoredName::Kind::Manifest:
            manifests.append(name);
            break;
        case StoredName::Kind::WholeCache:
            whole_caches.append(name);
            break;
        case StoredName::Kind::Unknown:
            break;
        }
    }
    if (!read_stored(entries) || !read_stored(manifests))
        return;

    // NB: Another page or worker may have changed a cache while this one was reading, so a cache can list entries that
    //     were not there at first.
    Vector<Utf16String> added_entries;
    HashTable<Utf16String> caches_with_added_entries;
    for (auto const& [cache_name, entry_ids] : m_stored_manifests) {
        for (auto id : entry_ids) {
            if (m_stored_entries.contains(id))
                continue;
            added_entries.append(stored_entry_name(cache_name, id));
            caches_with_added_entries.set(cache_name);
        }
    }
    if (!read_stored(added_entries))
        return;
    for (auto const& cache_name : caches_with_added_entries)
        build_cache_from_manifest(cache_name, *m_stored_manifests.get(cache_name));

    if (!read_stored(whole_caches))
        return;
    // NB: Only once every cache is known to be read may an entry pass for one that no cache lists.
    remove_unlisted_entries(stored->names);
}

// NB: An entry that no cache lists is one a page or worker wrote while another wrote the cache's list. Nothing reads it
//     anymore, so it goes, as it would take up space in the profile for good.
void CacheStorage::remove_unlisted_entries(Vector<Utf16String> const& names)
{
    auto* client = cache_storage_client_for_this_thread();
    if (!client || !m_area_id.has_value())
        return;
    for (auto const& name : names) {
        auto stored = parse_stored_name(name);
        if (stored.kind != StoredName::Kind::Entry)
            continue;
        auto ids = m_stored_manifests.get(stored.cache_name);
        if (ids.has_value() && ids->contains_slow(*stored.entry_id))
            continue;
        client->remove_cache(*m_area_id, name);
        m_stored_entries.remove(*stored.entry_id);
    }
}

u64 CacheStorage::usage_in_bytes() const
{
    u64 usage = 0;
    for (auto const& [name, list] : m_relevant_name_to_cache_map) {
        for (auto const& item : list->elements())
            usage += item->quota_size();
    }
    return usage;
}

void CacheStorage::store(Utf16String const& cache_name, RequestResponseList const&)
{
    if (!m_area_id.has_value())
        return;
    m_changed_caches.set(cache_name);
    if (!m_stored_caches.contains(cache_name)) {
        store_changed_caches();
        return;
    }
    if (!m_store_timer) {
        m_store_timer = Platform::Timer::create_single_shot(GC::Heap::the(), store_delay, GC::create_function(GC::Heap::the(), GC::captures(*this), [](auto& self) {
            self.store_changed_caches();
        }));
    }
    if (!m_store_timer->is_active())
        m_store_timer->start();
}

// NB: Only the entries that are new are written, and those that left the cache removed, so that a large cache costs no
//     more to keep than its changes.
void CacheStorage::store_changed_caches()
{
    auto* client = cache_storage_client_for_this_thread();
    auto changed_caches = move(m_changed_caches);
    if (!client || !m_area_id.has_value())
        return;
    for (auto const& cache_name : changed_caches) {
        auto list = m_relevant_name_to_cache_map.get(cache_name);
        if (!list.has_value())
            continue;

        Vector<u64> entry_ids;
        for (auto& item : (*list)->elements()) {
            if (!can_persist(*item))
                continue;
            if (!item->stored_id.has_value()) {
                if (item->body_bytes->size() > maximum_stored_entry_length)
                    continue;
                auto value = serialize_entry(*item);
                if (value.is_empty())
                    continue;
                // NB: The pages and workers of a site write to the same caches, so an entry's id is random.
                u64 id = 0;
                do {
                    id = get_random<u64>();
                } while (id == 0 || m_stored_entries.contains(id));
                client->store_cache(*m_area_id, stored_entry_name(cache_name, id), value);
                item->stored_id = id;
                m_stored_entries.set(id, item);
            }
            entry_ids.append(*item->stored_id);
        }

        if (auto previous = m_stored_manifests.get(cache_name); previous.has_value()) {
            for (auto id : *previous) {
                if (entry_ids.contains_slow(id))
                    continue;
                client->remove_cache(*m_area_id, stored_entry_name(cache_name, id));
                m_stored_entries.remove(id);
            }
        }
        client->store_cache(*m_area_id, stored_manifest_name(cache_name), serialize_manifest(entry_ids));
        m_stored_manifests.set(cache_name, move(entry_ids));
        m_stored_caches.set(cache_name);
        if (m_whole_stored_caches.remove(cache_name))
            client->remove_cache(*m_area_id, cache_name);
    }
}

void CacheStorage::remove_stored_cache(Utf16String const& cache_name)
{
    m_changed_caches.remove(cache_name);
    m_stored_caches.remove(cache_name);
    auto* client = cache_storage_client_for_this_thread();
    if (!client || !m_area_id.has_value())
        return;
    if (auto previous = m_stored_manifests.take(cache_name); previous.has_value()) {
        for (auto id : *previous) {
            client->remove_cache(*m_area_id, stored_entry_name(cache_name, id));
            m_stored_entries.remove(id);
        }
        client->remove_cache(*m_area_id, stored_manifest_name(cache_name));
    }
    if (m_whole_stored_caches.remove(cache_name))
        client->remove_cache(*m_area_id, cache_name);
}

void CacheStorage::cache_did_change(JS::Realm& realm, GC::Ref<RequestResponseList> list)
{
    if (!m_area_id.has_value())
        return;
    Optional<Utf16String> cache_name;
    for (auto const& [name, cache] : m_relevant_name_to_cache_map) {
        if (cache == list) {
            cache_name = name;
            break;
        }
    }
    if (!cache_name.has_value())
        return;

    // NB: A response's body is read once, from a copy, as the cache keeps the response itself readable.
    bool waiting = false;
    for (auto& item : list->elements()) {
        if (item->body_bytes.has_value())
            continue;
        if (auto source = item->response->body_source(); source.has_value()) {
            item->body_bytes = MUST(ByteBuffer::copy(source->bytes()));
            continue;
        }
        if (!item->response->body()) {
            item->body_bytes = ByteBuffer {};
            continue;
        }
        waiting = true;
        if (item->is_reading_body)
            continue;
        item->is_reading_body = true;
        auto copy = item->response->clone(realm);
        auto on_read = GC::create_function(GC::Heap::the(), GC::captures(*this, item, list, realm), [](auto& self, auto& item, auto& list, auto& realm, ByteBuffer bytes) {
            item->is_reading_body = false;
            item->body_bytes = move(bytes);
            self.cache_did_change(realm, list);
        });
        auto on_error = GC::create_function(GC::Heap::the(), GC::captures(item), [](auto& item, JS::Value) {
            item->is_reading_body = false;
        });
        copy->body()->fully_read(realm, on_read, on_error, GC::Ref { realm.global_object() });
    }
    if (!waiting)
        store(*cache_name, *list);
}

// https://w3c.github.io/ServiceWorker/#cachestorage-interface
// A document or worker of an opaque origin, such as one in a sandbox, has no storage key, and no caches with it.
bool CacheStorage::reject_without_storage_key(JS::Realm& realm, GC::Ref<WebIDL::Promise> promise) const
{
    if (!m_settings || StorageAPI::obtain_a_storage_key(*m_settings).has_value())
        return false;
    WebIDL::reject_promise(realm, promise, WebIDL::SecurityError::create("This document has no access to cache storage"_utf16));
    return true;
}

// https://w3c.github.io/ServiceWorker/#cache-storage-match
void CacheStorage::match(JS::Realm& realm, Fetch::RequestInfo request, MultiCacheQueryOptions options, GC::Ref<WebIDL::Promise> promise)
{
    if (reject_without_storage_key(realm, promise))
        return;

    // 1. If options["cacheName"] exists, then:
    if (options.cache_name.has_value()) {
        // 1. Return a new promise promise and run the following substeps in parallel:
        Platform::EventLoopPlugin::the().deferred_invoke(GC::create_function(GC::Heap::the(), GC::captures(*this, realm, promise, move(request), move(options)), [](auto& self, auto& realm, auto& promise, auto& request, auto& options) {
            HTML::TemporaryExecutionContext context { realm, HTML::TemporaryExecutionContext::CallbacksEnabled::Yes };

            // 1. For each cacheName → cache of the relevant name to cache map:
            //     1. If options["cacheName"] matches cacheName, then:
            if (auto result = self.relevant_name_to_cache_map().get(*options.cache_name); result.has_value()) {
                // 1. Resolve promise with the result of running the algorithm specified in match(request, options)
                //    method of Cache interface with request and options (providing cache as thisArgument to the
                //    [[Call]] internal method of match(request, options).)
                auto cache = GC::Heap::the().allocate<Cache>(result.release_value(), self);
                auto match_promise = WebIDL::create_promise(realm);
                cache->match(realm, move(request), move(options), match_promise);
                WebIDL::resolve_promise(promise, match_promise->promise());

                // 2. Abort these steps.
                return;
            }

            // 2. Resolve promise with undefined.
            WebIDL::resolve_promise(promise);
        }));
    }
    // 2. Else:
    else {
        // 1. Let promise be a promise resolved with undefined.
        auto internal_promise = WebIDL::create_resolved_promise(realm, JS::js_undefined());

        // 2. For each cacheName → cache of the relevant name to cache map:
        for (auto const& [cache_name, cache_list] : relevant_name_to_cache_map()) {
            // 1. Set promise to the result of reacting to itself with a fulfillment handler that, when called with
            //    argument response, performs the following substeps:
            internal_promise = WebIDL::upon_fulfillment(internal_promise, GC::create_function(GC::Heap::the(), GC::captures(realm, cache_list, request, options), [](auto& realm, auto& cache_list, auto& request, auto& options, JS::Value response) -> WebIDL::ExceptionOr<JS::Value> {
                HTML::TemporaryExecutionContext context { realm, HTML::TemporaryExecutionContext::CallbacksEnabled::Yes };

                // 1. If response is not undefined, return response.
                if (!response.is_undefined())
                    return response;

                // 2. Return the result of running the algorithm specified in match(request, options) method of Cache
                //    interface with request and options as the arguments (providing cache as thisArgument to the
                //    [[Call]] internal method of match(request, options).)
                auto cache = GC::Heap::the().allocate<Cache>(cache_list);
                auto match_promise = WebIDL::create_promise(realm);
                cache->match(realm, move(request), move(options), match_promise);
                return match_promise->promise();
            }));
        }

        WebIDL::react_to_promise(internal_promise,
            GC::create_function(GC::Heap::the(), GC::captures(promise), [](auto& promise, JS::Value value) -> WebIDL::ExceptionOr<JS::Value> {
                WebIDL::resolve_promise(promise, value);
                return JS::js_undefined();
            }),
            GC::create_function(GC::Heap::the(), GC::captures(promise), [](auto& promise, JS::Value reason) -> WebIDL::ExceptionOr<JS::Value> {
                WebIDL::reject_promise(promise, reason);
                return JS::js_undefined();
            }));
    }
}

// https://w3c.github.io/ServiceWorker/#cache-storage-has
void CacheStorage::has(JS::Realm& realm, Utf16String const& cache_name, GC::Ref<WebIDL::Promise> promise)
{
    if (reject_without_storage_key(realm, promise))
        return;

    // 2. Run the following substeps in parallel:
    Platform::EventLoopPlugin::the().deferred_invoke(GC::create_function(GC::Heap::the(), GC::captures(*this, realm, promise, cache_name), [](auto& self, auto& realm, auto& promise, auto& cache_name) {
        HTML::TemporaryExecutionContext context { realm, HTML::TemporaryExecutionContext::CallbacksEnabled::Yes };

        // 1. For each key -> value of the relevant name to cache map:
        //     1. If cacheName matches key, resolve promise with true and abort these steps.
        // 2. Resolve promise with false.
        WebIDL::resolve_promise(promise, JS::Value { self.contains_cache(cache_name) });
    }));
}

// https://w3c.github.io/ServiceWorker/#cache-storage-open
void CacheStorage::open(JS::Realm& realm, Utf16String const& cache_name, GC::Ref<WebIDL::Promise> promise)
{
    if (reject_without_storage_key(realm, promise))
        return;

    // 2. Run the following substeps in parallel:
    Platform::EventLoopPlugin::the().deferred_invoke(GC::create_function(GC::Heap::the(), GC::captures(*this, realm, promise, cache_name), [](auto& self, auto& realm, auto& promise, auto& cache_name) {
        HTML::TemporaryExecutionContext context { realm, HTML::TemporaryExecutionContext::CallbacksEnabled::Yes };

        // 1. If cacheName matches an existing cache, resolve promise with a new Cache object that represents it.
        // 2. Otherwise, create a new request response list and set the relevant name to cache map[cacheName] to it.
        //    If this cache write operation failed due to exceeding the granted quota limit, reject promise with a
        //    QuotaExceededError and abort these steps.
        // FIXME: Handle cache quotas in CacheStorage::get_or_create_cache().
        auto cache = self.get_or_create_cache(cache_name);

        // 4. Resolve promise with a new Cache object that represents cache.
        auto cache_object = GC::Heap::the().allocate<Cache>(cache, self);
        WebIDL::resolve_promise(promise, Bindings::wrap(Bindings::host_defined_wrapper_world(realm), realm, cache_object));
    }));
}

// https://w3c.github.io/ServiceWorker/#cache-storage-delete
void CacheStorage::delete_(JS::Realm& realm, Utf16String const& cache_name, GC::Ref<WebIDL::Promise> promise)
{
    if (reject_without_storage_key(realm, promise))
        return;

    // 2. Run the following substeps in parallel:
    Platform::EventLoopPlugin::the().deferred_invoke(GC::create_function(GC::Heap::the(), GC::captures(*this, realm, promise, cache_name), [](auto& self, auto& realm, auto& promise, auto& cache_name) {
        HTML::TemporaryExecutionContext context { realm, HTML::TemporaryExecutionContext::CallbacksEnabled::Yes };

        // 1. If cacheName does not match an entry, resolve promise with false and abort these steps.
        // 2. Otherwise, remove the relevant name to cache map[cacheName] and resolve promise with true.
        auto const removed_cache = self.delete_cache(cache_name);
        WebIDL::resolve_promise(promise, JS::Value { removed_cache });

        // Note: After this step, the existing DOM objects (i.e. the currently referenced Cache, Request, and Response
        //       objects) should remain functional.
    }));
}

// https://w3c.github.io/ServiceWorker/#cache-storage-keys
void CacheStorage::keys(JS::Realm& realm, GC::Ref<WebIDL::Promise> promise)
{
    if (reject_without_storage_key(realm, promise))
        return;

    // 2. Run the following substeps in parallel:
    Platform::EventLoopPlugin::the().deferred_invoke(GC::create_function(GC::Heap::the(), GC::captures(*this, realm, promise), [](auto& self, auto& realm, auto& promise) {
        HTML::TemporaryExecutionContext context { realm, HTML::TemporaryExecutionContext::CallbacksEnabled::Yes };

        // 1. Let cacheKeys be the result of getting the keys of the relevant name to cache map.
        auto cache_keys = self.cache_keys();

        // Note: The items in the result ordered set are in the order that their corresponding entry was added to the
        //       name to cache map.

        // 2. Resolve promise with cacheKeys.
        WebIDL::resolve_promise(promise, JS::Array::create_from<Utf16String>(realm, cache_keys, [&](Utf16String const& cache_key) {
            return JS::PrimitiveString::create(realm.vm(), cache_key);
        }));
    }));
}

bool CacheStorage::contains_cache(Utf16String const& cache_name)
{
    return relevant_name_to_cache_map().contains(cache_name);
}

bool CacheStorage::delete_cache(Utf16String const& cache_name)
{
    if (!contains_cache(cache_name))
        return false;

    relevant_name_to_cache_map().remove(cache_name);
    remove_stored_cache(cache_name);
    return true;
}

size_t CacheStorage::delete_all_caches()
{
    auto& name_to_cache_map = relevant_name_to_cache_map();
    auto count = name_to_cache_map.size();
    for (auto const& name : name_to_cache_map.keys())
        remove_stored_cache(name);
    name_to_cache_map.clear();
    return count;
}

GC::Ref<RequestResponseList> CacheStorage::get_or_create_cache(Utf16String const& cache_name)
{
    if (auto cache = relevant_name_to_cache_map().get(cache_name); cache.has_value())
        return cache.release_value();

    auto cache = GC::Heap::the().allocate<RequestResponseList>();
    relevant_name_to_cache_map().set(cache_name, cache);
    store(cache_name, *cache);
    return cache;
}

Vector<Utf16String> CacheStorage::cache_keys()
{
    return relevant_name_to_cache_map().keys();
}

// https://w3c.github.io/ServiceWorker/#relevant-name-to-cache-map
NameToCacheMap& CacheStorage::relevant_name_to_cache_map()
{
    // The relevant name to cache map for a CacheStorage object is the name to cache map associated with the result of
    // running obtain a local storage bottle map with the object’s relevant settings object and "caches".

    // NB: The browser process keeps the caches in the profile; this process holds them as they were read from there.
    ensure_loaded();
    return m_relevant_name_to_cache_map;
}

}
