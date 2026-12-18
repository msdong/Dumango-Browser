/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <LibWeb/Forward.h>
#include <LibWebCommon/PixelUnits.h>

// Like Firefox and Chrome, the browser lets go of the decoded pixels of images scrolled far away from the viewport and
// decodes them again before they come back into view, so that a page one scrolls through for long, such as an endless
// feed or a long shop page, does not keep every image it ever showed decoded. This holds for img elements (see
// HTMLImageElementFrameDiscard.cpp) and for images that CSS paints, such as backgrounds (see
// ImageStyleValueFrameDiscard.cpp).
//
// BitmapDecodedImageData discards the frames of images that were not painted for a while once their frames take more
// than its budget. It asks whatever paints an image whether its frame may go, which it may when everything that paints
// it is farther than four viewports from what the viewport shows. Those then paint the image without a frame, which
// nothing sees that far away, and their document watches their elements with an intersection observer that reaches
// three viewports beyond the viewport. Once one comes that near, the frame is decoded again without the page waiting
// for it, or at once if it is in view already.
namespace Web::HTML::ImageFrameDiscard {

// Whether the images of the document may let their frames go now: only those of a page itself, not of its frames,
// whose viewports lie elsewhere, and none while the page is printed, which paints the whole of it. A document whose
// layout is not up to date is asked again once it is.
bool document_lets_frames_go(DOM::Document const&);

// The rects are relative to the viewport.
bool is_far_from_the_viewport(DOM::Document const&, CSSPixelRect const&);
bool is_in_view(DOM::Document const&, CSSPixelRect const&);

}
