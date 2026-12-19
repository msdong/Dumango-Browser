/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/JsonObject.h>
#include <AK/JsonValue.h>
#include <AK/String.h>
#include <AK/Vector.h>
#include <LibWebView/Export.h>
#include <LibWebView/Forward.h>

namespace WebView {

// The fonts and font sizes for web pages, as in the font settings of Brave and Chrome. An empty family is the
// platform's default: Times New Roman, Arial and Consolas on Windows, the fonts fontconfig gives for them on Linux.
struct WEBVIEW_API FontSettings {
    String standard_family;
    String serif_family;
    String sans_serif_family;
    String monospace_family;
    int default_font_size { 16 };
    int default_monospace_font_size { 13 };

    static constexpr int minimum_size = 9;
    static constexpr int maximum_size = 72;

    static FontSettings parse(JsonValue const&);
    JsonObject serialize() const;

    bool operator==(FontSettings const&) const = default;
};

// Hands the font settings to a page process, which applies them to the pages it hosts.
WEBVIEW_API void send_font_settings(WebContentClient&, FontSettings const&);
WEBVIEW_API void send_font_settings_to_all_page_processes(FontSettings const&);

// The families of the installed fonts, sorted, for the settings to offer.
WEBVIEW_API Vector<String> installed_font_families();

}
