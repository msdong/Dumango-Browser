/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/Optional.h>
#include <AK/Types.h>
#include <LibWeb/Export.h>
#include <LibWeb/Forward.h>

// Fingerprinting protection as Brave has it: what a page reads back from a canvas carries faint noise, the same for
// every page of a site during a browser session and different for every other site and session, so the readback
// cannot follow the user from site to site. The noise flips the lowest bit of a few opaque pixels, which nobody sees.
namespace Web::Fingerprinting {

// Zero turns the protection off.
WEB_API void set_session_key(u64);
WEB_API bool is_enabled();

// The noise for what a page of the settings' top-level site reads, if the protection is on.
WEB_API Optional<u64> seed_for(HTML::EnvironmentSettingsObject const&);
WEB_API Optional<u64> seed_for_current_realm();

// Adds the noise to RGBA or BGRA pixels with 8 bits per channel and alpha last.
WEB_API void farble_pixels(u8* pixels, size_t width, size_t height, size_t pitch, u64 seed);

// The number of logical processors a page sees: the real one, rounded down to 2, 4 or 8 while the protection is on.
WEB_API u32 hardware_concurrency(u32 logical_processors);

// Whether a page may use a font of the system by its family name: with the protection, only fonts that come with
// most systems, so that a page cannot tell from the fonts it finds which ones the user installed.
WEB_API bool exposes_system_font_family(StringView family);

}
