/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/String.h>
#include <AK/StringView.h>
#include <LibWebView/Forward.h>

namespace WebView {

// The article of the reader view comes from the website's process, which a compromised one fills as it likes. The
// browser writes it anew from a short list of elements before it shows or keeps it: links to other pages and pictures
// from the web keep their address, a picture its description, and every other attribute, element that could run or load
// something, and comment goes. Text stays as it is.
WEBVIEW_API String sanitize_reader_html(StringView);

}
