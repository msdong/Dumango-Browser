/*
 * Copyright (c) 2026-present, the Dumango developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/ByteString.h>
#include <AK/Error.h>
#include <AK/Time.h>
#include <AK/Vector.h>
#include <LibCRLite/Export.h>

// The list of the CRLite filters a profile holds: a full filter and the deltas made since, each in a file named after
// its SHA-256 hash. The browser writes the list once it checked Mozilla's signature of the filters; the network service
// reads it when it starts.
namespace CRLite {

// Firefox no longer counts on filters once the newest is ten days old: a revocation since then would be missing.
static constexpr auto maximum_filter_age = AK::Duration::from_seconds(10 * 24 * 60 * 60);

struct Manifest {
    // When Mozilla made the newest filter.
    UnixDateTime newest;
    // The signed timestamp of the collection the filters came from, so that an older one never replaces them.
    u64 collection_timestamp { 0 };
    // The SHA-256 hashes of the filter files, in hexadecimal; the full filter first.
    Vector<ByteString> hashes;

    bool is_fresh(UnixDateTime now = UnixDateTime::now()) const { return !hashes.is_empty() && now - newest < maximum_filter_age; }
};

CRLITE_API ByteString filter_path(StringView directory, StringView hash);
CRLITE_API bool is_valid_hash(StringView);
CRLITE_API ErrorOr<Manifest> read_manifest(StringView directory);
CRLITE_API ErrorOr<void> write_manifest(StringView directory, Manifest const&);

}
