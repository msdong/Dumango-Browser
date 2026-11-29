/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/ByteBuffer.h>
#include <AK/Function.h>
#include <AK/JsonArray.h>
#include <AK/JsonObject.h>
#include <AK/Optional.h>
#include <AK/String.h>
#include <LibURL/URL.h>
#include <LibWebView/Export.h>

// What the new tab page shows from the web: the logos of the user's favorites, fetched afresh from their sites, and the
// weather of the place the user chose, from Open-Meteo, which needs no account and keeps no profile of its users. Every
// request goes without cookies, and only for what the user put on the page.
namespace WebView::NewTabServices {

// The icon a page names that shows best on a large tile: an Apple touch icon, then the largest icon, an SVG counting as
// large; none if the page names none.
WEBVIEW_API Optional<URL::URL> best_icon_url(StringView html, URL::URL const& page_url);

WEBVIEW_API void fetch_site_icon(URL::URL const& site, Function<void(Optional<String> data_url)>);
WEBVIEW_API void search_places(String const& query, Function<void(JsonArray)>);
// The weather of a place is fetched once for all new tabs that ask at the same time, and kept for a few minutes, unless
// the user asks for it anew.
enum class WeatherFreshness : u8 {
    MayBeCached,
    Fetch,
};
WEBVIEW_API void fetch_weather(double latitude, double longitude, WeatherFreshness, Function<void(Optional<JsonObject>)>);

}
