/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/ScopeGuard.h>
#include <AK/Vector.h>
#include <LibGfx/Bitmap.h>
#include <LibGfx/ImageFormats/WebPWriter.h>
#include <webp/encode.h>
#include <webp/mux.h>

namespace Gfx {

static int write_to_byte_buffer(u8 const* data, size_t size, WebPPicture const* picture)
{
    auto* buffer = static_cast<ByteBuffer*>(picture->custom_ptr);
    return buffer->try_append(data, size).is_error() ? 0 : 1;
}

// Hands the pixels to libwebp as unpremultiplied BGRA rows.
static ErrorOr<Vector<u8>> unpremultiplied_bgra(Bitmap const& bitmap)
{
    auto width = static_cast<size_t>(bitmap.width());
    auto height = static_cast<size_t>(bitmap.height());
    Vector<u8> pixels;
    TRY(pixels.try_resize(width * height * 4));
    bool is_rgb_order = bitmap.format() == BitmapFormat::RGBA8888 || bitmap.format() == BitmapFormat::RGBx8888;
    bool has_alpha = bitmap.has_alpha_channel();
    bool is_premultiplied = has_alpha && bitmap.alpha_type() == AlphaType::Premultiplied;
    for (size_t y = 0; y < height; ++y) {
        auto const* source = bitmap.scanline_u8(static_cast<int>(y));
        auto* destination = pixels.data() + y * width * 4;
        for (size_t x = 0; x < width; ++x) {
            u8 c0 = source[x * 4], c1 = source[x * 4 + 1], c2 = source[x * 4 + 2];
            u8 alpha = has_alpha ? source[x * 4 + 3] : 255;
            u8 blue = is_rgb_order ? c2 : c0;
            u8 green = c1;
            u8 red = is_rgb_order ? c0 : c2;
            if (is_premultiplied && alpha != 255) {
                if (alpha == 0) {
                    red = green = blue = 0;
                } else {
                    red = static_cast<u8>(min(255u, (red * 255u + alpha / 2) / alpha));
                    green = static_cast<u8>(min(255u, (green * 255u + alpha / 2) / alpha));
                    blue = static_cast<u8>(min(255u, (blue * 255u + alpha / 2) / alpha));
                }
            }
            destination[x * 4] = blue;
            destination[x * 4 + 1] = green;
            destination[x * 4 + 2] = red;
            destination[x * 4 + 3] = alpha;
        }
    }
    return pixels;
}

static ErrorOr<ByteBuffer> attach_icc_profile(ByteBuffer image, ReadonlyBytes icc_data)
{
    WebPData image_data { image.data(), image.size() };
    auto* mux = WebPMuxCreate(&image_data, 0);
    if (!mux)
        return Error::from_string_literal("Failed to read the encoded WebP image");
    ScopeGuard mux_guard = [&] { WebPMuxDelete(mux); };

    WebPData profile { icc_data.data(), icc_data.size() };
    if (WebPMuxSetChunk(mux, "ICCP", &profile, 0) != WEBP_MUX_OK)
        return Error::from_string_literal("Failed to add the ICC profile to the WebP image");

    WebPData assembled;
    WebPDataInit(&assembled);
    if (WebPMuxAssemble(mux, &assembled) != WEBP_MUX_OK)
        return Error::from_string_literal("Failed to assemble the WebP image");
    ScopeGuard assembled_guard = [&] { WebPDataClear(&assembled); };
    return ByteBuffer::copy(assembled.bytes, assembled.size);
}

ErrorOr<ByteBuffer> WebPWriter::encode(Bitmap const& bitmap, Options const& options)
{
    if (bitmap.width() <= 0 || bitmap.height() <= 0 || bitmap.width() > WEBP_MAX_DIMENSION || bitmap.height() > WEBP_MAX_DIMENSION)
        return Error::from_string_literal("Bitmap size is not encodable as WebP");

    WebPConfig config;
    if (!WebPConfigInit(&config))
        return Error::from_string_literal("libwebp version mismatch");
    bool lossless = options.quality >= 100;
    config.lossless = lossless ? 1 : 0;
    config.quality = lossless ? 75.0f : static_cast<float>(options.quality);
    // A canvas is serialized on the page's thread, so trade a little size for speed.
    config.method = lossless ? 1 : 4;
    if (!WebPValidateConfig(&config))
        return Error::from_string_literal("Invalid WebP encoder configuration");

    WebPPicture picture;
    if (!WebPPictureInit(&picture))
        return Error::from_string_literal("libwebp version mismatch");
    picture.use_argb = lossless ? 1 : 0;
    picture.width = bitmap.width();
    picture.height = bitmap.height();
    ScopeGuard picture_guard = [&] { WebPPictureFree(&picture); };

    auto pixels = TRY(unpremultiplied_bgra(bitmap));
    if (!WebPPictureImportBGRA(&picture, pixels.data(), bitmap.width() * 4))
        return Error::from_string_literal("Failed to import pixels into the WebP encoder");

    ByteBuffer output;
    picture.writer = write_to_byte_buffer;
    picture.custom_ptr = &output;
    if (!WebPEncode(&config, &picture))
        return Error::from_string_literal("Failed to encode WebP image");

    if (options.icc_data.has_value() && !options.icc_data->is_empty())
        return attach_icc_profile(move(output), *options.icc_data);
    return output;
}

}
