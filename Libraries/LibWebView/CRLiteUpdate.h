/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/ByteString.h>
#include <AK/Optional.h>
#include <LibWebView/Forward.h>

// Keeps Mozilla's CRLite revocation filters in the profile current, as Firefox fetches them from Remote Settings: the
// list of filters carries Mozilla's signature, and each filter the hash the list names. A full filter is about 7 MB and
// comes every few days; the deltas between, a few hundred kilobytes, several times a day.
namespace WebView::CRLiteUpdate {

WEBVIEW_API ByteString directory_in_profile(StringView profile_data_directory);

// The directory the network service reads the filters from, if the profile holds fresh ones.
WEBVIEW_API Optional<ByteString> current_filters(StringView profile_data_directory);

// Fetches what changed, unless the filters were checked in the last hours.
WEBVIEW_API void update(StringView profile_data_directory);

}
