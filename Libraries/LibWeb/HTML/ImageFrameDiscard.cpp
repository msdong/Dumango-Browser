/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <LibWeb/DOM/Document.h>
#include <LibWeb/HTML/BitmapDecodedImageData.h>
#include <LibWeb/HTML/ImageFrameDiscard.h>
#include <LibWeb/HTML/LocalNavigable.h>
#include <LibWeb/Page/Page.h>

namespace Web::HTML::ImageFrameDiscard {

// NB: A frame goes at four viewports from the viewport and comes back at three, so that an image that lingers near
//     that distance is not decoded over and over.
static constexpr int viewports_beyond_which_frames_may_go = 4;
// NB: Recordings of a page hold what lies within two viewports of a small viewport this tall, see RecordedWindow.
static constexpr int smallest_viewport_extent = 500;

bool document_lets_frames_go(DOM::Document const& document)
{
    auto navigable = document.navigable();
    if (!navigable || !navigable->is_top_level_traversable() || !document.is_fully_active())
        return false;
    if (document.page().is_laid_out_for_printing())
        return false;
    if (!document.layout_is_up_to_date()) {
        BitmapDecodedImageData::discard_idle_frames_once_laid_out();
        return false;
    }
    return true;
}

bool is_far_from_the_viewport(DOM::Document const& document, CSSPixelRect const& rect)
{
    if (rect.is_empty())
        return false;
    auto viewport = document.viewport_rect();
    auto horizontal_margin = max(viewport.width(), CSSPixels(smallest_viewport_extent)) * viewports_beyond_which_frames_may_go;
    auto vertical_margin = max(viewport.height(), CSSPixels(smallest_viewport_extent)) * viewports_beyond_which_frames_may_go;
    return rect.bottom() < -vertical_margin
        || rect.top() > viewport.height() + vertical_margin
        || rect.right() < -horizontal_margin
        || rect.left() > viewport.width() + horizontal_margin;
}

bool is_in_view(DOM::Document const& document, CSSPixelRect const& rect)
{
    auto viewport = document.viewport_rect();
    return rect.bottom() >= 0 && rect.top() <= viewport.height() && rect.right() >= 0 && rect.left() <= viewport.width();
}

}
