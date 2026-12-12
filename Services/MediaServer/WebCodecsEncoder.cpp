/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/Checked.h>
#include <AK/Math.h>
#include <AK/ConditionVariable.h>
#include <AK/Mutex.h>
#include <AK/Queue.h>
#include <AK/Vector.h>
#include <LibAudio/ChannelMap.h>
#include <LibAudio/SampleSpecification.h>
#include <LibCore/EventLoop.h>
#include <LibCore/System.h>
#include <LibMedia/FFmpeg/FFmpegAudioEncoder.h>
#include <LibThreading/Thread.h>
#include <MediaServer/WebCodecsEncoder.h>

#ifdef LADYBIRD_HAS_VPX
#    include <vpx/vp8cx.h>
#    include <vpx/vpx_encoder.h>
#endif

namespace MediaServer {

// The largest picture a page may hand over or ask for, which libvpx's VP8 also bounds.
static constexpr u32 MAXIMUM_DIMENSION = 16384;

struct WebCodecsEncoder::State {
    AK_ALLOC_WITH_KMALLOC;

    State(Configuration configuration, Callbacks callbacks)
        : configuration(move(configuration))
        , callbacks(move(callbacks))
    {
    }

    Configuration configuration;

    // Only the creating thread uses these.
    Callbacks callbacks;
    Core::EventLoop& event_loop { Core::EventLoop::current() };
    bool callbacks_are_dropped { false };
    RefPtr<Threading::Thread> thread;

    // The encoding thread and the creating thread share these under the mutex.
    Mutex mutex;
    ConditionVariable condition { mutex };
    Queue<Job> jobs;
    bool is_closed { false };
};

#ifdef LADYBIRD_HAS_VPX
static bool is_vp8(StringView codec)
{
    return codec == "vp8"sv;
}

// Profile 0 of VP9, of 8 bits and 4:2:0 subsampling, which is what libvpx encodes from the pictures it gets here.
static bool is_vp9_profile_0(StringView codec)
{
    return codec.starts_with("vp09.00."sv);
}
#endif

bool WebCodecsEncoder::supports_codec(StringView codec)
{
    if (codec == "opus"sv)
        return true;
#ifdef LADYBIRD_HAS_VPX
    return is_vp8(codec) || is_vp9_profile_0(codec);
#else
    return false;
#endif
}

NonnullRefPtr<WebCodecsEncoder> WebCodecsEncoder::create(Configuration configuration, Callbacks callbacks)
{
    auto encoder = adopt_ref(*new WebCodecsEncoder(move(configuration), move(callbacks)));
    encoder->m_state->thread = Threading::Thread::construct("WebCodecsEnc"sv, [encoder]() -> intptr_t {
        encoder->run();
        return 0;
    });
    encoder->m_state->thread->start();
    encoder->m_state->thread->detach();
    return encoder;
}

WebCodecsEncoder::WebCodecsEncoder(Configuration configuration, Callbacks callbacks)
    : m_state(make<State>(move(configuration), move(callbacks)))
{
}

WebCodecsEncoder::~WebCodecsEncoder() = default;

void WebCodecsEncoder::enqueue(Job job)
{
    MutexLocker locker(m_state->mutex);
    if (m_state->is_closed)
        return;
    if (m_state->jobs.size() >= MAXIMUM_QUEUED_JOBS) {
        locker.unlock();
        report_error(false, "Too much work is queued for the encoder"sv);
        return;
    }
    m_state->jobs.enqueue(move(job));
    m_state->condition.broadcast();
}

void WebCodecsEncoder::encode_video(Core::AnonymousBuffer pixels, u32 width, u32 height, i64 timestamp_us, Optional<i64> duration_us, bool key_frame)
{
    enqueue(VideoJob { move(pixels), width, height, timestamp_us, duration_us, key_frame });
}

void WebCodecsEncoder::encode_audio(ByteBuffer planar_samples, u32 sample_rate, u32 channel_count, u32 frame_count, i64 timestamp_us)
{
    enqueue(AudioJob { move(planar_samples), sample_rate, channel_count, frame_count, timestamp_us });
}

void WebCodecsEncoder::flush(u64 flush_id)
{
    enqueue(FlushJob { flush_id });
}

void WebCodecsEncoder::close()
{
    {
        MutexLocker locker(m_state->mutex);
        m_state->is_closed = true;
        m_state->jobs.clear();
        m_state->condition.broadcast();
    }
    // NB: The callbacks hold the connection, which holds this encoder.
    m_state->callbacks_are_dropped = true;
    m_state->callbacks = {};
}

// Runs the steps on the creating thread, where the callbacks live.
template<typename Steps>
static void post_to_creating_thread(NonnullRefPtr<WebCodecsEncoder> encoder, Core::EventLoop& event_loop, Steps steps)
{
    event_loop.deferred_invoke([encoder = move(encoder), steps = move(steps)] mutable {
        steps(*encoder);
    });
}

void WebCodecsEncoder::report_error(bool is_not_supported, ByteString message)
{
    {
        MutexLocker locker(m_state->mutex);
        m_state->jobs.clear();
    }
    post_to_creating_thread(*this, m_state->event_loop, [is_not_supported, message = move(message)](WebCodecsEncoder& encoder) mutable {
        if (encoder.m_state->callbacks_are_dropped || !encoder.m_state->callbacks.on_error)
            return;
        encoder.m_state->callbacks.on_error(is_not_supported, move(message));
    });
}

void WebCodecsEncoder::send_chunk(EncodedChunk chunk)
{
    post_to_creating_thread(*this, m_state->event_loop, [chunk = move(chunk)](WebCodecsEncoder& encoder) mutable {
        if (!encoder.m_state->callbacks_are_dropped && encoder.m_state->callbacks.on_chunk)
            encoder.m_state->callbacks.on_chunk(move(chunk));
    });
}

namespace {

using EmitChunk = Function<ErrorOr<void>(ReadonlyBytes data, bool is_key)>;

#ifdef LADYBIRD_HAS_VPX
// Scales tightly packed 4-byte pixels bilinearly, as browsers scale a frame of another size to the configured one.
void scale_bgra(u8 const* source, u32 source_width, u32 source_height, u8* destination, u32 width, u32 height)
{
    auto x_step = (static_cast<u64>(source_width) << 16) / width;
    auto y_step = (static_cast<u64>(source_height) << 16) / height;
    for (u32 y = 0; y < height; ++y) {
        // The sample sits at the center of the destination pixel.
        i64 source_y = static_cast<i64>((y * y_step) + (y_step >> 1)) - (1 << 15);
        source_y = clamp<i64>(source_y, 0, (static_cast<i64>(source_height) - 1) << 16);
        auto y0 = static_cast<u32>(source_y >> 16);
        auto y1 = min(y0 + 1, source_height - 1);
        auto y_fraction = static_cast<u32>(source_y & 0xffff);
        auto* row = destination + static_cast<size_t>(y) * width * 4;
        for (u32 x = 0; x < width; ++x) {
            i64 source_x = static_cast<i64>((x * x_step) + (x_step >> 1)) - (1 << 15);
            source_x = clamp<i64>(source_x, 0, (static_cast<i64>(source_width) - 1) << 16);
            auto x0 = static_cast<u32>(source_x >> 16);
            auto x1 = min(x0 + 1, source_width - 1);
            auto x_fraction = static_cast<u32>(source_x & 0xffff);
            auto const* top_left = source + (static_cast<size_t>(y0) * source_width + x0) * 4;
            auto const* top_right = source + (static_cast<size_t>(y0) * source_width + x1) * 4;
            auto const* bottom_left = source + (static_cast<size_t>(y1) * source_width + x0) * 4;
            auto const* bottom_right = source + (static_cast<size_t>(y1) * source_width + x1) * 4;
            for (int component = 0; component < 4; ++component) {
                u64 top = top_left[component] * static_cast<u64>(0x10000 - x_fraction) + top_right[component] * static_cast<u64>(x_fraction);
                u64 bottom = bottom_left[component] * static_cast<u64>(0x10000 - x_fraction) + bottom_right[component] * static_cast<u64>(x_fraction);
                u64 value = (top * (0x10000 - y_fraction) + bottom * y_fraction + (1ull << 31)) >> 32;
                row[x * 4 + component] = static_cast<u8>(min<u64>(value, 255));
            }
        }
    }
}

u8 clamp_to_byte(int value)
{
    return static_cast<u8>(clamp(value, 0, 255));
}

// BT.709 in the limited range, which the decoder configuration of the output names and VP9 streams carry.
void bgra_to_i420(u8 const* source, vpx_image_t& image)
{
    auto width = static_cast<int>(image.d_w);
    auto height = static_cast<int>(image.d_h);
    auto pitch = static_cast<size_t>(width) * 4;
    for (int y = 0; y < height; ++y) {
        auto const* row = source + static_cast<size_t>(y) * pitch;
        auto* luma = image.planes[VPX_PLANE_Y] + y * image.stride[VPX_PLANE_Y];
        for (int x = 0; x < width; ++x) {
            int b = row[x * 4], g = row[x * 4 + 1], r = row[x * 4 + 2];
            luma[x] = clamp_to_byte(((47 * r + 157 * g + 16 * b + 128) >> 8) + 16);
        }
    }
    for (int y = 0; y < (height + 1) / 2; ++y) {
        auto* u_row = image.planes[VPX_PLANE_U] + y * image.stride[VPX_PLANE_U];
        auto* v_row = image.planes[VPX_PLANE_V] + y * image.stride[VPX_PLANE_V];
        for (int x = 0; x < (width + 1) / 2; ++x) {
            // The chroma of a 2x2 block is the average of its pixels.
            int r = 0, g = 0, b = 0, count = 0;
            for (int dy = 0; dy < 2 && y * 2 + dy < height; ++dy) {
                for (int dx = 0; dx < 2 && x * 2 + dx < width; ++dx) {
                    auto const* pixel = source + static_cast<size_t>(y * 2 + dy) * pitch + static_cast<size_t>(x * 2 + dx) * 4;
                    b += pixel[0];
                    g += pixel[1];
                    r += pixel[2];
                    ++count;
                }
            }
            r /= count;
            g /= count;
            b /= count;
            u_row[x] = clamp_to_byte(((-26 * r - 87 * g + 112 * b + 128) >> 8) + 128);
            v_row[x] = clamp_to_byte(((112 * r - 102 * g - 10 * b + 128) >> 8) + 128);
        }
    }
}

class VPXEncoder {
    AK_ALLOC_WITH_KMALLOC;

public:
    static ErrorOr<NonnullOwnPtr<VPXEncoder>> create(WebCodecsEncoder::Configuration const& configuration)
    {
        bool vp9 = is_vp9_profile_0(configuration.codec);
        auto* interface = vp9 ? vpx_codec_vp9_cx() : vpx_codec_vp8_cx();
        vpx_codec_enc_cfg_t config;
        if (vpx_codec_enc_config_default(interface, &config, 0) != VPX_CODEC_OK)
            return Error::from_string_literal("libvpx has no default configuration");

        auto framerate = configuration.framerate > 0 && configuration.framerate <= 1000 ? configuration.framerate : 30.0;
        config.g_w = configuration.width;
        config.g_h = configuration.height;
        config.g_profile = 0;
        // NB: The pictures get timestamps of their own, one frame interval apart, since a page's may repeat or go
        //     backwards, which libvpx's rate control does not take.
        config.g_timebase.num = 1;
        config.g_timebase.den = 1'000'000;
        config.g_lag_in_frames = 0;
        config.g_threads = clamp(Core::System::hardware_concurrency(), 1u, 4u);
        config.rc_dropframe_thresh = 0;
        config.rc_end_usage = configuration.bitrate_mode == WebCodecsEncoder::BitrateMode::Constant ? VPX_CBR : VPX_VBR;
        u64 bitrate = configuration.bitrate;
        if (bitrate == 0) {
            // About a tenth of a bit per pixel, which keeps the pictures recognizable at any size.
            bitrate = static_cast<u64>(static_cast<double>(configuration.width) * configuration.height * framerate / 10);
        }
        config.rc_target_bitrate = static_cast<unsigned>(clamp<u64>(bitrate / 1000, 1, 1'000'000));
        config.kf_mode = VPX_KF_AUTO;

        auto encoder = adopt_own(*new VPXEncoder);
        encoder->m_frame_interval_us = max<i64>(1, static_cast<i64>(1'000'000 / framerate));
        encoder->m_realtime = configuration.realtime;
        if (vpx_codec_enc_init(&encoder->m_context, interface, &config, 0) != VPX_CODEC_OK)
            return Error::from_string_literal("libvpx cannot create the encoder");
        encoder->m_initialized = true;
        if (vp9)
            vpx_codec_control(&encoder->m_context, VP8E_SET_CPUUSED, configuration.realtime ? 8 : 6);
        else
            vpx_codec_control(&encoder->m_context, VP8E_SET_CPUUSED, configuration.realtime ? -8 : 4);
        encoder->m_image = vpx_img_alloc(nullptr, VPX_IMG_FMT_I420, configuration.width, configuration.height, 32);
        if (!encoder->m_image)
            return Error::from_string_literal("libvpx cannot allocate a picture");
        encoder->m_image->cs = VPX_CS_BT_709;
        encoder->m_image->range = VPX_CR_STUDIO_RANGE;
        return encoder;
    }

    ~VPXEncoder()
    {
        if (m_image)
            vpx_img_free(m_image);
        if (m_initialized)
            vpx_codec_destroy(&m_context);
    }

    ErrorOr<void> encode(u8 const* pixels, u32 width, u32 height, bool key_frame, EmitChunk const& emit)
    {
        u8 const* source = pixels;
        if (width != m_image->d_w || height != m_image->d_h) {
            TRY(m_scaled.try_resize(static_cast<size_t>(m_image->d_w) * m_image->d_h * 4));
            scale_bgra(pixels, width, height, m_scaled.data(), m_image->d_w, m_image->d_h);
            source = m_scaled.data();
        }
        bgra_to_i420(source, *m_image);

        vpx_enc_frame_flags_t flags = key_frame ? VPX_EFLAG_FORCE_KF : 0;
        auto deadline = m_realtime ? VPX_DL_REALTIME : VPX_DL_GOOD_QUALITY;
        if (vpx_codec_encode(&m_context, m_image, m_next_pts, static_cast<unsigned long>(m_frame_interval_us), flags, deadline) != VPX_CODEC_OK)
            return Error::from_string_literal("libvpx failed to encode the picture");
        m_next_pts += m_frame_interval_us;

        vpx_codec_iter_t iterator = nullptr;
        while (auto const* packet = vpx_codec_get_cx_data(&m_context, &iterator)) {
            if (packet->kind != VPX_CODEC_CX_FRAME_PKT)
                continue;
            ReadonlyBytes data { static_cast<u8 const*>(packet->data.frame.buf), packet->data.frame.sz };
            TRY(emit(data, (packet->data.frame.flags & VPX_FRAME_IS_KEY) != 0));
        }
        return {};
    }

private:
    VPXEncoder() = default;

    vpx_codec_ctx_t m_context {};
    bool m_initialized { false };
    vpx_image_t* m_image { nullptr };
    Vector<u8> m_scaled;
    i64 m_next_pts { 0 };
    i64 m_frame_interval_us { 33333 };
    bool m_realtime { false };
};
#endif

// The sample rates that libopus encodes at; others are resampled to 48 kHz.
bool is_opus_sample_rate(u32 sample_rate)
{
    return sample_rate == 8000 || sample_rate == 12000 || sample_rate == 16000 || sample_rate == 24000 || sample_rate == 48000;
}

// The longest frame duration of Opus that is at most the requested one, which a page may name in steps of 2.5 ms.
u32 opus_frame_duration_us(u32 requested)
{
    static constexpr u32 durations[] = { 120000, 100000, 80000, 60000, 40000, 20000, 10000, 5000, 2500 };
    for (auto duration : durations) {
        if (duration <= requested)
            return duration;
    }
    return 2500;
}

class OpusEncoder {
    AK_ALLOC_WITH_KMALLOC;

public:
    static ErrorOr<NonnullOwnPtr<OpusEncoder>> create(WebCodecsEncoder::Configuration const& configuration)
    {
        auto channel_map = configuration.channel_count == 1 ? Audio::ChannelMap::mono() : Audio::ChannelMap::stereo();
        auto encoder_rate = is_opus_sample_rate(configuration.sample_rate) ? configuration.sample_rate : 48000u;
        auto frame_duration = opus_frame_duration_us(configuration.opus_frame_duration_us);

        Media::FFmpeg::FFmpegAudioEncoder::Options options;
        options.frame_duration_ms = frame_duration / 1000.0;
        options.compression_level = static_cast<int>(min(configuration.opus_complexity, 10u));
        options.packet_loss_percentage = static_cast<int>(min(configuration.opus_packet_loss_percentage, 100u));
        options.in_band_fec = configuration.opus_in_band_fec;
        options.discontinuous_transmission = configuration.opus_discontinuous_transmission;
        static constexpr int applications[] = { 2048, 2049, 2051 };
        options.opus_application = applications[min<u8>(configuration.opus_application, 2)];
        options.constant_bitrate = configuration.bitrate_mode == WebCodecsEncoder::BitrateMode::Constant;

        auto bitrate = static_cast<int>(min<u64>(configuration.bitrate, 512'000 * 2));
        auto encoder_or_error = Media::FFmpeg::FFmpegAudioEncoder::try_create(Media::CodecID::Opus, Audio::SampleSpecification { encoder_rate, channel_map }, bitrate, options);
        if (encoder_or_error.is_error())
            return Error::from_string_literal("FFmpeg cannot create the Opus encoder");

        auto encoder = adopt_own(*new OpusEncoder);
        encoder->m_encoder = encoder_or_error.release_value();
        encoder->m_channel_count = configuration.channel_count;
        encoder->m_input_rate = configuration.sample_rate;
        encoder->m_encoder_rate = encoder_rate;
        encoder->m_frame_size = static_cast<size_t>(encoder->m_encoder->frame_size());
        if (encoder->m_frame_size == 0)
            encoder->m_frame_size = static_cast<size_t>(static_cast<u64>(frame_duration) * encoder_rate / 1'000'000);
        encoder->m_initial_padding = max(0, encoder->m_encoder->initial_padding());
        TRY(encoder->m_channels.try_resize(configuration.channel_count));
        TRY(encoder->m_previous_samples.try_resize(configuration.channel_count));
        return encoder;
    }

    ReadonlyBytes description() const { return m_encoder->extradata(); }

    ErrorOr<void> encode(ReadonlySpan<float> planar_samples, u32 frame_count, i64 timestamp_us, EmitChunk const& emit)
    {
        if (fifo_frame_count() == 0) {
            m_head_timestamp_us = timestamp_us;
            m_head_offset_frames = 0;
        }
        for (u32 channel = 0; channel < m_channel_count; ++channel) {
            auto input = planar_samples.slice(static_cast<size_t>(channel) * frame_count, frame_count);
            if (m_input_rate == m_encoder_rate) {
                TRY(m_channels[channel].try_append(input.data(), input.size()));
                continue;
            }
            // Linear interpolation between the samples, where position -1 is the last sample of the previous input.
            auto step = static_cast<double>(m_input_rate) / m_encoder_rate;
            auto position = m_resample_position;
            auto sample_at = [&](i64 index) { return index < 0 ? m_previous_samples[channel] : input[index]; };
            while (position < static_cast<double>(frame_count) - 1) {
                auto index = static_cast<i64>(AK::floor(position));
                auto fraction = static_cast<float>(position - static_cast<double>(index));
                auto value = sample_at(index) + (sample_at(index + 1) - sample_at(index)) * fraction;
                TRY(m_channels[channel].try_append(value));
                position += step;
            }
            if (channel + 1 == m_channel_count)
                m_resample_position = position - frame_count;
            m_previous_samples[channel] = input[frame_count - 1];
        }
        m_samples_in += fifo_frame_count() - m_fifo_before_input;
        m_fifo_before_input = fifo_frame_count();
        while (fifo_frame_count() >= m_frame_size)
            TRY(encode_frame(emit));
        m_fifo_before_input = fifo_frame_count();
        return {};
    }

    // Encodes what waits, padded with silence, and as much more silence as the decoder discards at the start, so that
    // the decoded audio is as long as what came in.
    ErrorOr<void> flush(EmitChunk const& emit)
    {
        // NB: An encoder that got no audio has nothing to hand out.
        auto target = m_samples_in == 0 ? 0 : m_samples_in + static_cast<u64>(m_initial_padding);
        while (fifo_frame_count() > 0 || m_samples_encoded < target) {
            for (auto& channel : m_channels)
                TRY(channel.try_resize(max(channel.size(), m_frame_size)));
            TRY(encode_frame(emit));
        }
        m_fifo_before_input = 0;
        return {};
    }

    i64 frame_timestamp_us() const { return m_frame_timestamp_us; }
    i64 frame_duration_us() const { return static_cast<i64>(static_cast<u64>(m_frame_size) * 1'000'000 / m_encoder_rate); }

private:
    OpusEncoder() = default;

    size_t fifo_frame_count() const { return m_channels.is_empty() ? 0 : m_channels[0].size(); }

    ErrorOr<void> encode_frame(EmitChunk const& emit)
    {
        TRY(m_interleaved.try_resize(m_frame_size * m_channel_count));
        for (size_t frame = 0; frame < m_frame_size; ++frame) {
            for (u32 channel = 0; channel < m_channel_count; ++channel)
                m_interleaved[frame * m_channel_count + channel] = m_channels[channel][frame];
        }
        for (auto& channel : m_channels)
            channel.remove(0, m_frame_size);

        m_frame_timestamp_us = m_head_timestamp_us + static_cast<i64>(m_head_offset_frames * 1'000'000 / m_encoder_rate);
        m_head_offset_frames += m_frame_size;
        m_samples_encoded += m_frame_size;

        auto timestamp = AK::Duration::from_microseconds(static_cast<i64>(m_samples_encoded * 1'000'000 / m_encoder_rate));
        if (m_encoder->receive_interleaved_pcm_data(timestamp, m_interleaved.span(), m_frame_size).is_error())
            return Error::from_string_literal("The Opus encoder refused the audio");
        while (true) {
            Media::FFmpeg::FFmpegAudioEncoder::Packet packet;
            auto got_packet = m_encoder->write_next_packet(packet);
            if (got_packet.is_error())
                return Error::from_string_literal("The Opus encoder failed");
            if (!got_packet.value())
                break;
            TRY(emit(packet.data.bytes(), true));
        }
        return {};
    }

    OwnPtr<Media::FFmpeg::FFmpegAudioEncoder> m_encoder;
    u32 m_channel_count { 0 };
    u32 m_input_rate { 0 };
    u32 m_encoder_rate { 0 };
    size_t m_frame_size { 0 };
    int m_initial_padding { 0 };
    // The audio that waits for a whole frame, at the encoder's rate, by channel.
    Vector<Vector<float>> m_channels;
    Vector<float> m_interleaved;
    Vector<float> m_previous_samples;
    double m_resample_position { 0 };
    // The timestamp of the first sample that waits, and how many frames were taken since.
    i64 m_head_timestamp_us { 0 };
    u64 m_head_offset_frames { 0 };
    i64 m_frame_timestamp_us { 0 };
    u64 m_samples_in { 0 };
    u64 m_samples_encoded { 0 };
    size_t m_fifo_before_input { 0 };
};

}

void WebCodecsEncoder::run()
{
    auto& configuration = m_state->configuration;
    NonnullRefPtr protector = *this;

    if (!supports_codec(configuration.codec)) {
        report_error(true, "The codec is not supported"sv);
        return;
    }

#ifdef LADYBIRD_HAS_VPX
    OwnPtr<VPXEncoder> video_encoder;
#endif
    OwnPtr<OpusEncoder> audio_encoder;

    if (configuration.kind == Kind::Video) {
        if (configuration.width == 0 || configuration.height == 0 || configuration.width > MAXIMUM_DIMENSION || configuration.height > MAXIMUM_DIMENSION) {
            report_error(true, "The picture size is not supported"sv);
            return;
        }
#ifdef LADYBIRD_HAS_VPX
        auto encoder_or_error = VPXEncoder::create(configuration);
        if (encoder_or_error.is_error()) {
            report_error(true, ByteString::formatted("The encoder cannot be created: {}", encoder_or_error.error()));
            return;
        }
        video_encoder = encoder_or_error.release_value();
#endif
    } else {
        if (configuration.codec != "opus"sv || configuration.channel_count < 1 || configuration.channel_count > 2 || configuration.sample_rate < 3000 || configuration.sample_rate > 384000) {
            report_error(true, "The audio layout is not supported"sv);
            return;
        }
        auto encoder_or_error = OpusEncoder::create(configuration);
        if (encoder_or_error.is_error()) {
            report_error(true, ByteString::formatted("The encoder cannot be created: {}", encoder_or_error.error()));
            return;
        }
        audio_encoder = encoder_or_error.release_value();
    }

    post_to_creating_thread(*this, m_state->event_loop, [](WebCodecsEncoder& encoder) {
        if (!encoder.m_state->callbacks_are_dropped && encoder.m_state->callbacks.on_flushed)
            encoder.m_state->callbacks.on_flushed(0);
    });

    auto input_consumed = [&] {
        post_to_creating_thread(*this, m_state->event_loop, [](WebCodecsEncoder& encoder) {
            if (!encoder.m_state->callbacks_are_dropped && encoder.m_state->callbacks.on_input_consumed)
                encoder.m_state->callbacks.on_input_consumed();
        });
    };

    bool description_sent = false;
    auto take_description = [&]() -> ErrorOr<Optional<ByteBuffer>> {
        if (description_sent)
            return OptionalNone {};
        description_sent = true;
        if (!audio_encoder)
            return OptionalNone {};
        return TRY(ByteBuffer::copy(audio_encoder->description()));
    };

    while (true) {
        Optional<Job> job;
        {
            MutexLocker locker(m_state->mutex);
            while (!m_state->is_closed && m_state->jobs.is_empty())
                m_state->condition.wait();
            if (m_state->is_closed)
                return;
            job = m_state->jobs.dequeue();
        }

        auto result = job->visit(
            [&](VideoJob& video) -> ErrorOr<void> {
                input_consumed();
#ifdef LADYBIRD_HAS_VPX
                Checked<size_t> size = video.width;
                size *= video.height;
                size *= 4;
                if (!video_encoder || video.width == 0 || video.height == 0 || video.width > MAXIMUM_DIMENSION || video.height > MAXIMUM_DIMENSION
                    || size.has_overflow() || !video.pixels.is_valid() || video.pixels.size() < size.value())
                    return Error::from_string_literal("The picture is malformed");
                EmitChunk emit = [&](ReadonlyBytes data, bool is_key) -> ErrorOr<void> {
                    EncodedChunk chunk;
                    chunk.data = TRY(ByteBuffer::copy(data));
                    chunk.is_key = is_key;
                    chunk.timestamp_us = video.timestamp_us;
                    chunk.duration_us = video.duration_us;
                    chunk.description = TRY(take_description());
                    send_chunk(move(chunk));
                    return {};
                };
                return video_encoder->encode(video.pixels.data<u8>(), video.width, video.height, video.key_frame, emit);
#else
                (void)video;
                return Error::from_string_literal("No video encoder is available");
#endif
            },
            [&](AudioJob& audio) -> ErrorOr<void> {
                input_consumed();
                Checked<size_t> size = audio.frame_count;
                size *= audio.channel_count;
                size *= sizeof(float);
                if (!audio_encoder || audio.sample_rate != configuration.sample_rate || audio.channel_count != configuration.channel_count
                    || audio.frame_count == 0 || size.has_overflow() || audio.planar_samples.size() != size.value())
                    return Error::from_string_literal("The audio does not match the configuration");
                ReadonlySpan<float> samples { reinterpret_cast<float const*>(audio.planar_samples.data()), audio.planar_samples.size() / sizeof(float) };
                EmitChunk emit = [&](ReadonlyBytes data, bool) -> ErrorOr<void> {
                    EncodedChunk chunk;
                    chunk.data = TRY(ByteBuffer::copy(data));
                    chunk.is_key = true;
                    chunk.timestamp_us = audio_encoder->frame_timestamp_us();
                    chunk.duration_us = audio_encoder->frame_duration_us();
                    chunk.description = TRY(take_description());
                    send_chunk(move(chunk));
                    return {};
                };
                return audio_encoder->encode(samples, audio.frame_count, audio.timestamp_us, emit);
            },
            [&](FlushJob& flush) -> ErrorOr<void> {
                if (audio_encoder) {
                    EmitChunk emit = [&](ReadonlyBytes data, bool) -> ErrorOr<void> {
                        EncodedChunk chunk;
                        chunk.data = TRY(ByteBuffer::copy(data));
                        chunk.is_key = true;
                        chunk.timestamp_us = audio_encoder->frame_timestamp_us();
                        chunk.duration_us = audio_encoder->frame_duration_us();
                        chunk.description = TRY(take_description());
                        send_chunk(move(chunk));
                        return {};
                    };
                    TRY(audio_encoder->flush(emit));
                }
                // NB: libvpx holds no picture back without a lag, so a flush of video has nothing to hand out.
                post_to_creating_thread(*this, m_state->event_loop, [flush_id = flush.flush_id](WebCodecsEncoder& encoder) {
                    if (!encoder.m_state->callbacks_are_dropped && encoder.m_state->callbacks.on_flushed)
                        encoder.m_state->callbacks.on_flushed(flush_id);
                });
                return {};
            });
        if (result.is_error()) {
            report_error(false, ByteString::formatted("Encoding failed: {}", result.error()));
            return;
        }
    }
}

}
