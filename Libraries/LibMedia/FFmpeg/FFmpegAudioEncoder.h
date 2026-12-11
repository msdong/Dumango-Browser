/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/ByteBuffer.h>
#include <AK/NonnullOwnPtr.h>
#include <AK/Optional.h>
#include <AK/Time.h>
#include <LibMedia/Export.h>
#include <LibMediaCodecs/AudioBlock.h>
#include <LibMediaCodecs/CodecID.h>
#include <LibMediaCodecs/DecoderError.h>
#include <LibMediaCodecs/FFmpeg/FFmpegForward.h>

namespace Media::FFmpeg {

// Feed PCM via receive_pcm_data, then drain encoded packets via write_next_packet until it reports NeedsMoreInput.
class MEDIA_API FFmpegAudioEncoder final {
    AK_ALLOC_WITH_KMALLOC;

public:
    struct Packet {
        ByteBuffer data;
        AK::Duration timestamp;
        AK::Duration duration;
    };

    // Settings of the codec beyond the bitrate, each of which keeps the codec's default when unset.
    struct Options {
        // The length of a packet, for Opus.
        Optional<double> frame_duration_ms;
        Optional<int> compression_level;
        // For Opus: the expected packet loss, in-band forward error correction and discontinuous transmission.
        Optional<int> packet_loss_percentage;
        Optional<bool> in_band_fec;
        Optional<bool> discontinuous_transmission;
        // For Opus: 2048 for voice over IP, 2049 for audio, and 2051 for low delay, as libopus numbers them.
        Optional<int> opus_application;
        Optional<bool> constant_bitrate;
    };

    static DecoderErrorOr<NonnullOwnPtr<FFmpegAudioEncoder>> try_create(CodecID, Audio::SampleSpecification const&, int bitrate, Options const& = {});
    FFmpegAudioEncoder(FFmpegFunctions const&, AVCodecContext*, AVPacket*, AVFrame*);
    ~FFmpegAudioEncoder();

    int frame_size() const;
    // The codec's setup bytes, such as the OpusHead of Opus, which a container carries ahead of the packets.
    ReadonlyBytes extradata() const;
    // How many samples the decoder discards at the start (the pre-skip of Opus).
    int initial_padding() const;

    DecoderErrorOr<void> receive_pcm_data(AK::Duration timestamp, AudioBlock const& block);
    // Audio of the encoder's sample specification as interleaved 32-bit floats, for frames beyond what an AudioBlock
    // holds.
    DecoderErrorOr<void> receive_interleaved_pcm_data(AK::Duration timestamp, ReadonlySpan<float> samples, size_t frame_count);
    DecoderErrorOr<bool> write_next_packet(Packet& out);
    void signal_end_of_stream();
    void flush();

private:
    FFmpegFunctions const& m_functions;
    AVCodecContext* m_codec_context;
    AVPacket* m_packet;
    AVFrame* m_frame;
};

}
