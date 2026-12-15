/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/CharacterTypes.h>
#include <AK/JsonArray.h>
#include <AK/JsonObject.h>
#include <AK/JsonValue.h>
#include <AK/StringBuilder.h>
#include <LibCRLite/FilterSet.h>
#include <LibCRLite/Manifest.h>
#include <LibWebView/CRLiteRecords.h>

namespace WebView::CRLiteRecords {

static constexpr size_t maximum_filter_size = 32 * MiB;
static constexpr size_t maximum_deltas = 256;

static ErrorOr<JsonObject> parse(ReadonlyBytes changeset)
{
    auto json = TRY(JsonValue::from_string(StringView { changeset }));
    if (!json.is_object())
        return Error::from_string_literal("The changeset is not an object");
    return json.as_object();
}

ErrorOr<Signature> signature_of(ReadonlyBytes changeset)
{
    auto object = TRY(parse(changeset));
    auto metadata = object.get_object("metadata"sv);
    auto signatures = metadata.has_value() ? metadata->get_array("signatures"sv) : Optional<JsonArray const&> {};
    if (!signatures.has_value() || signatures->is_empty() || !signatures->at(0).is_object())
        return Error::from_string_literal("The changeset carries no signature");
    auto const& signature = signatures->at(0).as_object();
    auto chain_url = signature.get_string("x5u"sv);
    auto value = signature.get_string("signature"sv);
    if (!chain_url.has_value() || !value.has_value())
        return Error::from_string_literal("The signature is incomplete");
    return Signature { chain_url->to_byte_string(), value->to_byte_string() };
}

static bool is_safe_location(StringView location)
{
    return !location.is_empty() && !location.starts_with('/') && !location.contains(".."sv)
        && all_of(location, [](char c) { return is_ascii_alphanumeric(c) || c == '/' || c == '-' || c == '_' || c == '.'; });
}

struct Record {
    ByteString id;
    ByteString parent;
    bool incremental { false };
    i64 effective { 0 };
    Filter filter;
};

static Optional<Record> record_of(JsonValue const& value)
{
    if (!value.is_object())
        return {};
    auto const& object = value.as_object();
    if (object.get_string("channel"sv) != "default"sv)
        return {};
    auto id = object.get_string("id"sv);
    auto attachment = object.get_object("attachment"sv);
    auto effective = object.get_integer<i64>("effectiveTimestamp"sv);
    if (!id.has_value() || !attachment.has_value() || !effective.has_value())
        return {};
    auto location = attachment->get_string("location"sv);
    auto hash = attachment->get_string("hash"sv);
    auto size = attachment->get_u64("size"sv);
    if (!location.has_value() || !hash.has_value() || !size.has_value() || !is_safe_location(*location)
        || !CRLite::is_valid_hash(*hash) || *size == 0 || *size > maximum_filter_size)
        return {};
    auto parent = object.get_string("parent"sv);
    return Record {
        id->to_byte_string(),
        parent.has_value() ? parent->to_byte_string() : ByteString {},
        object.get_bool("incremental"sv).value_or(false),
        *effective,
        { location->to_byte_string(), hash->to_byte_string(), static_cast<size_t>(*size) },
    };
}

ErrorOr<Selection> select(ReadonlyBytes changeset)
{
    auto object = TRY(parse(changeset));
    auto timestamp = object.get_u64("timestamp"sv);
    auto changes = object.get_array("changes"sv);
    if (!timestamp.has_value() || !changes.has_value())
        return Error::from_string_literal("The changeset lacks its records");

    Vector<Record> records;
    changes->for_each([&](JsonValue const& value) {
        if (auto record = record_of(value); record.has_value())
            records.append(record.release_value());
    });
    Optional<Record const&> full;
    for (auto const& record : records) {
        if (!record.incremental && (!full.has_value() || record.effective > full->effective))
            full = record;
    }
    if (!full.has_value())
        return Error::from_string_literal("The changeset has no full filter");

    Selection selection { { full->filter }, UnixDateTime::from_milliseconds_since_epoch(full->effective), *timestamp };
    auto current = full->id;
    for (size_t i = 0; i < maximum_deltas; ++i) {
        auto next = records.find_if([&](Record const& record) { return record.incremental && record.parent == current; });
        if (next.is_end())
            break;
        selection.filters.append(next->filter);
        selection.newest = max(selection.newest, UnixDateTime::from_milliseconds_since_epoch(next->effective));
        current = next->id;
    }
    return selection;
}

bool hash_matches(ReadonlyBytes bytes, StringView hexadecimal_sha256)
{
    auto digest = CRLite::sha256(bytes);
    StringBuilder builder;
    for (auto byte : digest)
        builder.appendff("{:02x}", byte);
    return builder.string_view() == hexadecimal_sha256;
}

}
