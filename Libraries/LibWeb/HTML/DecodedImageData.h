/*
 * Copyright (c) 2023-2025, Andreas Kling <andreas@ladybird.org>
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/Optional.h>
#include <AK/RefCounted.h>
#include <LibGC/Weak.h>
#include <LibGfx/Color.h>
#include <LibGfx/DecodedImageFrame.h>
#include <LibGfx/ScalingMode.h>
#include <LibGfx/Size.h>
#include <LibJS/Heap/Cell.h>
#include <LibWeb/Forward.h>
#include <LibWeb/Painting/ImagePaint.h>
#include <LibWebCommon/CSS/PreferredColorScheme.h>
#include <LibWebCommon/PixelUnits.h>

namespace Web::HTML {

// https://html.spec.whatwg.org/multipage/images.html#img-req-data
class DecodedImageData : public JS::Cell {
    GC_CELL(DecodedImageData, JS::Cell);
    friend class Web::Internals::Internals;

public:
    class Client {
    public:
        virtual GC::Ptr<DecodedImageData> decoded_image_data() const = 0;
        virtual void decoded_image_data_did_update() = 0;
        // Whether the client may paint the image data, so that its pixels may be needed for the next paint.
        virtual bool decoded_image_data_may_be_rendered() const { return true; }
        // Whether the client paints the image so far from what the viewport shows that its pixels may go and be decoded
        // again before they come into view, as Firefox and Chrome do with images scrolled far away. A client that says
        // so lets go of the pixels it holds once it is told the frame was discarded.
        virtual bool decoded_image_data_frame_may_be_discarded_while_rendered() const { return false; }
        virtual void decoded_image_data_frame_was_discarded() { }

    protected:
        void register_with_decoded_image_data_if_needed();
        void unregister_with_decoded_image_data_if_needed();

    private:
        GC::Weak<DecodedImageData> m_registered_image_data;
    };

    virtual ~DecodedImageData();

    [[nodiscard]] bool is_cors_cross_origin() const { return m_is_cors_cross_origin; }
    void set_is_cors_cross_origin(bool value) { m_is_cors_cross_origin = value; }

    // The Exif orientation (1 to 8) that the frames were turned by when they were decoded.
    [[nodiscard]] u8 exif_orientation() const { return m_exif_orientation; }
    void set_exif_orientation(u8 value) { m_exif_orientation = value; }

    virtual Optional<Painting::ImagePaint> image_paint(Painting::ImagePaintRequest const&) const = 0;

    virtual Optional<Gfx::DecodedImageFrame> default_frame(Gfx::IntSize = {}) const = 0;
    virtual Optional<Gfx::DecodedImageFrame> current_frame(Gfx::IntSize = {}) const = 0;
    // The current frame, but only if it is decoded already: an image whose frame was discarded is not decoded again.
    virtual Optional<Gfx::DecodedImageFrame> current_frame_if_decoded() const { return current_frame(); }
    // Has a discarded frame decoded again without the caller waiting for it. The clients are told once it is.
    virtual void decode_discarded_frame_ahead() const { }

    virtual void restart_animation() { }

    virtual Optional<CSSPixels> intrinsic_width() const = 0;
    virtual Optional<CSSPixels> intrinsic_height() const = 0;
    virtual Optional<CSSPixelFraction> intrinsic_aspect_ratio() const = 0;

    // Only bitmap-backed data answers this, so asking never rasterizes an SVG image.
    virtual Optional<Gfx::Color> color_if_single_pixel_bitmap() const { return {}; }

    bool has_clients() const { return !m_clients.is_empty(); }
    bool has_clients_that_may_render() const;
    // Whether the frame may be discarded although clients may paint it, as each of them lets go of it.
    bool all_rendering_clients_let_frame_be_discarded() const;

protected:
    DecodedImageData();

    void notify_clients_did_update();
    void notify_clients_frame_was_discarded();
    virtual void on_client_registered() { }

private:
    HashTable<Client*> m_clients;
    bool m_is_cors_cross_origin { false };
    u8 m_exif_orientation { 1 };
};

}
