/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/Optional.h>
#include <LibGfx/DecodedImageFrame.h>
#include <LibWeb/Bindings/RustInterface.h>
#include <LibWeb/Bindings/VideoFrame.h>
#include <LibWeb/Export.h>

namespace Web::WebCodecs {

// https://w3c.github.io/webcodecs/#videoframe-interface
// The C++ side of a VideoFrame, which is implemented in Rust (Libraries/LibWeb/Bindings/Rust/src/web_codecs): what
// createImageBitmap() reads.
class WEB_API VideoFrame final : public Bindings::RustInterfaceCell {
    WEB_RUST_INTERFACE(VideoFrame, video_frame)

public:
    // https://w3c.github.io/webcodecs/#dom-videoframe-close
    // Whether the frame is closed, which [[Detached]] says.
    bool is_closed() const;

    // A copy of the visible pixels of the frame, at the size of its visible rectangle, or nothing for a closed frame.
    Optional<Gfx::DecodedImageFrame> image() const;

    // https://w3c.github.io/webcodecs/#dom-videoframe-displaywidth
    Gfx::IntSize display_size() const;
};

}
