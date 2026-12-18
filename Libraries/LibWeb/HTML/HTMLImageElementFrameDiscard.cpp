/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <LibWeb/DOM/Document.h>
#include <LibWeb/HTML/BitmapDecodedImageData.h>
#include <LibWeb/HTML/DecodedImageData.h>
#include <LibWeb/HTML/HTMLImageElement.h>
#include <LibWeb/HTML/ImageFrameDiscard.h>
#include <LibWeb/Painting/PaintFacts.h>

// See ImageFrameDiscard.h.

namespace Web::HTML {

bool HTMLImageElement::decoded_image_data_frame_may_be_discarded_while_rendered() const
{
    auto const& document = this->document();
    if (!ImageFrameDiscard::document_lets_frames_go(document))
        return false;
    return ImageFrameDiscard::is_far_from_the_viewport(document, bounding_client_rect_assuming_layout_clean());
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
    // NB: The document stops watching the element once it comes near or leaves, as its boxes may paint discarded CSS
    //     images as well.
    m_frame_was_discarded_far_away = false;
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
    if (ImageFrameDiscard::is_in_view(document(), bounding_client_rect_assuming_layout_clean())) {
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
