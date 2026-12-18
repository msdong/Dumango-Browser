/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <LibWeb/DOM/Document.h>
#include <LibWeb/DOM/Element.h>
#include <LibWeb/HTML/HTMLElement.h>
#include <LibWeb/HTML/ImageFrameDiscard.h>
#include <LibWeb/Layout/Node.h>
#include <LibWeb/Painting/PaintFacts.h>

// See HTML/ImageFrameDiscard.h. A node lets the frame of an image it paints as a background, mask or border image go
// when its element is far from the viewport. Its document watches the element, which brings the frame back once it
// comes near, see Document::redecode_images_that_came_near_the_viewport().

namespace Web::Layout {

// NB: Only an element's own boxes, which lie within its bounding rect, may let a frame go. Pseudo-elements may be
//     placed anywhere, and the root and body elements paint the background of the whole canvas.
static DOM::Element* element_whose_boxes_paint(NodeWithStyle const& node)
{
    if (node.is_anonymous() || node.is_generated_for_pseudo_element())
        return nullptr;
    auto* element = as_if<DOM::Element>(node.dom_node());
    if (!element)
        return nullptr;
    auto const& document = element->document();
    if (element == document.document_element() || element == static_cast<DOM::Element const*>(document.body()))
        return nullptr;
    return const_cast<DOM::Element*>(element);
}

bool NodeWithStyle::ImageObserver::image_frame_may_be_discarded_far_away() const
{
    if (!m_paints_layer_image || !m_owner)
        return false;
    auto* element = element_whose_boxes_paint(*m_owner);
    if (!element)
        return false;
    auto const& document = element->document();
    if (!HTML::ImageFrameDiscard::document_lets_frames_go(document))
        return false;
    return HTML::ImageFrameDiscard::is_far_from_the_viewport(document, element->bounding_client_rect_assuming_layout_clean());
}

void NodeWithStyle::ImageObserver::image_frame_was_discarded_far_away()
{
    if (!m_owner)
        return;
    // NB: The image is painted without the frame from now on, which lets go of the pixels the paint held.
    m_frame_was_discarded_far_away = true;
    if (auto* element = element_whose_boxes_paint(*m_owner))
        element->document().watch_image_for_redecode(*element);
    Painting::push_layer_image_paint_facts(*m_owner);
}

}
