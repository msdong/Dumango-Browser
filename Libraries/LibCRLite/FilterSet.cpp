/*
 * Copyright (c) 2026-present, the Dumango developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <LibCRLite/FilterSet.h>
#include <LibCRLite/RustFFI.h>
#include <LibCore/MappedFile.h>
#include <openssl/evp.h>
#include <string.h>

namespace CRLite {

Array<u8, 32> sha256(ReadonlyBytes bytes)
{
    Array<u8, 32> digest {};
    unsigned int length = 0;
    VERIFY(EVP_Digest(bytes.data(), bytes.size(), digest.data(), &length, EVP_sha256(), nullptr) == 1 && length == 32);
    return digest;
}

ErrorOr<NonnullOwnPtr<FilterSet>> FilterSet::load(StringView directory)
{
    auto manifest = TRY(read_manifest(directory));
    auto set = adopt_own(*new FilterSet);
    set->m_newest = manifest.newest;
    for (auto const& hash : manifest.hashes) {
        auto file = TRY(Core::MappedFile::map(filter_path(directory, hash)));
        auto* filter = FFI::crlite_filter_parse(file->bytes().data(), file->bytes().size());
        if (!filter)
            return Error::from_string_literal("A CRLite filter is damaged");
        set->m_filters.append(filter);
        set->m_files.append(move(file));
    }
    return set;
}

FilterSet::~FilterSet()
{
    for (auto const* filter : m_filters)
        FFI::crlite_filter_free(const_cast<FFI::Filter*>(static_cast<FFI::Filter const*>(filter)));
}

Status FilterSet::check(ReadonlyBytes issuer_spki, ReadonlyBytes serial, ReadonlySpan<Timestamp> timestamps, UnixDateTime now) const
{
    if (m_filters.is_empty() || now - m_newest >= maximum_filter_age)
        return Status::Unknown;

    auto issuer = sha256(issuer_spki);
    auto key = MUST(ByteBuffer::create_uninitialized(32 + serial.size()));
    key.overwrite(0, issuer.data(), 32);
    key.overwrite(32, serial.data(), serial.size());
    auto issuer_serial_hash = sha256(key);

    Vector<FFI::CRLiteTimestamp, 8> ffi_timestamps;
    for (auto const& timestamp : timestamps) {
        FFI::CRLiteTimestamp entry {};
        memcpy(entry.log_id, timestamp.log_id.data(), 32);
        entry.timestamp = timestamp.milliseconds;
        ffi_timestamps.append(entry);
    }
    auto status = FFI::crlite_check(reinterpret_cast<FFI::Filter const* const*>(m_filters.data()), m_filters.size(),
        reinterpret_cast<uint8_t const(*)[32]>(issuer.data()), serial.data(), serial.size(),
        reinterpret_cast<uint8_t const(*)[32]>(issuer_serial_hash.data()), ffi_timestamps.data(), ffi_timestamps.size());
    if (status == FFI::CRLiteStatus::Revoked)
        return Status::Revoked;
    if (status == FFI::CRLiteStatus::Good)
        return Status::Good;
    return Status::Unknown;
}

bool is_valid_filter(ReadonlyBytes bytes)
{
    auto* filter = FFI::crlite_filter_parse(bytes.data(), bytes.size());
    FFI::crlite_filter_free(filter);
    return filter != nullptr;
}

ErrorOr<ByteBuffer> signed_payload(ReadonlyBytes changeset)
{
    size_t length = 0;
    auto* payload = FFI::crlite_signed_payload(changeset.data(), changeset.size(), &length);
    if (!payload)
        return Error::from_string_literal("Not a valid changeset");
    auto result = ByteBuffer::copy(payload, length);
    FFI::crlite_bytes_free(payload, length);
    return result;
}

}
