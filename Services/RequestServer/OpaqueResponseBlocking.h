/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/ByteString.h>
#include <AK/Optional.h>
#include <AK/Span.h>
#include <AK/StringView.h>
#include <LibHTTP/Header.h>
#include <LibURL/Origin.h>

namespace RequestServer::OpaqueResponseBlocking {

// https://github.com/whatwg/fetch/pull/1442 (opaque-response blocking, ORB)
// RequestServer applies ORB to every response that a renderer receives from a site it does not host and that CORS does
// not let that renderer read. The renderer would make such a response opaque itself, but one that is compromised
// would not, so the network process keeps the body of a protected response (HTML, JSON, XML, PDF, ...) from it.

// The response is readable by a client of the given origin through CORS: `Access-Control-Allow-Origin` names the origin,
// or is `*` for a request without credentials.
bool is_readable_through_cors(ReadonlySpan<HTTP::Header> response_headers, Optional<URL::Origin> const& request_origin, bool request_includes_credentials);

// `Cross-Origin-Resource-Policy` of the response forbids that a client of another site embeds it. ORB runs only for
// responses from sites the client does not host, so both `same-site` and `same-origin` forbid it.
// https://fetch.spec.whatwg.org/#cross-origin-resource-policy-internal-check
bool is_blocked_by_cross_origin_resource_policy(ReadonlySpan<HTTP::Header> response_headers);

enum class Verdict {
    Allow,
    Block,
    // The client gets the status and the header fields, but no body: a redirect, which the client follows itself.
    AllowHeadersOnly,
    // The decision needs the first bytes of the body.
    NeedsBody,
};

struct ResponseInfo {
    u32 status { 0 };
    ReadonlySpan<HTTP::Header> headers;
    // The request asked for a range of a resource whose earlier response turned out to be audio or video.
    bool is_subsequent_media_request { false };
};

// The steps of the ORB algorithm that need nothing but the status and the header fields.
Verdict decide_from_headers(ResponseInfo const&);

enum class SniffResult {
    Allow,
    AllowAsMedia,
    Block,
};

// The steps that look at the first bytes of the body: at least sniff_length bytes, or the whole body if it is shorter.
static constexpr size_t sniff_length = 1024;
SniffResult decide_from_body(ResponseInfo const&, ReadonlyBytes first_bytes);

// The same decision from fewer bytes, if they settle it already: every image and media signature fits in the first
// early_sniff_length bytes, so only the sniffing for data (JSON, HTML, XML) needs more. Returns nothing otherwise.
static constexpr size_t early_sniff_length = 16;
Optional<SniffResult> decide_from_first_bytes(ResponseInfo const&, ReadonlyBytes first_bytes);

// Exposed for tests.
Optional<ByteString> mime_type_essence(ReadonlySpan<HTTP::Header>);
bool is_image(ReadonlyBytes);
bool is_audio_or_video(ReadonlyBytes);

}
