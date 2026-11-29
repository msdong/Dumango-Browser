/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/Atomic.h>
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

void farble_pixels(u8* pixels, size_t width, size_t height, size_t pitch, u64 seed)
{
    for (size_t y = 0; y < height; ++y) {
        auto* row = pixels + y * pitch;
        for (size_t x = 0; x < width; ++x) {
            auto noise = mix(seed ^ (static_cast<u64>(y) << 32 | x));
            if ((noise & 31) != 0)
                continue;
            auto* pixel = row + x * 4;
            // NB: Only opaque pixels change, so premultiplied colors stay at most as large as their alpha.
            if (pixel[3] != 255)
                continue;
            pixel[(noise >> 8) % 3] ^= 1;
        }
    }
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
bool web_fingerprinting_is_enabled();
void web_fingerprinting_farble_pixels(u8* pixels, size_t width, size_t height, size_t pitch, u64 seed);

u64 web_fingerprinting_seed_for_current_realm()
{
    return Fingerprinting::seed_for_current_realm().value_or(0);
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
