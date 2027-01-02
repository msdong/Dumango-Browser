/*
 * Copyright (c) 2027-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <LibGfx/Point.h>
#include <LibGfx/Size.h>
#include <LibWebView/Export.h>

namespace WebView {

// A page picks the image of the pointer, and the system draws it over everything on the screen. An image larger than an
// ordinary pointer could cover the address bar or a prompt of the browser with something that looks like them, so, as in
// other browsers, such an image is shown only while all of it lies within the page, and a huge one never. All sizes and
// positions are in logical pixels, and the pointer's position is relative to the view.
WEBVIEW_API bool may_show_image_cursor(Gfx::IntSize image_size, Gfx::IntPoint hotspot, Gfx::IntPoint pointer_position, Gfx::IntSize view_size);

// The nearest point of the image to a hotspot a page gave. One outside the image would draw it away from the pointer.
WEBVIEW_API Gfx::IntPoint image_cursor_hotspot_within(Gfx::IntSize image_size, Gfx::IntPoint hotspot);

}
