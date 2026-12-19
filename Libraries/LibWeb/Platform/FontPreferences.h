/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/FlyString.h>
#include <AK/Optional.h>
#include <AK/StdLibExtras.h>
#include <LibWeb/Export.h>
#include <LibWebCommon/PixelUnits.h>

namespace Web::Platform {

// The fonts and font sizes the user chose for web pages, as in the font settings of Chrome and Firefox. A family left
// unset is the platform's default for its generic family.
struct FontPreferences {
    // The text of pages that name no font of their own: the initial family, serif, where no serif family is chosen.
    Optional<FlyString> standard_family;
    Optional<FlyString> serif_family;
    Optional<FlyString> sans_serif_family;
    Optional<FlyString> monospace_family;
    // The size of medium, and of medium where an element's font-family is just monospace.
    int default_font_size { 16 };
    int default_monospace_font_size { 13 };

    static constexpr int minimum_size = 6;
    static constexpr int maximum_size = 72;
    static int clamped_size(int size) { return clamp(size, minimum_size, maximum_size); }

    bool operator==(FontPreferences const&) const = default;
};

// The preferences of this process. The sizes are read wherever styles are computed, so they are kept atomically; the
// families are kept by the FontPlugin, which resolves generic families.
WEB_API CSSPixels default_font_size();
WEB_API CSSPixels default_monospace_font_size();
WEB_API void set_font_sizes(int default_font_size, int default_monospace_font_size);

}
