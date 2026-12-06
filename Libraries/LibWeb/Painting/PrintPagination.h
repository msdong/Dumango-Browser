/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/Vector.h>
#include <LibWeb/Export.h>
#include <LibWeb/Forward.h>
#include <LibWebCommon/PixelUnits.h>

namespace Web::Painting {

// Where the pages of a document laid out for printing begin, from the top of the document, and how tall it is.
struct PrintPagination {
    Vector<CSSPixels> page_starts;
    CSSPixels document_height;
};

// Cuts the document into pages of the given height. A page ends at a forced break (break-before or break-after
// "page"), and otherwise as close to its bottom as it can without cutting through a line of text or an image, while
// it stays more than half full. Laid out for printing, the document is first brought up to date.
WEB_API PrintPagination paginate_for_printing(DOM::Document&, CSSPixels page_height, size_t maximum_page_count);

// The same cut of a list of breaks and of the extents that are not to be cut, for tests.
WEB_API Vector<CSSPixels> page_starts_for_printing(CSSPixels document_height, CSSPixels page_height, Vector<CSSPixels> forced_breaks, Vector<CSSPixels> extent_tops, Vector<CSSPixels> extent_bottoms, size_t maximum_page_count);

}
