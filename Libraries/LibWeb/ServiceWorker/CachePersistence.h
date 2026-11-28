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

Utf16String serialize_cache(RequestResponseList const&);
GC::Ref<RequestResponseList> deserialize_cache(JS::Realm&, Utf16String const&);

bool can_persist(RequestResponse const&);

}
