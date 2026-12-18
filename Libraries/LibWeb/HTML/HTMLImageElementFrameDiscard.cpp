/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <LibWeb/DOM/Document.h>
#include <LibWeb/HTML/BitmapDecodedImageData.h>
#include <LibWeb/HTML/DecodedImageData.h>
#include <LibWeb/HTML/HTMLImageElement.h>
#include <LibWeb/HTML/LocalNavigable.h>
#include <LibWeb/Page/Page.h>
#include <LibWeb/Painting/PaintFacts.h>

// Like Firefox and Chrome, the browser lets go of the decoded pixels of images scrolled far away from the viewport and
// decodes them again before they come back into view, so that a page one scrolls through for long, such as an endless
// feed, does not keep every image it ever showed decoded.
//
// BitmapDecodedImageData discards the frames of images that were not painted for a while once their frames take more
// than its budget. It asks the elements that paint an image whether its frame may go: an img may let it go when it is
// farther than four viewports from what the viewport shows. The element then paints the image without a frame, which
// nothing sees that far away, and its document watches it with an intersection observer that reaches three viewports
// beyond the viewport. Once the image comes that near, its frame is decoded again without the page waiting for it,
// or at once if it is in view already.

namespace Web::HTML {

// NB: A frame goes at four viewports from the viewport and comes back at three, so that an image that lingers near
//     that distance is not decoded over and over.
static constexpr int viewports_beyond_which_frames_may_go = 4;
// NB: Recordings of a page hold what lies within two viewports of a small viewport this tall, see RecordedWindow.
static constexpr int smallest_viewport_extent = 500;

bool HTMLImageElement::decoded_image_data_frame_may_be_discarded_while_rendered() const
{
    auto const& document = this->document();
    // NB: Only images of a page itself go, not those of its frames, whose viewports lie elsewhere, and none while the
    //     page is printed, which paints the whole of it.
    auto navigable = document.navigable();
    if (!navigable || !navigable->is_top_level_traversable() || !document.is_fully_active())
        return false;
    if (document.page().is_laid_out_for_printing())
        return false;
    if (!document.layout_is_up_to_date()) {
        BitmapDecodedImageData::discard_idle_frames_once_laid_out();
        return false;
    }

    auto rect = bounding_client_rect_assuming_layout_clean();
    if (rect.is_empty())
        return false;
    auto viewport = document.viewport_rect();
    auto horizontal_margin = max(viewport.width(), CSSPixels(smallest_viewport_extent)) * viewports_beyond_which_frames_may_go;
    auto vertical_margin = max(viewport.height(), CSSPixels(smallest_viewport_extent)) * viewports_beyond_which_frames_may_go;
    // NB: The rect is relative to the viewport.
    return rect.bottom() < -vertical_margin
        || rect.top() > viewport.height() + vertical_margin
        || rect.right() < -horizontal_margin
        || rect.left() > viewport.width() + horizontal_margin;
}

void HTMLImageElement::decoded_image_data_frame_was_discarded()
{
    // NB: The image is painted without the frame from now on, which lets go of the pixels the paint held. It may have
    //     been decoded again for something else, e.g. a canvas that draws it, and discarded once more since.
    if (!exchange(m_frame_was_discarded_far_away, true))
        document().watch_image_for_redecode(*this);
    Painting::push_replaced_image_paint_facts(*this, *this);
}

void HTMLImageElement::forget_discarded_frame()
{
    if (!m_frame_was_discarded_far_away)
        return;
    m_frame_was_discarded_far_away = false;
    document().stop_watching_image_for_redecode(*this);
}

void HTMLImageElement::discarded_frame_came_near_the_viewport()
{
    if (!m_frame_was_discarded_far_away)
        return;
    forget_discarded_frame();
    auto image_data = decoded_image_data();
    if (!image_data)
        return;

    // NB: An image that is in view already, e.g. after a jump to another part of the page, is decoded now, so that
    //     this update paints it. Others are decoded while the page goes on, and painted once they are.
    auto rect = bounding_client_rect_assuming_layout_clean();
    auto viewport = document().viewport_rect();
    bool is_in_view = rect.bottom() >= 0 && rect.top() <= viewport.height() && rect.right() >= 0 && rect.left() <= viewport.width();
    if (is_in_view) {
        Painting::push_replaced_image_paint_facts(*this, *this);
        return;
    }
    image_data->decode_discarded_frame_ahead();
    // NB: A frame that was not discarded after all is painted with right away.
    if (image_data->current_frame_if_decoded().has_value())
        Painting::push_replaced_image_paint_facts(*this, *this);
}

void HTMLImageElement::redecode_discarded_frame_now()
{
    if (!m_frame_was_discarded_far_away)
        return;
    forget_discarded_frame();
    Painting::push_replaced_image_paint_facts(*this, *this);
}

}
