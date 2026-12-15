/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/ByteBuffer.h>
#include <AK/ByteString.h>
#include <AK/Error.h>
#include <AK/Time.h>
#include <AK/Vector.h>
#include <LibWebView/Forward.h>

// The records of Mozilla's cert-revocations collection that describe CRLite filters.
namespace WebView::CRLiteRecords {

struct Signature {
    ByteString chain_url;
    ByteString signature;
};

struct Filter {
    ByteString location;
    ByteString hash;
    size_t size { 0 };
};

struct Selection {
    // The newest full filter of the default channel, then the deltas that follow it, in order.
    Vector<Filter> filters;
    UnixDateTime newest;
    u64 collection_timestamp { 0 };
};

WEBVIEW_API ErrorOr<Signature> signature_of(ReadonlyBytes changeset);
WEBVIEW_API ErrorOr<Selection> select(ReadonlyBytes changeset);
WEBVIEW_API bool hash_matches(ReadonlyBytes, StringView hexadecimal_sha256);

}
