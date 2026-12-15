/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/ByteBuffer.h>
#include <AK/Function.h>
#include <AK/Optional.h>
#include <AK/StringView.h>

namespace WebView {

// Fetches a URL for the browser itself, without cookies or cache, and calls back with the body of a 200 response no
// larger than the given size. A user agent may replace the browser's, for servers that refuse the browser's own.
void fetch_in_background(StringView url, size_t maximum_size, Function<void(Optional<ByteBuffer>)> callback, Optional<StringView> user_agent = {});

}
