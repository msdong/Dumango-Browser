/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/QuickSort.h>
#include <LibWeb/CSS/ComputedValues.h>
#include <LibWeb/CSS/Enums.h>
#include <LibWeb/DOM/Document.h>
#include <LibWeb/DOM/Element.h>
#include <LibWeb/DOM/Text.h>
#include <LibWeb/HTML/LocalNavigable.h>
#include <LibWeb/HTML/Navigable.h>
#include <LibWeb/Layout/Node.h>
#include <LibWeb/Layout/TextNode.h>
#include <LibWeb/Layout/Viewport.h>
#include <LibWeb/Painting/BoxViews.h>
#include <LibWeb/Painting/PaintingRustBridge.h>
#include <LibWeb/Painting/PrintPagination.h>

namespace Web::Painting {

static bool is_forced_page_break(u8 value)
{
    switch (static_cast<CSS::BreakBetween>(value)) {
    case CSS::BreakBetween::Page:
    case CSS::BreakBetween::Left:
    case CSS::BreakBetween::Right:
    case CSS::BreakBetween::Recto:
    case CSS::BreakBetween::Verso:
        return true;
    default:
        return false;
    }
}

Vector<CSSPixels> page_starts_for_printing(CSSPixels document_height, CSSPixels page_height, Vector<CSSPixels> forced_breaks, Vector<CSSPixels> extent_tops, Vector<CSSPixels> extent_bottoms, size_t maximum_page_count)
{
    VERIFY(extent_tops.size() == extent_bottoms.size());
    Vector<CSSPixels> page_starts { 0 };
    if (page_height <= 0)
        return page_starts;
    quick_sort(forced_breaks);

    CSSPixels start = 0;
    while (page_starts.size() < maximum_page_count) {
        auto limit = start + page_height;

        // A forced break that falls on this page ends it, unless it is at its very top.
        Optional<CSSPixels> next;
        for (auto forced_break : forced_breaks) {
            if (forced_break > start + 1 && forced_break < limit && forced_break < document_height) {
                next = forced_break;
                break;
            }
        }

        if (!next.has_value()) {
            if (limit >= document_height)
                break;
            // Moves the end of the page up above whatever it would cut through, while the page stays more than half
            // full; what is taller than a page is cut anyway.
            auto candidate = limit;
            for (size_t round = 0; round < 64; ++round) {
                Optional<CSSPixels> highest_top;
                for (size_t index = 0; index < extent_tops.size(); ++index) {
                    auto top = extent_tops[index];
                    auto bottom = extent_bottoms[index];
                    if (top < candidate && candidate < bottom && top > start && bottom - top < page_height)
                        highest_top = highest_top.has_value() ? min(*highest_top, top) : top;
                }
                if (!highest_top.has_value())
                    break;
                candidate = *highest_top;
            }
            if (candidate < start + page_height / 2)
                candidate = limit;
            next = candidate;
        }

        start = *next;
        page_starts.append(start);
    }
    return page_starts;
}

PrintPagination paginate_for_printing(DOM::Document& document, CSSPixels page_height, size_t maximum_page_count)
{
    document.update_layout(DOM::UpdateLayoutReason::ProcessScreenshot);
    Layout::ForcedReadScope read { document };
    auto const* viewport_node = document.layout_node(read);
    if (!viewport_node || !has_committed_box(*viewport_node))
        return { { 0 }, 0 };

    auto overflow = scrollable_overflow_rect(*viewport_node);
    CSSPixels document_height = overflow.has_value() ? overflow->bottom() : CSSPixels { 0 };

    // The rects are measured in the viewport, which the scroll offset moves over the document.
    CSSPixels scroll_top = 0;
    if (auto navigable = document.navigable())
        scroll_top = navigable->viewport_scroll_offset().y();
    auto viewport_mapping = Painting::viewport_mapping(document);

    Vector<CSSPixels> forced_breaks;
    Vector<CSSPixels> extent_tops;
    Vector<CSSPixels> extent_bottoms;
    auto add_extent = [&](CSSPixelRect const& rect) {
        if (rect.height() <= 0 || rect.width() <= 0)
            return;
        extent_tops.append(rect.top() + scroll_top);
        extent_bottoms.append(rect.bottom() + scroll_top);
    };

    document.for_each_shadow_including_inclusive_descendant([&](DOM::Node& node) {
        if (auto* text = as_if<DOM::Text>(node)) {
            auto const* layout_node = text->layout_node(read);
            if (!layout_node)
                return TraversalDecision::Continue;
            Vector<CSSPixelRect> rects;
            Layout::RustFFI::layout_script_text_range_rects(
                layout_node->document_host(), Layout::Node::slot_id(layout_node),
                to_underlying(SelectionState::Full), 0, text->length_in_utf16_code_units(), 0, NumericLimits<size_t>::max(),
                viewport_mapping, &rects, [](void* context, CSSPixelRect rect) {
                    static_cast<Vector<CSSPixelRect>*>(context)->append(rect);
                });
            for (auto const& rect : rects)
                add_extent(rect);
            return TraversalDecision::Continue;
        }

        auto* element = as_if<DOM::Element>(node);
        if (!element)
            return TraversalDecision::Continue;
        auto const* layout_node = element->layout_node(read);
        if (!layout_node || !has_committed_box(*layout_node))
            return TraversalDecision::Continue;

        if (auto const* misc_layout = element->style_group<CSS::ComputedValues::MiscLayoutValues>()) {
            auto const before = is_forced_page_break(misc_layout->break_before);
            auto const after = is_forced_page_break(misc_layout->break_after);
            if (before || after) {
                auto rect = bounding_client_rect(*layout_node, viewport_mapping);
                if (before)
                    forced_breaks.append(rect.top() + scroll_top);
                if (after)
                    forced_breaks.append(rect.bottom() + scroll_top);
            }
        }

        // An image, a video, a canvas or a form control is one piece.
        if (layout_node->is_replaced_box())
            add_extent(bounding_client_rect(*layout_node, viewport_mapping));
        return TraversalDecision::Continue;
    });

    auto page_starts = page_starts_for_printing(document_height, page_height, move(forced_breaks), move(extent_tops), move(extent_bottoms), maximum_page_count);
    return { move(page_starts), document_height };
}

}
