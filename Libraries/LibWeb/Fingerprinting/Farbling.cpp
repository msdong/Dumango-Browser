/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/Atomic.h>
#include <AK/Vector.h>
#include <LibURL/Site.h>
#include <LibWeb/Fingerprinting/Farbling.h>
#include <LibWeb/HTML/Scripting/Environments.h>

namespace Web::Fingerprinting {

static Atomic<u64> s_session_key { 0 };

void set_session_key(u64 key)
{
    s_session_key.store(key);
}

bool is_enabled()
{
    return s_session_key.load() != 0;
}

static u64 mix(u64 value)
{
    // SplitMix64.
    value += 0x9e3779b97f4a7c15ULL;
    value = (value ^ (value >> 30)) * 0xbf58476d1ce4e5b9ULL;
    value = (value ^ (value >> 27)) * 0x94d049bb133111ebULL;
    return value ^ (value >> 31);
}

Optional<u64> seed_for(HTML::EnvironmentSettingsObject const& settings)
{
    auto key = s_session_key.load();
    if (key == 0)
        return {};
    auto const& origin = settings.top_level_origin.has_value() ? *settings.top_level_origin : settings.origin();
    auto site = URL::Site::serialize_for_partitioning(origin).value_or({}).to_utf8();
    u64 seed = mix(key);
    for (auto byte : site.bytes())
        seed = mix(seed ^ byte);
    return seed == 0 ? 1 : seed;
}

Optional<u64> seed_for_current_realm()
{
    if (!is_enabled())
        return {};
    return seed_for(HTML::current_settings_object());
}

// The pixels that farbling may change depend only on the seed and their position, so the positions (and the component
// each changes) are found once for a size and seed and reused for every readback of it.
// OPTIMIZATION: A page that reads a canvas of the same size every frame otherwise hashes each of its pixels each time.
struct FarbledPositions {
    u64 seed { 0 };
    size_t width { 0 };
    size_t height { 0 };
    // Each is the pixel's index in its row and column, and the component to change, packed as x | y << 24 | c << 48.
    Vector<u64> positions;
};

static constexpr size_t max_pixels_of_remembered_positions = 4 * 1024 * 1024;

static void find_farbled_positions(FarbledPositions& found, size_t width, size_t height, u64 seed)
{
    found.seed = seed;
    found.width = width;
    found.height = height;
    found.positions.clear_with_capacity();
    for (size_t y = 0; y < height; ++y) {
        for (size_t x = 0; x < width; ++x) {
            auto noise = mix(seed ^ (static_cast<u64>(y) << 32 | x));
            if ((noise & 31) == 0)
                found.positions.append(static_cast<u64>(x) | static_cast<u64>(y) << 24 | ((noise >> 8) % 3) << 48);
        }
    }
}

void farble_pixels(u8* pixels, size_t width, size_t height, size_t pitch, u64 seed)
{
    // NB: Only opaque pixels change, so premultiplied colors stay at most as large as their alpha.
    auto farble = [&](size_t x, size_t y, size_t component) {
        auto* pixel = pixels + y * pitch + x * 4;
        if (pixel[3] == 255)
            pixel[component] ^= 1;
    };

    if (width * height <= max_pixels_of_remembered_positions && width < (1u << 24) && height < (1u << 24)) {
        thread_local FarbledPositions found;
        if (found.seed != seed || found.width != width || found.height != height)
            find_farbled_positions(found, width, height, seed);
        for (auto position : found.positions)
            farble(position & 0xffffff, (position >> 24) & 0xffffff, position >> 48);
        return;
    }

    for (size_t y = 0; y < height; ++y) {
        for (size_t x = 0; x < width; ++x) {
            auto noise = mix(seed ^ (static_cast<u64>(y) << 32 | x));
            if ((noise & 31) == 0)
                farble(x, y, (noise >> 8) % 3);
        }
    }
}

// Fonts of Windows, macOS and the common Linux distributions, which say little about a user.
static constexpr StringView common_font_families[] = {
    "Arial"sv, "Arial Black"sv, "Arial Narrow"sv, "Calibri"sv, "Cambria"sv, "Candara"sv, "Comic Sans MS"sv, "Consolas"sv,
    "Constantia"sv, "Corbel"sv, "Courier"sv, "Courier New"sv, "Franklin Gothic Medium"sv, "Garamond"sv, "Georgia"sv,
    "Helvetica"sv, "Helvetica Neue"sv, "Impact"sv, "Lucida Console"sv, "Lucida Grande"sv, "Lucida Sans Unicode"sv,
    "Menlo"sv, "Monaco"sv, "Palatino"sv, "Palatino Linotype"sv, "Segoe UI"sv, "Segoe UI Emoji"sv, "Segoe UI Symbol"sv,
    "Symbol"sv, "Tahoma"sv, "Times"sv, "Times New Roman"sv, "Trebuchet MS"sv, "Verdana"sv, "Webdings"sv, "Wingdings"sv,
    "Apple Color Emoji"sv, "San Francisco"sv, "SF Pro"sv, "SF Pro Text"sv, "SF Mono"sv,
    "DejaVu Sans"sv, "DejaVu Sans Mono"sv, "DejaVu Serif"sv, "Liberation Sans"sv, "Liberation Serif"sv,
    "Liberation Mono"sv, "Noto Sans"sv, "Noto Serif"sv, "Noto Sans Mono"sv, "Noto Color Emoji"sv, "Cantarell"sv,
    "Ubuntu"sv, "Ubuntu Mono"sv, "Roboto"sv, "Open Sans"sv, "Droid Sans"sv, "Droid Sans Mono"sv, "FreeSans"sv,
    "FreeSerif"sv, "FreeMono"sv, "Nimbus Sans"sv, "Nimbus Roman"sv, "Nimbus Mono PS"sv, "Adwaita Sans"sv,
    "Adwaita Mono"sv, "Inter"sv,
};

// Families named after scripts that a system brings for its languages, such as the CJK fonts of Noto.
static constexpr StringView common_font_family_prefixes[] = {
    "Noto Sans "sv,
    "Noto Serif "sv,
};

bool exposes_system_font_family(StringView family)
{
    if (!is_enabled())
        return true;
    for (auto common : common_font_families) {
        if (family.equals_ignoring_ascii_case(common))
            return true;
    }
    for (auto prefix : common_font_family_prefixes) {
        if (family.starts_with(prefix, CaseSensitivity::CaseInsensitive))
            return true;
    }
    return false;
}

u32 hardware_concurrency(u32 logical_processors)
{
    if (!is_enabled() || logical_processors < 2)
        return logical_processors;
    if (logical_processors >= 8)
        return 8;
    if (logical_processors >= 4)
        return 4;
    return 2;
}

}

using namespace Web;

extern "C" {

u64 web_fingerprinting_seed_for_current_realm();
u64 web_fingerprinting_seed_for_realm(void* realm);
bool web_fingerprinting_is_enabled();
void web_fingerprinting_farble_pixels(u8* pixels, size_t width, size_t height, size_t pitch, u64 seed);

u64 web_fingerprinting_seed_for_current_realm()
{
    return Fingerprinting::seed_for_current_realm().value_or(0);
}

u64 web_fingerprinting_seed_for_realm(void* realm)
{
    if (!Fingerprinting::is_enabled() || !realm)
        return 0;
    return Fingerprinting::seed_for(HTML::principal_realm_settings_object(*static_cast<JS::Realm*>(realm))).value_or(0);
}

bool web_fingerprinting_is_enabled()
{
    return Fingerprinting::is_enabled();
}

void web_fingerprinting_farble_pixels(u8* pixels, size_t width, size_t height, size_t pitch, u64 seed)
{
    Fingerprinting::farble_pixels(pixels, width, height, pitch, seed);
}

}
