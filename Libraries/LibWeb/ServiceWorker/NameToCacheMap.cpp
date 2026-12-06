/*
 * Copyright (c) 2026, Tim Flynn <trflynn89@ladybird.org>
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/Random.h>
#include <LibCrypto/Hash/Hash.h>
#include <LibWeb/Fetch/Infrastructure/HTTP/Requests.h>
#include <LibWeb/Fetch/Infrastructure/HTTP/ResponseView.h>
#include <LibWeb/ServiceWorker/NameToCacheMap.h>

namespace Web::ServiceWorker {

GC_DEFINE_ALLOCATOR(RequestResponse);

RequestResponse::RequestResponse(NonnullRefPtr<Fetch::Infrastructure::Request> request, GC::Ref<Fetch::Infrastructure::ResponseView> response)
    : request(move(request))
    , response(response)
{
}

u32 opaque_response_padding(URL::URL const& url, u64 body_size)
{
    static constexpr u32 maximum_padding = 128 * 1024;
    static u64 const secret = get_random<u64>();
    auto serialized = url.serialize();
    ByteBuffer input;
    input.append(&secret, sizeof(secret));
    input.append(serialized.bytes());
    input.append(&body_size, sizeof(body_size));
    auto digest = ::Crypto::Hash::digest(::Crypto::Hash::HashKind::SHA256, input.bytes());
    u32 value = 0;
    auto bytes = digest.bytes();
    __builtin_memcpy(&value, bytes.data(), min(sizeof(value), bytes.size()));
    return value % maximum_padding;
}

u64 RequestResponse::quota_padding() const
{
    if (response->type() != Fetch::Infrastructure::Response::Type::Opaque)
        return 0;
    auto size = body_bytes.has_value() ? body_bytes->size() : response->body_length().value_or(0);
    return opaque_response_padding(request->url(), size);
}

u64 RequestResponse::quota_size() const
{
    auto size = body_bytes.has_value() ? body_bytes->size() : response->body_length().value_or(0);
    return size + quota_padding();
}

void RequestResponse::visit_edges(Visitor& visitor)
{
    Base::visit_edges(visitor);
    visitor.visit(response);
}

}
