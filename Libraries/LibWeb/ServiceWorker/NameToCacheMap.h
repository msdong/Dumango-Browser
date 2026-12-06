/*
 * Copyright (c) 2026, Tim Flynn <trflynn89@ladybird.org>
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/ByteBuffer.h>
#include <AK/Utf16String.h>
#include <LibGC/Cell.h>
#include <LibGC/CellAllocator.h>
#include <LibGC/HeapVector.h>
#include <LibWeb/Forward.h>

namespace Web::ServiceWorker {

// https://w3c.github.io/ServiceWorker/#dfn-request-response-list
// The padding of an opaque response of the URL whose body has the size.
u32 opaque_response_padding(URL::URL const&, u64 body_size);

struct RequestResponse : public GC::Cell {
    GC_CELL(RequestResponse, GC::Cell);
    GC_DECLARE_ALLOCATOR(RequestResponse);

    RequestResponse(NonnullRefPtr<Fetch::Infrastructure::Request>, GC::Ref<Fetch::Infrastructure::ResponseView>);

    virtual void visit_edges(Visitor&) override;

    NonnullRefPtr<Fetch::Infrastructure::Request> request;
    GC::Ref<Fetch::Infrastructure::ResponseView> response;

    // The bytes of the response's body, once read, so that the cache can be kept in the profile.
    Optional<ByteBuffer> body_bytes;
    bool is_reading_body { false };

    // NB: An opaque response counts with a padding, so that the quota and the estimate a page sees tell nothing about
    //     the size of a cross-origin response. The padding is the same each time the same response is put, so that it
    //     cannot be averaged out, and differs from one process to the next.
    u64 quota_padding() const;
    u64 quota_size() const;

    // The entry the profile keeps the request and response in, once it does.
    Optional<u64> stored_id;
};

// https://w3c.github.io/ServiceWorker/#dfn-request-response-list
using RequestResponseList = GC::HeapVector<GC::Ref<RequestResponse>>;

// https://w3c.github.io/ServiceWorker/#dfn-name-to-cache-map
using NameToCacheMap = OrderedHashMap<Utf16String, GC::Ref<RequestResponseList>>;

}
