/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/CharacterTypes.h>
#include <AK/QuickSort.h>
#include <LibWebView/Application.h>
#include <LibWebView/FontService.h>
#include <LibWebView/FontSettings.h>
#include <LibWebView/WebContentClient.h>

namespace WebView {

static constexpr auto STANDARD_FAMILY_KEY = "standardFamily"sv;
static constexpr auto SERIF_FAMILY_KEY = "serifFamily"sv;
static constexpr auto SANS_SERIF_FAMILY_KEY = "sansSerifFamily"sv;
static constexpr auto MONOSPACE_FAMILY_KEY = "monospaceFamily"sv;
static constexpr auto DEFAULT_FONT_SIZE_KEY = "defaultFontSize"sv;
static constexpr auto DEFAULT_MONOSPACE_FONT_SIZE_KEY = "defaultMonospaceFontSize"sv;

// A family name as a font names it: printable and not overly long. Anything else is the platform's default.
static String parse_family(JsonObject const& object, StringView key)
{
    auto family = object.get_string(key);
    if (!family.has_value())
        return {};
    auto trimmed = MUST(family->trim_ascii_whitespace());
    if (trimmed.bytes().size() > 256)
        return {};
    for (auto code_point : trimmed.code_points()) {
        if (is_ascii_control(code_point))
            return {};
    }
    return trimmed;
}

static int parse_size(JsonObject const& object, StringView key, int fallback)
{
    auto size = object.get_integer<int>(key);
    if (!size.has_value())
        return fallback;
    return clamp(*size, FontSettings::minimum_size, FontSettings::maximum_size);
}

FontSettings FontSettings::parse(JsonValue const& value)
{
    FontSettings settings;
    if (!value.is_object())
        return settings;
    auto const& object = value.as_object();
    settings.standard_family = parse_family(object, STANDARD_FAMILY_KEY);
    settings.serif_family = parse_family(object, SERIF_FAMILY_KEY);
    settings.sans_serif_family = parse_family(object, SANS_SERIF_FAMILY_KEY);
    settings.monospace_family = parse_family(object, MONOSPACE_FAMILY_KEY);
    settings.default_font_size = parse_size(object, DEFAULT_FONT_SIZE_KEY, settings.default_font_size);
    settings.default_monospace_font_size = parse_size(object, DEFAULT_MONOSPACE_FONT_SIZE_KEY, settings.default_monospace_font_size);
    return settings;
}

JsonObject FontSettings::serialize() const
{
    JsonObject object;
    object.set(STANDARD_FAMILY_KEY, standard_family);
    object.set(SERIF_FAMILY_KEY, serif_family);
    object.set(SANS_SERIF_FAMILY_KEY, sans_serif_family);
    object.set(MONOSPACE_FAMILY_KEY, monospace_family);
    object.set(DEFAULT_FONT_SIZE_KEY, default_font_size);
    object.set(DEFAULT_MONOSPACE_FONT_SIZE_KEY, default_monospace_font_size);
    return object;
}

void send_font_settings(WebContentClient& client, FontSettings const& settings)
{
    client.async_set_font_preferences(settings.standard_family, settings.serif_family, settings.sans_serif_family, settings.monospace_family, settings.default_font_size, settings.default_monospace_font_size);
}

void send_font_settings_to_all_page_processes(FontSettings const& settings)
{
    WebContentClient::for_each_client([&](WebContentClient& client) {
        send_font_settings(client, settings);
        return IterationDecision::Continue;
    });
}

Vector<String> installed_font_families()
{
    auto families = Application::font_service().family_names();
    quick_sort(families, [](String const& a, String const& b) {
        return a.to_casefold().release_value_but_fixme_should_propagate_errors() < b.to_casefold().release_value_but_fixme_should_propagate_errors();
    });
    return families;
}

}
