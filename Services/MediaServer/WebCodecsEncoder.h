/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/AtomicRefCounted.h>
#include <AK/ByteBuffer.h>
#include <AK/ByteString.h>
#include <AK/Function.h>
#include <AK/NonnullOwnPtr.h>
#include <AK/Optional.h>
#include <AK/Variant.h>
#include <LibCore/AnonymousBuffer.h>
#include <LibThreading/Forward.h>

namespace MediaServer {

// An encoder that a page made with WebCodecs' VideoEncoder or AudioEncoder, https://w3c.github.io/webcodecs/. Its
// encoding runs on a thread of its own, in the order the page queued the work, and what it produces goes to the
// callbacks on the thread that created it.
class WebCodecsEncoder final : public AtomicRefCounted<WebCodecsEncoder> {
public:
    enum class Kind : u8 {
        Video,
        Audio,
    };

    enum class BitrateMode : u8 {
        Variable,
        Constant,
    };

    struct Configuration {
        Kind kind { Kind::Video };
        ByteString codec;
        // The bits per second the encoder aims at, or 0 for the codec's default.
        u64 bitrate { 0 };
        BitrateMode bitrate_mode { BitrateMode::Variable };

        // For video only.
        u32 width { 0 };
        u32 height { 0 };
        double framerate { 0 };
        bool realtime { false };

        // For audio only.
        u32 sample_rate { 0 };
        u32 channel_count { 0 };
        // The Opus options of https://w3c.github.io/webcodecs/opus_codec_registration.html.
        u32 opus_frame_duration_us { 20000 };
        u32 opus_complexity { 9 };
        u32 opus_packet_loss_percentage { 0 };
        bool opus_in_band_fec { false };
        bool opus_discontinuous_transmission { false };
        // 0 for "voip", 1 for "audio" and 2 for "lowdelay".
        u8 opus_application { 1 };
    };

    struct EncodedChunk {
        ByteBuffer data;
        bool is_key { false };
        i64 timestamp_us { 0 };
        Optional<i64> duration_us;
        // The codec's setup bytes, such as the OpusHead of Opus, with the first chunk of the encoder.
        Optional<ByteBuffer> description;
    };

    struct Callbacks {
        Function<void(EncodedChunk)> on_chunk;
        // A picture or audio was handed to the codec.
        Function<void()> on_input_consumed;
        // A flush ended, or with the ID 0, the encoder was created.
        Function<void(u64 flush_id)> on_flushed;
        // The encoder cannot go on: `is_not_supported` tells a configuration it cannot encode apart from data that
        // failed to encode.
        Function<void(bool is_not_supported, ByteString message)> on_error;
    };

    // Whether the codec string names a codec of this build, which the page's process checked to be well formed.
    static bool supports_codec(StringView codec);

    static NonnullRefPtr<WebCodecsEncoder> create(Configuration, Callbacks);
    ~WebCodecsEncoder();

    // A picture as tightly packed rows of blue, green, red and alpha bytes, which the encoder scales to the configured
    // size.
    void encode_video(Core::AnonymousBuffer pixels, u32 width, u32 height, i64 timestamp_us, Optional<i64> duration_us, bool key_frame);
    // Audio as 32-bit floats, one channel after another.
    void encode_audio(ByteBuffer planar_samples, u32 sample_rate, u32 channel_count, u32 frame_count, i64 timestamp_us);
    void flush(u64 flush_id);
    // Stops the encoding thread, after which no callback runs.
    void close();

    // The most a page may queue before it hears back, which bounds the memory a page can make the server hold.
    static constexpr size_t MAXIMUM_QUEUED_JOBS = 256;

    struct VideoJob {
        Core::AnonymousBuffer pixels;
        u32 width { 0 };
        u32 height { 0 };
        i64 timestamp_us { 0 };
        Optional<i64> duration_us;
        bool key_frame { false };
    };
    struct AudioJob {
        ByteBuffer planar_samples;
        u32 sample_rate { 0 };
        u32 channel_count { 0 };
        u32 frame_count { 0 };
        i64 timestamp_us { 0 };
    };
    struct FlushJob {
        u64 flush_id { 0 };
    };
    using Job = Variant<VideoJob, AudioJob, FlushJob>;

private:
    WebCodecsEncoder(Configuration, Callbacks);

    void enqueue(Job);
    void run();
    void report_error(bool is_not_supported, ByteString message);
    void send_chunk(EncodedChunk);

    struct State;
    NonnullOwnPtr<State> m_state;
};

}
