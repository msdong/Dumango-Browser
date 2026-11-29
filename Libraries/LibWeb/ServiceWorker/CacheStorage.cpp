/*
 * Copyright (c) 2025, Aliaksandr Kalenik <kalenik.aliaksandr@gmail.com>
 * Copyright (c) 2026, Tim Flynn <trflynn89@ladybird.org>
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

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
}

void CacheStorage::finalize()
{
    Base::finalize();
    if (m_area_id.has_value())
        unregister_cache_storage(*m_area_id, *this);
}

// A cache larger than this stays in memory only, and its site fetches what it needs again after a restart. Writing it
// whole for every change would cost more than fetching it.
static constexpr size_t maximum_stored_cache_length = 16 * MiB;
static constexpr auto store_delay = AK::Duration::from_milliseconds(500);

void CacheStorage::apply_stored_change(Optional<Utf16String> const& name, Optional<Utf16String> const& value)
{
    if (!name.has_value()) {
        m_relevant_name_to_cache_map.clear();
        m_stored_caches.clear();
        return;
    }
    if (!value.has_value() || !m_settings) {
        m_relevant_name_to_cache_map.remove(*name);
        m_stored_caches.remove(*name);
        return;
    }
    m_stored_caches.set(*name);
    m_relevant_name_to_cache_map.set(*name, deserialize_cache(m_settings->realm(), *value));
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
    auto& realm = m_settings->realm();
    for (size_t i = 0; i < stored->names.size() && i < stored->values.size(); ++i) {
        // NB: An earlier version stored caches of any size; those are dropped now, and refilled by their site.
        if (stored->values[i].length_in_code_units() > maximum_stored_cache_length) {
            client->remove_cache(*m_area_id, stored->names[i]);
            continue;
        }
        m_relevant_name_to_cache_map.set(stored->names[i], deserialize_cache(realm, stored->values[i]));
        m_stored_caches.set(stored->names[i]);
    }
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
        auto value = serialize_cache(**list);
        if (value.length_in_code_units() > maximum_stored_cache_length) {
            client->remove_cache(*m_area_id, cache_name);
            continue;
        }
        client->store_cache(*m_area_id, cache_name, value);
        m_stored_caches.set(cache_name);
    }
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

// https://w3c.github.io/ServiceWorker/#cache-storage-match
void CacheStorage::match(JS::Realm& realm, Fetch::RequestInfo request, MultiCacheQueryOptions options, GC::Ref<WebIDL::Promise> promise)
{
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
    if (auto* client = cache_storage_client_for_this_thread(); client && m_area_id.has_value())
        client->remove_cache(*m_area_id, cache_name);
    return true;
}

size_t CacheStorage::delete_all_caches()
{
    auto& name_to_cache_map = relevant_name_to_cache_map();
    auto count = name_to_cache_map.size();
    if (auto* client = cache_storage_client_for_this_thread(); client && m_area_id.has_value()) {
        for (auto const& name : name_to_cache_map.keys())
            client->remove_cache(*m_area_id, name);
    }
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
