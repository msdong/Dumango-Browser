/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/Base64.h>
#include <AK/MemoryStream.h>
#include <AK/Utf16StringBuilder.h>
#include <LibGC/Heap.h>
#include <LibURL/Parser.h>
#include <LibWeb/Fetch/Infrastructure/HTTP/FetchBody.h>
#include <LibWeb/Fetch/Infrastructure/HTTP/Requests.h>
#include <LibWeb/Fetch/Infrastructure/HTTP/ResponseView.h>
#include <LibWeb/Fetch/Infrastructure/HTTP/Responses.h>
#include <LibWeb/ServiceWorker/CachePersistence.h>

namespace Web::ServiceWorker {

// NB: Version 1 kept a whole cache in one entry. Now a cache's entry lists the entries of its requests and responses,
//     each of which is written once, as it comes.
static constexpr u32 FORMAT_VERSION = 1;
static constexpr u32 MANIFEST_FORMAT_VERSION = 2;
static constexpr u32 ENTRY_FORMAT_VERSION = 3;
static constexpr char16_t MANIFEST_PREFIX = 0x1D;
static constexpr char16_t ENTRY_PREFIX = 0x1E;
static constexpr char16_t ENTRY_SEPARATOR = 0x1F;

bool can_persist(RequestResponse const& request_response)
{
    using Type = Fetch::Infrastructure::Response::Type;
    if (!request_response.body_bytes.has_value())
        return false;
    auto type = request_response.response->type();
    return type == Type::Basic || type == Type::CORS || type == Type::Default || type == Type::Opaque;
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

static ErrorOr<void> write_item(AllocatingMemoryStream& stream, RequestResponse const& item_cell)
{
    auto const* item = &item_cell;
    {
        auto const& request = *item->request;
        TRY(write_bytes(stream, request.url().serialize().bytes()));
        TRY(write_bytes(stream, request.method().bytes()));
        TRY(write_headers(stream, request.header_list()));

        // NB: An opaque response keeps what its internal response holds, which it filters again as it is read back.
        auto const& view = *item->response;
        auto type = view.type();
        NonnullRefPtr<Fetch::Infrastructure::Response const> record = view.record();
        if (type == Fetch::Infrastructure::Response::Type::Opaque) {
            if (auto const* filtered = as_if<Fetch::Infrastructure::FilteredResponse>(*record))
                record = filtered->internal_response();
        }
        auto const& response = *record;
        TRY(stream.write_value<u8>(static_cast<u8>(type)));
        TRY(stream.write_value<u16>(response.status()));
        TRY(write_bytes(stream, response.status_message().bytes()));
        TRY(stream.write_value<u32>(static_cast<u32>(response.url_list().size())));
        for (auto const& url : response.url_list())
            TRY(write_bytes(stream, url.serialize().bytes()));
        TRY(write_headers(stream, response.header_list()));
        TRY(write_bytes(stream, *item->body_bytes));
    }
    return {};
}

static ErrorOr<ByteBuffer> encode_entry(RequestResponse const& item)
{
    AllocatingMemoryStream stream;
    TRY(stream.write_value<u32>(ENTRY_FORMAT_VERSION));
    TRY(write_item(stream, item));
    // NB: The profile keeps an opaque response with its padding, which the reader skips, so that what the site's
    //     storage takes up, as estimate() tells, is padded as well.
    if (auto padding = item.quota_padding(); padding > 0) {
        auto zeros = TRY(ByteBuffer::create_zeroed(padding));
        TRY(stream.write_until_depleted(zeros));
    }
    return stream.read_until_eof();
}

static Utf16String base64_text(ErrorOr<ByteBuffer> bytes)
{
    if (bytes.is_error())
        return {};
    auto text = encode_base64(bytes.value());
    if (text.is_error())
        return {};
    return Utf16String::from_utf8(text.value());
}

Utf16String serialize_entry(RequestResponse const& item)
{
    return base64_text(encode_entry(item));
}

Utf16String serialize_manifest(ReadonlySpan<u64> entry_ids)
{
    auto bytes = [&]() -> ErrorOr<ByteBuffer> {
        AllocatingMemoryStream stream;
        TRY(stream.write_value<u32>(MANIFEST_FORMAT_VERSION));
        TRY(stream.write_value<u32>(static_cast<u32>(entry_ids.size())));
        for (auto id : entry_ids)
            TRY(stream.write_value<u64>(id));
        return stream.read_until_eof();
    }();
    return base64_text(move(bytes));
}

Optional<Vector<u64>> deserialize_manifest(Utf16String const& text)
{
    auto bytes = decode_base64(text.to_utf8());
    if (bytes.is_error())
        return {};
    auto ids = [&]() -> ErrorOr<Vector<u64>> {
        FixedMemoryStream stream { bytes.value().bytes() };
        if (TRY(stream.read_value<u32>()) != MANIFEST_FORMAT_VERSION)
            return Error::from_string_literal("Not a cache manifest");
        auto count = TRY(stream.read_value<u32>());
        if (count > stream.remaining() / sizeof(u64))
            return Error::from_string_literal("Truncated cache manifest");
        Vector<u64> ids;
        TRY(ids.try_ensure_capacity(count));
        for (u32 i = 0; i < count; ++i)
            ids.unchecked_append(TRY(stream.read_value<u64>()));
        return ids;
    }();
    if (ids.is_error())
        return {};
    return ids.release_value();
}

Utf16String stored_manifest_name(Utf16String const& cache_name)
{
    Utf16StringBuilder builder;
    builder.append_code_unit(MANIFEST_PREFIX);
    builder.append(cache_name.utf16_view());
    return builder.to_string();
}

Utf16String stored_entry_name(Utf16String const& cache_name, u64 entry_id)
{
    Utf16StringBuilder builder;
    builder.append_code_unit(ENTRY_PREFIX);
    builder.append_ascii(ByteString::number(entry_id));
    builder.append_code_unit(ENTRY_SEPARATOR);
    builder.append(cache_name.utf16_view());
    return builder.to_string();
}

StoredName parse_stored_name(Utf16String const& name)
{
    auto view = name.utf16_view();
    if (!view.is_empty() && view.code_unit_at(0) == MANIFEST_PREFIX)
        return { StoredName::Kind::Manifest, Utf16String::from_utf16(view.substring_view(1)), {} };
    if (!view.is_empty() && view.code_unit_at(0) == ENTRY_PREFIX) {
        for (size_t i = 1; i < view.length_in_code_units(); ++i) {
            if (view.code_unit_at(i) != ENTRY_SEPARATOR)
                continue;
            auto id = view.substring_view(1, i - 1).to_number<u64>();
            if (!id.has_value())
                break;
            return { StoredName::Kind::Entry, Utf16String::from_utf16(view.substring_view(i + 1)), *id };
        }
        return { StoredName::Kind::Unknown, {}, {} };
    }
    return { StoredName::Kind::WholeCache, name, {} };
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

static ErrorOr<GC::Ptr<RequestResponse>> read_item(JS::Realm& realm, FixedMemoryStream& stream)
{
    using Type = Fetch::Infrastructure::Response::Type;
    {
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

        if (!request_url.has_value() || !first_is_one_of(type, Type::Basic, Type::CORS, Type::Default, Type::Opaque))
            return GC::Ptr<RequestResponse> {};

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

        internal->mark_as_from_cache_storage();
        NonnullRefPtr<Fetch::Infrastructure::Response> record = internal;
        if (type == Type::Basic)
            record = Fetch::Infrastructure::BasicFilteredResponse::create(internal);
        else if (type == Type::CORS)
            record = Fetch::Infrastructure::CORSFilteredResponse::create(internal);
        else if (type == Type::Opaque)
            record = Fetch::Infrastructure::OpaqueFilteredResponse::create(internal);

        auto item = GC::Heap::the().allocate<RequestResponse>(request, Fetch::Infrastructure::ResponseView::create(realm, record));
        item->body_bytes = move(body);
        return GC::Ptr<RequestResponse> { item };
    }
}

static ErrorOr<void> decode(JS::Realm& realm, ReadonlyBytes bytes, RequestResponseList& list)
{
    FixedMemoryStream stream { bytes };
    if (TRY(stream.read_value<u32>()) != FORMAT_VERSION)
        return Error::from_string_literal("Unknown cache format");
    auto count = TRY(stream.read_value<u32>());
    for (u32 i = 0; i < count; ++i) {
        if (auto item = TRY(read_item(realm, stream)))
            list.elements().append(*item);
    }
    return {};
}

GC::Ptr<RequestResponse> deserialize_entry(JS::Realm& realm, Utf16String const& text)
{
    auto bytes = decode_base64(text.to_utf8());
    if (bytes.is_error())
        return {};
    auto item = [&]() -> ErrorOr<GC::Ptr<RequestResponse>> {
        FixedMemoryStream stream { bytes.value().bytes() };
        if (TRY(stream.read_value<u32>()) != ENTRY_FORMAT_VERSION)
            return Error::from_string_literal("Not a cache entry");
        return read_item(realm, stream);
    }();
    if (item.is_error()) {
        dbgln("CacheStorage: a stored cache entry could not be read: {}", item.error());
        return {};
    }
    return item.release_value();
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
