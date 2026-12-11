/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

// The link between WebCodecs' ImageDecoder, which Bindings/Rust/src/web_codecs implements, and the ImageDecoder process,
// which decodes every image of this process in its sandbox. Untrusted image data is never decoded here.

#include <AK/Checked.h>
#include <AK/HashMap.h>
#include <AK/Utf16String.h>
#include <LibCore/EventLoop.h>
#include <LibGC/Cell.h>
#include <LibGfx/Bitmap.h>
#include <LibJS/HostClassBuilder.h>
#include <LibJS/Runtime/VM.h>
#include <LibWeb/HTML/SupportedImageTypes.h>
#include <LibWebCommon/MimeSniff/MimeType.h>
#include <LibWeb/Platform/ImageCodecPlugin.h>

namespace Web::WebCodecs {

extern "C" {
void web_rust_codecs_image_decoder_probed(JSVM*, GC::Cell*, u64 probe_id, bool ok, bool animated, u32 frame_count, u32 loop_count, ReadonlySpan<u32> durations_ms);
void web_rust_codecs_image_decoder_frame(JSVM*, GC::Cell*, u64 request_id, bool ok, u32 width, u32 height, u8 bitmap_format, ReadonlyBytes pixels);

u64 web_codecs_image_decoder_create(GC::Cell* decoder);
void web_codecs_image_decoder_probe(u64 decoder_id, ReadonlyBytes data, u64 probe_id);
void web_codecs_image_decoder_decode_frame(u64 decoder_id, u32 frame_index, u64 request_id);
void web_codecs_image_decoder_destroy(u64 decoder_id);
u8 web_codecs_image_decoder_classify_type(ReadonlyBytes type);
}

namespace {

// An ImageDecoder and the image that its latest probe decoded: every frame of a still image, or the first frame of an
// animation together with the session that decodes its other frames. The object stays alive while it awaits an answer,
// and otherwise finalizes itself with web_codecs_image_decoder_destroy(), so the cell stays valid while it is listed.
struct Entry {
    GC::Cell* cell { nullptr };
    Optional<Platform::DecodedImage> image;
};

HashMap<u64, Entry>& decoders()
{
    static thread_local HashMap<u64, Entry> s_decoders;
    return s_decoders;
}

u64 next_decoder_id()
{
    static thread_local u64 s_next_id = 0;
    return ++s_next_id;
}

JSVM* vm()
{
    return JS::HostABI::vm_to_abi(JS::VM::the());
}

void stop_session(Platform::DecodedImage const& image)
{
    if (image.session_id != 0)
        Platform::ImageCodecPlugin::the().stop_animation_decode(image.session_id);
}

void frame_failed(u64 decoder_id, u64 request_id)
{
    if (auto entry = decoders().get(decoder_id); entry.has_value())
        web_rust_codecs_image_decoder_frame(vm(), entry->cell, request_id, false, 0, 0, 0, {});
}

// Hands a decoded frame to the decoder as tightly packed, unpremultiplied pixels, which is what a VideoFrame holds.
void deliver_frame(u64 decoder_id, u64 request_id, Gfx::Bitmap const& decoded)
{
    auto entry = decoders().get(decoder_id);
    if (!entry.has_value())
        return;

    auto format = decoded.format();
    if (format != Gfx::BitmapFormat::BGRA8888 && format != Gfx::BitmapFormat::BGRx8888 && format != Gfx::BitmapFormat::RGBA8888 && format != Gfx::BitmapFormat::RGBx8888) {
        frame_failed(decoder_id, request_id);
        return;
    }

    auto bitmap_or_error = decoded.clone();
    if (bitmap_or_error.is_error()) {
        frame_failed(decoder_id, request_id);
        return;
    }
    auto bitmap = bitmap_or_error.release_value();
    bitmap->set_alpha_type_destructive(Gfx::AlphaType::Unpremultiplied);

    auto width = static_cast<u32>(bitmap->width());
    auto height = static_cast<u32>(bitmap->height());
    Checked<size_t> row_size = width;
    row_size *= 4;
    Checked<size_t> size = row_size;
    size *= height;
    if (width == 0 || height == 0 || size.has_overflow()) {
        frame_failed(decoder_id, request_id);
        return;
    }
    auto pixels_or_error = ByteBuffer::create_uninitialized(size.value());
    if (pixels_or_error.is_error()) {
        frame_failed(decoder_id, request_id);
        return;
    }
    auto pixels = pixels_or_error.release_value();
    for (u32 row = 0; row < height; ++row)
        memcpy(pixels.data() + row * row_size.value(), bitmap->scanline_u8(static_cast<int>(row)), row_size.value());

    web_rust_codecs_image_decoder_frame(vm(), entry->cell, request_id, true, width, height, static_cast<u8>(format), pixels.bytes());
}

}

u64 web_codecs_image_decoder_create(GC::Cell* decoder)
{
    auto decoder_id = next_decoder_id();
    decoders().set(decoder_id, Entry { decoder, {} });
    return decoder_id;
}

// Decodes the data that has arrived so far, for the image's tracks and the frames that it can already tell.
void web_codecs_image_decoder_probe(u64 decoder_id, ReadonlyBytes data, u64 probe_id)
{
    if (!decoders().contains(decoder_id))
        return;

    // NB: The plugin copies the data into a buffer of its own before this returns.
    (void)Platform::ImageCodecPlugin::the().decode_image(
        data,
        [decoder_id, probe_id](Platform::DecodedImage& decoded) -> ErrorOr<void> {
            auto entry = decoders().get(decoder_id);
            if (!entry.has_value()) {
                stop_session(decoded);
                return {};
            }
            if (entry->image.has_value())
                stop_session(*entry->image);

            Vector<u32> durations;
            u32 frame_count = 0;
            if (decoded.session_id != 0) {
                frame_count = decoded.frame_count;
                durations = decoded.all_durations;
            } else {
                frame_count = static_cast<u32>(decoded.frames.size());
                for (auto const& frame : decoded.frames)
                    durations.append(static_cast<u32>(min(frame.duration, static_cast<size_t>(NumericLimits<u32>::max()))));
            }
            if (frame_count == 0 || durations.size() < frame_count) {
                stop_session(decoded);
                entry->image.clear();
                web_rust_codecs_image_decoder_probed(vm(), entry->cell, probe_id, false, false, 0, 0, {});
                return {};
            }

            bool animated = decoded.is_animated;
            u32 loop_count = decoded.loop_count;
            auto* cell = entry->cell;
            decoders().get(decoder_id)->image = move(decoded);
            web_rust_codecs_image_decoder_probed(vm(), cell, probe_id, true, animated, frame_count, loop_count, durations.span());
            return {};
        },
        [decoder_id, probe_id](Error&) {
            auto entry = decoders().get(decoder_id);
            if (!entry.has_value())
                return;
            if (entry->image.has_value())
                stop_session(*entry->image);
            entry->image.clear();
            web_rust_codecs_image_decoder_probed(vm(), entry->cell, probe_id, false, false, 0, 0, {});
        });
}

// Decodes a frame of the image that the latest probe found. Answers later, never within the call.
void web_codecs_image_decoder_decode_frame(u64 decoder_id, u32 frame_index, u64 request_id)
{
    auto entry = decoders().get(decoder_id);
    if (!entry.has_value())
        return;

    auto fail_later = [decoder_id, request_id] {
        Core::deferred_invoke([decoder_id, request_id] { frame_failed(decoder_id, request_id); });
    };
    if (!entry->image.has_value()) {
        fail_later();
        return;
    }

    auto const& image = *entry->image;
    if (frame_index < image.frames.size() && image.frames[frame_index].bitmap) {
        Core::deferred_invoke([decoder_id, request_id, bitmap = NonnullRefPtr { *image.frames[frame_index].bitmap }] {
            deliver_frame(decoder_id, request_id, *bitmap);
        });
        return;
    }
    if (image.session_id == 0 || frame_index >= image.frame_count) {
        fail_later();
        return;
    }

    Platform::ImageCodecPlugin::the().request_animation_frames(
        image.session_id, frame_index, 1,
        [decoder_id, request_id](Vector<NonnullRefPtr<Gfx::Bitmap>> bitmaps) {
            if (bitmaps.is_empty()) {
                frame_failed(decoder_id, request_id);
                return;
            }
            deliver_frame(decoder_id, request_id, *bitmaps.first());
        },
        [decoder_id, request_id] { frame_failed(decoder_id, request_id); });
}

void web_codecs_image_decoder_destroy(u64 decoder_id)
{
    auto entry = decoders().take(decoder_id);
    if (entry.has_value() && entry->image.has_value())
        stop_session(*entry->image);
}

// What a MIME type is to ImageDecoder: 0 if it is not a valid MIME type string, 1 if its type is not "image", 2 if it is
// an image type that the ImageDecoder process does not decode, and 3 if it decodes it. It decodes raster images only.
u8 web_codecs_image_decoder_classify_type(ReadonlyBytes type)
{
    auto mime_type = MimeSniff::MimeType::parse(StringView { type });
    if (!mime_type.has_value())
        return 0;
    if (mime_type->type() != "image"sv)
        return 1;
    if (mime_type->essence() == "image/svg+xml"sv)
        return 2;
    auto essence = Utf16String::from_utf8(mime_type->essence());
    return HTML::is_supported_image_type(essence.utf16_view()) ? 3 : 2;
}

}
