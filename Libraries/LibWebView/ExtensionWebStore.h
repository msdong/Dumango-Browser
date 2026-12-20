/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/ByteBuffer.h>
#include <AK/Error.h>
#include <AK/Function.h>
#include <AK/Optional.h>
#include <AK/String.h>
#include <AK/Vector.h>
#include <LibURL/URL.h>
#include <LibWebView/Export.h>

namespace WebView {

// The id of the extension a Chrome Web Store link, such as https://chromewebstore.google.com/detail/name/<id>, or a
// bare id names, or nothing.
WEBVIEW_API Optional<String> web_store_id_from_text(StringView);
// The id of the extension whose page in the Chrome Web Store a URL is, or nothing.
WEBVIEW_API Optional<String> web_store_id_of_page(URL::URL const&);
// The extension's page in the Chrome Web Store.
WEBVIEW_API String web_store_page_url(StringView id);

// Compares extension versions as Chrome does: up to four numbers separated by dots, missing ones counting as 0.
// Gives nothing for a version that is none.
WEBVIEW_API Optional<int> compare_extension_versions(StringView, StringView);

// https://chromium.googlesource.com/chromium/src/+/main/docs/updater/protocol_3_1.md: the store's answer to the update
// check of one extension, as its legacy gupdate XML form gives it.
struct WebStoreUpdate {
    String version;
    URL::URL codebase;
    ByteBuffer sha256;
    u64 size { 0 };
};
WEBVIEW_API URL::URL web_store_update_check_url(StringView id, Optional<StringView> installed_version);
// Nothing when the store has no newer version; an error when the answer is not one the browser understands.
WEBVIEW_API ErrorOr<Optional<WebStoreUpdate>> parse_web_store_update_response(StringView xml, StringView id);

// Downloads the newest version of an extension from the Chrome Web Store, if it is newer than the installed one, and
// checks that the file is the one the store announced. The caller checks the store's signature as it installs it.
struct WebStoreDownload {
    String version;
    ByteBuffer crx;
};
WEBVIEW_API void download_from_web_store(String id, Optional<String> installed_version, Function<void(ErrorOr<Optional<WebStoreDownload>>)> on_complete);

}
