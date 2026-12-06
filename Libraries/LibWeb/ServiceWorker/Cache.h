/*
 * Copyright (c) 2026, Tim Flynn <trflynn89@ladybird.org>
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/Optional.h>
#include <AK/String.h>
#include <LibGC/Function.h>
#include <LibWeb/Bindings/CacheStorage.h>
#include <LibWeb/Bindings/Wrappable.h>
#include <LibWeb/Fetch/Request.h>
#include <LibWeb/ServiceWorker/NameToCacheMap.h>
#include <LibWeb/WebIDL/Promise.h>

namespace Web::ServiceWorker {

using CacheQueryOptions = Bindings::CacheQueryOptions;
using MultiCacheQueryOptions = Bindings::MultiCacheQueryOptions;

// https://w3c.github.io/ServiceWorker/#dfn-cache-batch-operation
struct CacheBatchOperation : public GC::Cell {
    GC_CELL(CacheBatchOperation, GC::Cell);
    GC_DECLARE_ALLOCATOR(CacheBatchOperation);

    enum class Type : u8 {
        Delete,
        Put,
    };

    CacheBatchOperation(Type type, NonnullRefPtr<Fetch::Infrastructure::Request> request, GC::Ptr<Fetch::Infrastructure::ResponseView> response = {}, CacheQueryOptions options = {})
        : type(type)
        , request(request)
        , response(response)
        , options(options)
    {
    }

    virtual void visit_edges(Visitor&) override;

    Type type;
    NonnullRefPtr<Fetch::Infrastructure::Request> request;
    GC::Ptr<Fetch::Infrastructure::ResponseView> response;
    CacheQueryOptions options;

    // The response's body, read before the batch runs, so that the cache knows what the response takes up.
    Optional<ByteBuffer> body_bytes;
};

// https://w3c.github.io/ServiceWorker/#cache-interface
class Cache : public Bindings::GCAllocatedWrappable {
    WEB_WRAPPABLE(Cache, Bindings::GCAllocatedWrappable);
    GC_DECLARE_ALLOCATOR(Cache);

public:
    void match(JS::Realm&, Fetch::RequestInfo, CacheQueryOptions, GC::Ref<WebIDL::Promise>);
    void match_all(JS::Realm&, Optional<Fetch::RequestInfo>, CacheQueryOptions, GC::Ref<WebIDL::Promise>);
    void add(JS::Realm&, Fetch::RequestInfo, GC::Ref<WebIDL::Promise>);
    void add_all(JS::Realm&, ReadonlySpan<Fetch::RequestInfo>, GC::Ref<WebIDL::Promise>);
    void put(JS::Realm&, Fetch::RequestInfo, GC::Ref<Fetch::Response>, GC::Ref<WebIDL::Promise>);
    void delete_(JS::Realm&, Fetch::RequestInfo, CacheQueryOptions, GC::Ref<WebIDL::Promise>);
    void keys(JS::Realm&, Optional<Fetch::RequestInfo>, CacheQueryOptions, GC::Ref<WebIDL::Promise>);

private:
    // The cache storage keeps the cache in the profile; a cache that no storage names is kept in memory only.
    explicit Cache(GC::Ref<RequestResponseList>, GC::Ptr<CacheStorage> = {});

    virtual void visit_edges(GC::Cell::Visitor&) override;

    enum class CloneCache {
        No,
        Yes,
    };
    GC::Ref<RequestResponseList> query_cache(JS::Realm&, NonnullRefPtr<Fetch::Infrastructure::Request> request_query, CacheQueryOptions options = {}, GC::Ptr<RequestResponseList> = {}, CloneCache = Cache::CloneCache::Yes);
    WebIDL::ExceptionOr<bool> batch_cache_operations(JS::Realm&, GC::Ref<GC::HeapVector<GC::Ref<CacheBatchOperation>>>);
    void run_batch_and_settle(JS::Realm&, GC::Ref<GC::HeapVector<GC::Ref<CacheBatchOperation>>>, GC::Ref<WebIDL::Promise>);
    // How many more bytes of bodies the caches of this site may take up.
    u64 room_in_caches() const;
    void settle_put(JS::Realm&, GC::Ref<GC::HeapVector<GC::Ref<CacheBatchOperation>>> operations, GC::Ref<WebIDL::Promise>);

    GC::Ref<RequestResponseList> m_request_response_list;
    GC::Ptr<CacheStorage> m_cache_storage;
};

}
