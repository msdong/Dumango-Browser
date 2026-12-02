/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/ByteString.h>
#include <AK/JsonValue.h>
#include <AK/Optional.h>
#include <AK/Span.h>
#include <AK/String.h>
#include <AK/Vector.h>
#include <LibURL/URL.h>
#include <LibWebView/Export.h>

namespace WebView {

class Settings;
struct SearchEngine;

// Whether the URL is a page of a search engine, built in or one of the given ones: its host is the engine's, with or
// without "www.". Such a page is never taken for a bank, even when the search was for one.
WEBVIEW_API bool is_search_engine_page(URL::URL const&, ReadonlySpan<SearchEngine> more_engines = {});
// Whether a saved banking site, a registrable domain or an origin, names a search engine.
WEBVIEW_API bool is_search_engine_site_entry(StringView site);

// Whether the URL, HTTP or HTTPS, belongs to one of the sites: an entry that is an origin matches its host exactly, and
// any other entry is a registrable domain the URL's own registrable domain must equal, so that a look-alike such as
// bank-login.example never counts.
WEBVIEW_API bool url_belongs_to_banking_sites(URL::URL const&, ReadonlySpan<String> sites);

// The sites of well-known banks, savings banks, brokers and payment services the browser ships with.
WEBVIEW_API Vector<String> parse_banking_sites(JsonValue const&);
// Patterns of registrable domains, such as sparkasse-*.de, that catch the hundreds of regional savings and cooperative
// banks. A match only says the site looks like a bank: a look-alike can match too.
WEBVIEW_API Vector<String> parse_banking_site_patterns(JsonValue const&);
WEBVIEW_API bool url_matches_banking_site_patterns(URL::URL const&, ReadonlySpan<String> patterns);
WEBVIEW_API Vector<String> const& known_banking_site_patterns();
// Whether the URL is a site of the shipped list or of the user's own banks, not only one that looks like a bank.
WEBVIEW_API bool is_known_banking_site(URL::URL const&, Optional<ByteString> const& banking_settings_path);
WEBVIEW_API Vector<String> const& known_banking_sites();

// Whether a normal window points the user to the banking window for the URL: it is the site of a well-known bank or of
// one the user saved in the banking window, whose settings file is given, the user did not turn the hint off, and did not
// dismiss it for the site.
WEBVIEW_API bool suggests_banking_window_for(URL::URL const&, Settings const&, Optional<ByteString> const& banking_settings_path);

}
