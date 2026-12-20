/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/ByteBuffer.h>
#include <AK/Function.h>
#include <AK/Optional.h>
#include <AK/Span.h>
#include <AK/StringView.h>
#include <AK/Time.h>
#include <LibURL/URL.h>
#include <LibWebView/Forward.h>

namespace WebView {

// Fetches a resource for the browser itself, such as a web app's manifest and icon: without cookies or credentials,
// no larger than the given size, and only with a 200 answer. Gives nothing when that fails.
struct BrowserFetchHeader {
    StringView name;
    StringView value;
};
WEBVIEW_API void fetch_for_browser(URL::URL const&, size_t maximum_size, Function<void(Optional<ByteBuffer>)> on_complete, ReadonlySpan<BrowserFetchHeader> extra_headers = {}, AK::Duration timeout = AK::Duration::from_seconds(30));

}
