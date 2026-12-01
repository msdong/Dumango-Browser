/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/StdLibExtras.h>
#include <LibWeb/WebRTC/VPXCodec.h>

#ifdef LADYBIRD_HAS_VPX
#    include <vpx/vp8cx.h>
#    include <vpx/vp8dx.h>
#    include <vpx/vpx_decoder.h>
#    include <vpx/vpx_encoder.h>
#endif

namespace Web::WebRTC {

#ifdef LADYBIRD_HAS_VPX

bool vpx_is_available()
{
    return true;
}

static u8 clamp_to_byte(int value)
{
    return static_cast<u8>(clamp(value, 0, 255));
}

// BT.601 in the limited range, as cameras and WebRTC peers use it.
static void bgrx_to_i420(u8 const* source, size_t pitch, vpx_image_t& image)
{
    auto width = static_cast<int>(image.d_w);
    auto height = static_cast<int>(image.d_h);
    for (int y = 0; y < height; ++y) {
        auto const* row = source + static_cast<size_t>(y) * pitch;
        auto* luma = image.planes[VPX_PLANE_Y] + y * image.stride[VPX_PLANE_Y];
        for (int x = 0; x < width; ++x) {
            int b = row[x * 4], g = row[x * 4 + 1], r = row[x * 4 + 2];
            luma[x] = clamp_to_byte(((66 * r + 129 * g + 25 * b + 128) >> 8) + 16);
        }
    }
    for (int y = 0; y < (height + 1) / 2; ++y) {
        auto* u_row = image.planes[VPX_PLANE_U] + y * image.stride[VPX_PLANE_U];
        auto* v_row = image.planes[VPX_PLANE_V] + y * image.stride[VPX_PLANE_V];
        auto const* row = source + static_cast<size_t>(min(y * 2, height - 1)) * pitch;
        for (int x = 0; x < (width + 1) / 2; ++x) {
            auto const* pixel = row + min(x * 2, width - 1) * 4;
            int b = pixel[0], g = pixel[1], r = pixel[2];
            u_row[x] = clamp_to_byte(((-38 * r - 74 * g + 112 * b + 128) >> 8) + 128);
            v_row[x] = clamp_to_byte(((112 * r - 94 * g - 18 * b + 128) >> 8) + 128);
        }
    }
}

static void i420_to_bgrx(vpx_image_t const& image, u8* destination)
{
    auto width = static_cast<int>(image.d_w);
    auto height = static_cast<int>(image.d_h);
    for (int y = 0; y < height; ++y) {
        auto const* luma = image.planes[VPX_PLANE_Y] + y * image.stride[VPX_PLANE_Y];
        auto const* u_row = image.planes[VPX_PLANE_U] + (y >> image.y_chroma_shift) * image.stride[VPX_PLANE_U];
        auto const* v_row = image.planes[VPX_PLANE_V] + (y >> image.y_chroma_shift) * image.stride[VPX_PLANE_V];
        auto* out = destination + static_cast<size_t>(y) * width * 4;
        for (int x = 0; x < width; ++x) {
            int c = luma[x] - 16;
            int d = u_row[x >> image.x_chroma_shift] - 128;
            int e = v_row[x >> image.x_chroma_shift] - 128;
            out[x * 4] = clamp_to_byte((298 * c + 516 * d + 128) >> 8);
            out[x * 4 + 1] = clamp_to_byte((298 * c - 100 * d - 208 * e + 128) >> 8);
            out[x * 4 + 2] = clamp_to_byte((298 * c + 409 * e + 128) >> 8);
            out[x * 4 + 3] = 255;
        }
    }
}

ErrorOr<NonnullOwnPtr<VP8Encoder>> VP8Encoder::create(Gfx::IntSize size, u32 frame_rate, u32 bitrate_kbps)
{
    if (size.width() <= 0 || size.height() <= 0 || size.width() > 4096 || size.height() > 4096)
        return Error::from_string_literal("VP8: unsupported frame size");

    vpx_codec_enc_cfg_t config;
    if (vpx_codec_enc_config_default(vpx_codec_vp8_cx(), &config, 0) != VPX_CODEC_OK)
        return Error::from_string_literal("VP8: no default configuration");
    config.g_w = static_cast<unsigned>(size.width());
    config.g_h = static_cast<unsigned>(size.height());
    config.g_timebase.num = 1;
    config.g_timebase.den = static_cast<int>(max(1u, frame_rate));
    config.rc_target_bitrate = bitrate_kbps;
    config.rc_end_usage = VPX_CBR;
    config.g_error_resilient = VPX_ERROR_RESILIENT_DEFAULT;
    config.g_lag_in_frames = 0;
    config.g_threads = 2;
    config.kf_mode = VPX_KF_AUTO;
    config.kf_max_dist = max(1u, frame_rate) * 3;
    config.rc_min_quantizer = 2;
    config.rc_max_quantizer = 56;
    config.rc_undershoot_pct = 100;
    config.rc_overshoot_pct = 15;
    config.rc_buf_initial_sz = 500;
    config.rc_buf_optimal_sz = 600;
    config.rc_buf_sz = 1000;

    auto* context = new vpx_codec_ctx_t {};
    if (vpx_codec_enc_init(context, vpx_codec_vp8_cx(), &config, 0) != VPX_CODEC_OK) {
        delete context;
        return Error::from_string_literal("VP8: encoder init failed");
    }
    // Real-time speed, as calls need: the encoder keeps up on modest CPUs.
    vpx_codec_control(context, VP8E_SET_CPUUSED, -8);
    vpx_codec_control(context, VP8E_SET_NOISE_SENSITIVITY, 0);
    vpx_codec_control(context, VP8E_SET_STATIC_THRESHOLD, 1);
    vpx_codec_control(context, VP8E_SET_MAX_INTRA_BITRATE_PCT, 300);

    auto* image = vpx_img_alloc(nullptr, VPX_IMG_FMT_I420, config.g_w, config.g_h, 16);
    if (!image) {
        vpx_codec_destroy(context);
        delete context;
        return Error::from_string_literal("VP8: no image");
    }
    return adopt_own(*new VP8Encoder(size, context, image));
}

VP8Encoder::VP8Encoder(Gfx::IntSize size, void* context, void* image)
    : m_size(size)
    , m_context(context)
    , m_image(image)
{
}

VP8Encoder::~VP8Encoder()
{
    vpx_img_free(static_cast<vpx_image_t*>(m_image));
    auto* context = static_cast<vpx_codec_ctx_t*>(m_context);
    vpx_codec_destroy(context);
    delete context;
}

ErrorOr<Vector<ByteBuffer>> VP8Encoder::encode(ReadonlyBytes bgrx_pixels, size_t pitch, bool force_keyframe)
{
    auto& image = *static_cast<vpx_image_t*>(m_image);
    if (pitch < static_cast<size_t>(m_size.width()) * 4 || bgrx_pixels.size() < pitch * m_size.height())
        return Error::from_string_literal("VP8: frame does not fit");
    bgrx_to_i420(bgrx_pixels.data(), pitch, image);

    auto* context = static_cast<vpx_codec_ctx_t*>(m_context);
    vpx_enc_frame_flags_t flags = force_keyframe ? VPX_EFLAG_FORCE_KF : 0;
    if (vpx_codec_encode(context, &image, m_frame_index++, 1, flags, VPX_DL_REALTIME) != VPX_CODEC_OK)
        return Error::from_string_literal("VP8: encoding failed");

    Vector<ByteBuffer> frames;
    vpx_codec_iter_t iterator = nullptr;
    while (auto const* packet = vpx_codec_get_cx_data(context, &iterator)) {
        if (packet->kind != VPX_CODEC_CX_FRAME_PKT)
            continue;
        frames.append(TRY(ByteBuffer::copy(static_cast<u8 const*>(packet->data.frame.buf), packet->data.frame.sz)));
    }
    return frames;
}

ErrorOr<NonnullOwnPtr<VPXDecoder>> VPXDecoder::create(Codec codec)
{
    auto* context = new vpx_codec_ctx_t {};
    vpx_codec_dec_cfg_t config {};
    config.threads = 2;
    auto* interface = codec == Codec::VP8 ? vpx_codec_vp8_dx() : vpx_codec_vp9_dx();
    if (vpx_codec_dec_init(context, interface, &config, 0) != VPX_CODEC_OK) {
        delete context;
        return Error::from_string_literal("VPX: decoder init failed");
    }
    return adopt_own(*new VPXDecoder(context));
}

VPXDecoder::VPXDecoder(void* context)
    : m_context(context)
{
}

VPXDecoder::~VPXDecoder()
{
    auto* context = static_cast<vpx_codec_ctx_t*>(m_context);
    vpx_codec_destroy(context);
    delete context;
}

ErrorOr<Optional<VPXDecoder::Frame>> VPXDecoder::decode(ReadonlyBytes data)
{
    auto* context = static_cast<vpx_codec_ctx_t*>(m_context);
    if (data.is_empty() || data.size() > 16 * MiB)
        return Optional<Frame> {};
    if (vpx_codec_decode(context, data.data(), static_cast<unsigned>(data.size()), nullptr, 0) != VPX_CODEC_OK)
        return Optional<Frame> {};

    Optional<Frame> result;
    vpx_codec_iter_t iterator = nullptr;
    while (auto const* image = vpx_codec_get_frame(context, &iterator)) {
        if (image->fmt != VPX_IMG_FMT_I420 || image->d_w == 0 || image->d_h == 0 || image->d_w > 4096 || image->d_h > 4096)
            continue;
        auto buffer = TRY(Core::AnonymousBuffer::create_with_size(static_cast<size_t>(image->d_w) * image->d_h * 4));
        i420_to_bgrx(*image, buffer.data<u8>());
        result = Frame { move(buffer), { static_cast<int>(image->d_w), static_cast<int>(image->d_h) } };
    }
    return result;
}

#else

bool vpx_is_available()
{
    return false;
}

ErrorOr<NonnullOwnPtr<VP8Encoder>> VP8Encoder::create(Gfx::IntSize, u32, u32)
{
    return Error::from_string_literal("Built without libvpx");
}

VP8Encoder::VP8Encoder(Gfx::IntSize size, void*, void*)
    : m_size(size)
{
}

VP8Encoder::~VP8Encoder() = default;

ErrorOr<Vector<ByteBuffer>> VP8Encoder::encode(ReadonlyBytes, size_t, bool)
{
    (void)m_context;
    (void)m_image;
    (void)m_frame_index;
    return Error::from_string_literal("Built without libvpx");
}

ErrorOr<NonnullOwnPtr<VPXDecoder>> VPXDecoder::create(Codec)
{
    return Error::from_string_literal("Built without libvpx");
}

VPXDecoder::VPXDecoder(void*)
{
}

VPXDecoder::~VPXDecoder() = default;

ErrorOr<Optional<VPXDecoder::Frame>> VPXDecoder::decode(ReadonlyBytes)
{
    (void)m_context;
    return Error::from_string_literal("Built without libvpx");
}

#endif

}
