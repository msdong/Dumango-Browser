/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <LibWeb/WebCodecs/VideoFrame.h>

namespace Web::WebCodecs {

extern "C" {
// Defined in Bindings/Rust/src/web_codecs/video_frame.rs.
bool web_codecs_video_frame_is_closed(void const* video_frame);
bool web_codecs_video_frame_read_back(void const* video_frame, Optional<Gfx::DecodedImageFrame>* out_frame);
void web_codecs_video_frame_display_size(void const* video_frame, i32* width, i32* height);
}

Gfx::IntSize VideoFrame::display_size() const
{
    i32 width = 0;
    i32 height = 0;
    web_codecs_video_frame_display_size(this, &width, &height);
    return { width, height };
}

bool VideoFrame::is_closed() const
{
    return web_codecs_video_frame_is_closed(this);
}

Optional<Gfx::DecodedImageFrame> VideoFrame::image() const
{
    Optional<Gfx::DecodedImageFrame> frame;
    if (!web_codecs_video_frame_read_back(this, &frame))
        return {};
    return frame;
}

}
