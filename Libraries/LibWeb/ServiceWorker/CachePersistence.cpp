/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/Base64.h>
#include <AK/MemoryStream.h>
#include <LibGC/Heap.h>
#include <LibURL/Parser.h>
#include <LibWeb/Fetch/Infrastructure/HTTP/FetchBody.h>
#include <LibWeb/Fetch/Infrastructure/HTTP/Requests.h>
#include <LibWeb/Fetch/Infrastructure/HTTP/ResponseView.h>
#include <LibWeb/Fetch/Infrastructure/HTTP/Responses.h>
#include <LibWeb/ServiceWorker/CachePersistence.h>

namespace Web::ServiceWorker {

static constexpr u32 FORMAT_VERSION = 1;

bool can_persist(RequestResponse const& request_response)
{
    using Type = Fetch::Infrastructure::Response::Type;
    if (!request_response.body_bytes.has_value())
        return false;
    auto type = request_response.response->type();
    return type == Type::Basic || type == Type::CORS || type == Type::Default;
}

static ErrorOr<void> write_bytes(AllocatingMemoryStream& stream, ReadonlyBytes bytes)
{
    TRY(stream.write_value<u32>(static_cast<u32>(bytes.size())));
    TRY(stream.write_until_depleted(bytes));
    return {};
}

static ErrorOr<void> write_headers(AllocatingMemoryStream& stream, HTTP::HeaderList const& headers)
{
    TRY(stream.write_value<u32>(static_cast<u32>(headers.headers().size())));
    for (auto const& header : headers) {
        TRY(write_bytes(stream, header.name.bytes()));
        TRY(write_bytes(stream, header.value.bytes()));
    }
    return {};
}

static ErrorOr<ByteBuffer> encode(RequestResponseList const& list)
{
    AllocatingMemoryStream stream;
    TRY(stream.write_value<u32>(FORMAT_VERSION));
    size_t count = 0;
    for (auto const& item : list.elements())
        count += can_persist(*item);
    TRY(stream.write_value<u32>(static_cast<u32>(count)));

    for (auto const& item : list.elements()) {
        if (!can_persist(*item))
            continue;
        auto const& request = *item->request;
        TRY(write_bytes(stream, request.url().serialize().bytes()));
        TRY(write_bytes(stream, request.method().bytes()));
        TRY(write_headers(stream, request.header_list()));

        auto const& response = *item->response;
        TRY(stream.write_value<u8>(static_cast<u8>(response.type())));
        TRY(stream.write_value<u16>(response.status()));
        TRY(write_bytes(stream, response.status_message().bytes()));
        TRY(stream.write_value<u32>(static_cast<u32>(response.url_list().size())));
        for (auto const& url : response.url_list())
            TRY(write_bytes(stream, url.serialize().bytes()));
        TRY(write_headers(stream, response.header_list()));
        TRY(write_bytes(stream, *item->body_bytes));
    }
    return stream.read_until_eof();
}

Utf16String serialize_cache(RequestResponseList const& list)
{
    auto bytes = encode(list);
    if (bytes.is_error())
        return {};
    auto text = encode_base64(bytes.value());
    if (text.is_error())
        return {};
    return Utf16String::from_utf8(text.value());
}

static ErrorOr<ByteBuffer> read_bytes(FixedMemoryStream& stream)
{
    auto size = TRY(stream.read_value<u32>());
    if (size > stream.remaining())
        return Error::from_string_literal("Truncated cache");
    auto buffer = TRY(ByteBuffer::create_uninitialized(size));
    TRY(stream.read_until_filled(buffer));
    return buffer;
}

static ErrorOr<NonnullRefPtr<HTTP::HeaderList>> read_headers(FixedMemoryStream& stream)
{
    auto count = TRY(stream.read_value<u32>());
    auto headers = HTTP::HeaderList::create();
    for (u32 i = 0; i < count; ++i) {
        auto name = TRY(read_bytes(stream));
        auto value = TRY(read_bytes(stream));
        headers->append_with_normalized_name({ ByteString { name.bytes() }, ByteString { value.bytes() } });
    }
    return headers;
}

static ErrorOr<void> decode(JS::Realm& realm, ReadonlyBytes bytes, RequestResponseList& list)
{
    using Type = Fetch::Infrastructure::Response::Type;
    FixedMemoryStream stream { bytes };
    if (TRY(stream.read_value<u32>()) != FORMAT_VERSION)
        return Error::from_string_literal("Unknown cache format");
    auto count = TRY(stream.read_value<u32>());
    for (u32 i = 0; i < count; ++i) {
        auto request_url_bytes = TRY(read_bytes(stream));
        auto request_url = URL::Parser::basic_parse(StringView { request_url_bytes.bytes() });
        auto method = TRY(read_bytes(stream));
        auto request_headers = TRY(read_headers(stream));

        auto type = static_cast<Type>(TRY(stream.read_value<u8>()));
        auto status = TRY(stream.read_value<u16>());
        auto status_message = TRY(read_bytes(stream));
        auto url_count = TRY(stream.read_value<u32>());
        Vector<URL::URL> url_list;
        for (u32 j = 0; j < url_count; ++j) {
            auto url_bytes = TRY(read_bytes(stream));
            if (auto url = URL::Parser::basic_parse(StringView { url_bytes.bytes() }); url.has_value())
                url_list.append(url.release_value());
        }
        auto response_headers = TRY(read_headers(stream));
        auto body = TRY(read_bytes(stream));

        if (!request_url.has_value() || !first_is_one_of(type, Type::Basic, Type::CORS, Type::Default))
            continue;

        auto request = Fetch::Infrastructure::Request::create();
        request->set_method(ByteString { method.bytes() });
        request->set_url(request_url.release_value());
        request->set_header_list(request_headers);

        auto internal = Fetch::Infrastructure::Response::create();
        internal->set_status(status);
        internal->set_status_message(ByteString { status_message.bytes() });
        internal->set_url_list(move(url_list));
        internal->set_header_list(response_headers);
        internal->set_body(Fetch::Infrastructure::byte_sequence_as_response_body(body));

        NonnullRefPtr<Fetch::Infrastructure::Response> record = internal;
        if (type == Type::Basic)
            record = Fetch::Infrastructure::BasicFilteredResponse::create(internal);
        else if (type == Type::CORS)
            record = Fetch::Infrastructure::CORSFilteredResponse::create(internal);

        auto item = GC::Heap::the().allocate<RequestResponse>(request, Fetch::Infrastructure::ResponseView::create(realm, record));
        item->body_bytes = move(body);
        list.elements().append(item);
    }
    return {};
}

GC::Ref<RequestResponseList> deserialize_cache(JS::Realm& realm, Utf16String const& text)
{
    auto list = GC::Heap::the().allocate<RequestResponseList>();
    auto bytes = decode_base64(text.to_utf8());
    if (bytes.is_error())
        return list;
    if (auto result = decode(realm, bytes.value(), *list); result.is_error()) {
        dbgln("CacheStorage: a stored cache could not be read: {}", result.error());
        list->elements().clear();
    }
    return list;
}

}
