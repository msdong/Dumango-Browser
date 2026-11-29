/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/Utf16String.h>
#include <LibJS/Forward.h>
#include <LibWeb/ServiceWorker/NameToCacheMap.h>

// A cache as the profile keeps it: each request with its method, URL and headers, and each response with its type,
// status, headers, URLs and body, in a compact binary form written out as Base64 text. Responses the page may not read,
// opaque ones and errors, stay in memory only, as do responses whose body has not been read yet.
namespace Web::ServiceWorker {

// A cache the way an earlier version kept it, whole in one entry.
GC::Ref<RequestResponseList> deserialize_cache(JS::Realm&, Utf16String const&);

// A cache's entry lists the entries of its requests and responses, in order, by their ids.
Utf16String serialize_manifest(ReadonlySpan<u64> entry_ids);
Optional<Vector<u64>> deserialize_manifest(Utf16String const&);
Utf16String serialize_entry(RequestResponse const&);
GC::Ptr<RequestResponse> deserialize_entry(JS::Realm&, Utf16String const&);

// What the name of an entry in the storage area says about it.
struct StoredName {
    enum class Kind : u8 {
        WholeCache,
        Manifest,
        Entry,
        Unknown,
    };
    Kind kind;
    Utf16String cache_name;
    Optional<u64> entry_id;
};
Utf16String stored_manifest_name(Utf16String const& cache_name);
Utf16String stored_entry_name(Utf16String const& cache_name, u64 entry_id);
StoredName parse_stored_name(Utf16String const&);

bool can_persist(RequestResponse const&);

}
