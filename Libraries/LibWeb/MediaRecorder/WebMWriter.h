/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/ByteBuffer.h>
#include <AK/Optional.h>
#include <AK/Types.h>
#include <AK/kmalloc.h>
#include <LibGfx/Size.h>

namespace Web::MediaRecorder {

// Writes a live WebM stream, as MediaRecorder hands it out: a header with the tracks, then clusters of blocks, all
// of unknown size, so each piece can be handed to the page as soon as it is written.
class WebMWriter {
    AK_ALLOC_WITH_KMALLOC;

public:
    struct AudioTrack {
        u32 sample_rate { 48000 };
        u8 channels { 2 };
        ByteBuffer opus_head;
        u64 codec_delay_ns { 0 };
    };
    struct VideoTrack {
        Gfx::IntSize size;
    };

    WebMWriter(Optional<AudioTrack>, Optional<VideoTrack>);

    // The EBML header, the segment start and the tracks. Comes first, once.
    ErrorOr<void> write_header();

    // A frame of a track at a time from the start of the recording. Frames of a track must come in order; the two
    // tracks may interleave loosely.
    ErrorOr<void> write_audio_frame(ReadonlyBytes, i64 timestamp_ms);
    ErrorOr<void> write_video_frame(ReadonlyBytes, i64 timestamp_ms, bool is_keyframe);

    // What has been written since the last call.
    ByteBuffer take_written_bytes();
    bool has_written_bytes() const { return !m_output.is_empty(); }

    u64 audio_track_number() const { return m_audio.has_value() ? 1 : 0; }
    u64 video_track_number() const { return m_video.has_value() ? (m_audio.has_value() ? 2 : 1) : 0; }

private:
    ErrorOr<void> write_block(u64 track_number, ReadonlyBytes, i64 timestamp_ms, bool is_keyframe);
    ErrorOr<void> start_cluster(i64 timestamp_ms);

    Optional<AudioTrack> m_audio;
    Optional<VideoTrack> m_video;
    ByteBuffer m_output;
    Optional<i64> m_cluster_timestamp_ms;
    i64 m_last_video_keyframe_cluster_ms { 0 };
};

}
