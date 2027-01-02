/*
 * Copyright (c) 2027-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/StdLibExtras.h>
#include <LibGfx/Rect.h>
#include <LibWebView/ImageCursorPolicy.h>

namespace WebView {

static constexpr int maximum_image_cursor_size = 128;
static constexpr int maximum_size_outside_of_page = 32;

Gfx::IntPoint image_cursor_hotspot_within(Gfx::IntSize image_size, Gfx::IntPoint hotspot)
{
    return {
        clamp(hotspot.x(), 0, max(image_size.width() - 1, 0)),
        clamp(hotspot.y(), 0, max(image_size.height() - 1, 0)),
    };
}

bool may_show_image_cursor(Gfx::IntSize image_size, Gfx::IntPoint hotspot, Gfx::IntPoint pointer_position, Gfx::IntSize view_size)
{
    if (image_size.is_empty())
        return false;
    if (image_size.width() > maximum_image_cursor_size || image_size.height() > maximum_image_cursor_size)
        return false;
    if (image_size.width() <= maximum_size_outside_of_page && image_size.height() <= maximum_size_outside_of_page)
        return true;

    auto top_left = pointer_position - image_cursor_hotspot_within(image_size, hotspot);
    return Gfx::IntRect { {}, view_size }.contains(Gfx::IntRect { top_left, image_size });
}

}
