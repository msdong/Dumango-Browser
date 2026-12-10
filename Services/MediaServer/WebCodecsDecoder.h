/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/AtomicRefCounted.h>
#include <AK/ByteBuffer.h>
#include <AK/ConditionVariable.h>
#include <AK/Function.h>
#include <AK/Mutex.h>
#include <AK/Queue.h>
#include <AK/Time.h>
#include <AK/Variant.h>
#include <LibCore/AnonymousBuffer.h>
#include <LibCore/Forward.h>
#include <LibMediaCodecs/CodecID.h>
#include <LibMediaCodecs/DecoderError.h>
#include <LibThreading/Forward.h>

namespace MediaServer {

// A decoder that a page made with WebCodecs' VideoDecoder or AudioDecoder, https://w3c.github.io/webcodecs/. Its
// decoding runs on a thread of its own, in the order the page queued the work, and what it produces goes to the
// callbacks on the thread that created it.
class WebCodecsDecoder final : public AtomicRefCounted<WebCodecsDecoder> {
public:
    enum class Kind : u8 {
        Video,
        Audio,
    };

    struct Configuration {
        Kind kind { Kind::Video };
        ByteString codec;
        ByteBuffer description;
        // For audio only.
        u32 sample_rate { 0 };
        u32 channel_count { 0 };
        // For video only: each picture comes out as soon as it is decoded.
        bool low_latency { false };
    };

    // A decoded picture, tightly packed rows of 4-byte pixels in the given Gfx::BitmapFormat.
    struct DecodedVideoFrame {
        i64 timestamp_us { 0 };
        Optional<i64> duration_us;
        u32 width { 0 };
        u32 height { 0 };
        u8 bitmap_format { 0 };
        Core::AnonymousBuffer pixels;
    };

    // Decoded audio as 32-bit floats, one channel after another.
    struct DecodedAudio {
        i64 timestamp_us { 0 };
        u32 sample_rate { 0 };
        u32 channel_count { 0 };
        u32 frame_count { 0 };
        Core::AnonymousBuffer planar_samples;
    };

    struct Callbacks {
        Function<void(DecodedVideoFrame)> on_video_frame;
        Function<void(DecodedAudio)> on_audio;
        // A chunk was handed to the codec.
        Function<void()> on_chunk_consumed;
        // A flush ended, or with the ID 0, the decoder was created.
        Function<void(u64 flush_id)> on_flushed;
        // The decoder cannot go on: `is_not_supported` tells a configuration it cannot decode apart from data that
        // failed to decode.
        Function<void(bool is_not_supported, ByteString message)> on_error;
    };

    static NonnullRefPtr<WebCodecsDecoder> create(Configuration, Callbacks);
    ~WebCodecsDecoder();

    void decode(ByteBuffer data, i64 timestamp_us, Optional<i64> duration_us, bool is_key);
    void flush(u64 flush_id);
    // Stops the decoding thread, after which no callback runs.
    void close();

    // The most a page may queue before it hears back, which bounds the memory a page can make the server hold.
    static constexpr size_t MAXIMUM_QUEUED_JOBS = 1024;

private:
    struct DecodeJob {
        ByteBuffer data;
        i64 timestamp_us { 0 };
        Optional<i64> duration_us;
        bool is_key { false };
    };
    struct FlushJob {
        u64 flush_id { 0 };
    };
    using Job = Variant<DecodeJob, FlushJob>;

    WebCodecsDecoder(Configuration, Callbacks);

    void enqueue(Job);
    void run();
    void report_error(bool is_not_supported, ByteString message);

    struct State;
    NonnullOwnPtr<State> m_state;
};

}
