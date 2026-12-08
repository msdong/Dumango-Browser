/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/BitCast.h>
#include <LibWeb/MediaRecorder/WebMWriter.h>

namespace Web::MediaRecorder {

// https://www.matroska.org/technical/elements.html
namespace ElementID {
static constexpr u32 EBML = 0x1A45DFA3;
static constexpr u32 EBMLVersion = 0x4286;
static constexpr u32 EBMLReadVersion = 0x42F7;
static constexpr u32 EBMLMaxIDLength = 0x42F2;
static constexpr u32 EBMLMaxSizeLength = 0x42F3;
static constexpr u32 DocType = 0x4282;
static constexpr u32 DocTypeVersion = 0x4287;
static constexpr u32 DocTypeReadVersion = 0x4285;
static constexpr u32 Segment = 0x18538067;
static constexpr u32 Info = 0x1549A966;
static constexpr u32 TimestampScale = 0x2AD7B1;
static constexpr u32 MuxingApp = 0x4D80;
static constexpr u32 WritingApp = 0x5741;
static constexpr u32 Tracks = 0x1654AE6B;
static constexpr u32 TrackEntry = 0xAE;
static constexpr u32 TrackNumber = 0xD7;
static constexpr u32 TrackUID = 0x73C5;
static constexpr u32 TrackType = 0x83;
static constexpr u32 CodecID = 0x86;
static constexpr u32 CodecPrivate = 0x63A2;
static constexpr u32 CodecDelay = 0x56AA;
static constexpr u32 SeekPreRoll = 0x56BB;
static constexpr u32 Video = 0xE0;
static constexpr u32 PixelWidth = 0xB0;
static constexpr u32 PixelHeight = 0xBA;
static constexpr u32 Audio = 0xE1;
static constexpr u32 SamplingFrequency = 0xB5;
static constexpr u32 Channels = 0x9F;
static constexpr u32 Cluster = 0x1F43B675;
static constexpr u32 Timestamp = 0xE7;
static constexpr u32 SimpleBlock = 0xA3;
}

// A size of all ones in eight bytes says the size is unknown, which a live stream uses for its segment and clusters.
static constexpr u8 unknown_size[] = { 0x01, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF };

// Keeps each cluster's block offsets inside the 16-bit signed range, with room to spare.
static constexpr i64 maximum_cluster_duration_ms = 30'000;
// A new keyframe of the video starts a new cluster once the current one is this old, so a player can seek.
static constexpr i64 keyframe_cluster_duration_ms = 2'000;

static ErrorOr<void> write_id(ByteBuffer& out, u32 id)
{
    if (id > 0xFFFFFF)
        TRY(out.try_append(static_cast<u8>(id >> 24)));
    if (id > 0xFFFF)
        TRY(out.try_append(static_cast<u8>(id >> 16)));
    if (id > 0xFF)
        TRY(out.try_append(static_cast<u8>(id >> 8)));
    return out.try_append(static_cast<u8>(id));
}

static ErrorOr<void> write_size(ByteBuffer& out, u64 size)
{
    // A variable-size integer: as many leading zero bits as extra bytes, then a marker bit. All ones is reserved.
    for (u8 length = 1; length <= 8; ++length) {
        if (size < (1ull << (7 * length)) - 1) {
            for (u8 i = 0; i < length; ++i) {
                u8 byte = static_cast<u8>(size >> (8 * (length - 1 - i)));
                if (i == 0)
                    byte |= static_cast<u8>(0x80 >> (length - 1));
                TRY(out.try_append(byte));
            }
            return {};
        }
    }
    return Error::from_string_literal("EBML element too large");
}

static ErrorOr<void> write_element(ByteBuffer& out, u32 id, ReadonlyBytes data)
{
    TRY(write_id(out, id));
    TRY(write_size(out, data.size()));
    return out.try_append(data);
}

static ErrorOr<void> write_uint(ByteBuffer& out, u32 id, u64 value)
{
    u8 bytes[8];
    size_t length = 1;
    while (length < 8 && (value >> (8 * length)) != 0)
        ++length;
    for (size_t i = 0; i < length; ++i)
        bytes[i] = static_cast<u8>(value >> (8 * (length - 1 - i)));
    return write_element(out, id, { bytes, length });
}

static ErrorOr<void> write_float(ByteBuffer& out, u32 id, double value)
{
    auto bits = bit_cast<u64>(value);
    u8 bytes[8];
    for (size_t i = 0; i < 8; ++i)
        bytes[i] = static_cast<u8>(bits >> (8 * (7 - i)));
    return write_element(out, id, { bytes, 8 });
}

static ErrorOr<void> write_string(ByteBuffer& out, u32 id, StringView value)
{
    return write_element(out, id, value.bytes());
}

static ErrorOr<void> write_master(ByteBuffer& out, u32 id, ByteBuffer const& children)
{
    return write_element(out, id, children.bytes());
}

WebMWriter::WebMWriter(Optional<AudioTrack> audio, Optional<VideoTrack> video)
    : m_audio(move(audio))
    , m_video(move(video))
{
}

ErrorOr<void> WebMWriter::write_header()
{
    ByteBuffer ebml;
    TRY(write_uint(ebml, ElementID::EBMLVersion, 1));
    TRY(write_uint(ebml, ElementID::EBMLReadVersion, 1));
    TRY(write_uint(ebml, ElementID::EBMLMaxIDLength, 4));
    TRY(write_uint(ebml, ElementID::EBMLMaxSizeLength, 8));
    TRY(write_string(ebml, ElementID::DocType, "webm"sv));
    TRY(write_uint(ebml, ElementID::DocTypeVersion, 4));
    TRY(write_uint(ebml, ElementID::DocTypeReadVersion, 2));
    TRY(write_master(m_output, ElementID::EBML, ebml));

    TRY(write_id(m_output, ElementID::Segment));
    TRY(m_output.try_append(unknown_size, sizeof(unknown_size)));

    ByteBuffer info;
    TRY(write_uint(info, ElementID::TimestampScale, 1'000'000));
    TRY(write_string(info, ElementID::MuxingApp, "Dumango Browser"sv));
    TRY(write_string(info, ElementID::WritingApp, "Dumango Browser"sv));
    TRY(write_master(m_output, ElementID::Info, info));

    ByteBuffer tracks;
    if (m_audio.has_value()) {
        ByteBuffer entry;
        TRY(write_uint(entry, ElementID::TrackNumber, audio_track_number()));
        TRY(write_uint(entry, ElementID::TrackUID, audio_track_number()));
        TRY(write_uint(entry, ElementID::TrackType, 2));
        TRY(write_string(entry, ElementID::CodecID, "A_OPUS"sv));
        TRY(write_element(entry, ElementID::CodecPrivate, m_audio->opus_head.bytes()));
        TRY(write_uint(entry, ElementID::CodecDelay, m_audio->codec_delay_ns));
        // Opus needs 80 ms of audio before a seek target to converge.
        TRY(write_uint(entry, ElementID::SeekPreRoll, 80'000'000));
        ByteBuffer audio;
        TRY(write_float(audio, ElementID::SamplingFrequency, m_audio->sample_rate));
        TRY(write_uint(audio, ElementID::Channels, m_audio->channels));
        TRY(write_master(entry, ElementID::Audio, audio));
        TRY(write_master(tracks, ElementID::TrackEntry, entry));
    }
    if (m_video.has_value()) {
        ByteBuffer entry;
        TRY(write_uint(entry, ElementID::TrackNumber, video_track_number()));
        TRY(write_uint(entry, ElementID::TrackUID, video_track_number()));
        TRY(write_uint(entry, ElementID::TrackType, 1));
        TRY(write_string(entry, ElementID::CodecID, "V_VP8"sv));
        ByteBuffer video;
        TRY(write_uint(video, ElementID::PixelWidth, static_cast<u64>(m_video->size.width())));
        TRY(write_uint(video, ElementID::PixelHeight, static_cast<u64>(m_video->size.height())));
        TRY(write_master(entry, ElementID::Video, video));
        TRY(write_master(tracks, ElementID::TrackEntry, entry));
    }
    TRY(write_master(m_output, ElementID::Tracks, tracks));
    return {};
}

ErrorOr<void> WebMWriter::start_cluster(i64 timestamp_ms)
{
    TRY(write_id(m_output, ElementID::Cluster));
    TRY(m_output.try_append(unknown_size, sizeof(unknown_size)));
    TRY(write_uint(m_output, ElementID::Timestamp, static_cast<u64>(max<i64>(0, timestamp_ms))));
    m_cluster_timestamp_ms = max<i64>(0, timestamp_ms);
    return {};
}

ErrorOr<void> WebMWriter::write_block(u64 track_number, ReadonlyBytes data, i64 timestamp_ms, bool is_keyframe)
{
    timestamp_ms = max<i64>(0, timestamp_ms);
    bool needs_cluster = !m_cluster_timestamp_ms.has_value();
    if (!needs_cluster) {
        auto offset = timestamp_ms - *m_cluster_timestamp_ms;
        needs_cluster = offset >= maximum_cluster_duration_ms || offset < -30'000;
        // Video players seek to clusters, so a cluster starts with a keyframe when there is video.
        if (track_number == video_track_number() && is_keyframe && offset >= keyframe_cluster_duration_ms)
            needs_cluster = true;
    }
    if (needs_cluster)
        TRY(start_cluster(timestamp_ms));

    auto relative = static_cast<i16>(clamp<i64>(timestamp_ms - *m_cluster_timestamp_ms, -32768, 32767));
    ByteBuffer block;
    TRY(write_size(block, track_number));
    TRY(block.try_append(static_cast<u8>(static_cast<u16>(relative) >> 8)));
    TRY(block.try_append(static_cast<u8>(static_cast<u16>(relative) & 0xFF)));
    TRY(block.try_append(static_cast<u8>(is_keyframe ? 0x80 : 0x00)));
    TRY(block.try_append(data));
    return write_master(m_output, ElementID::SimpleBlock, block);
}

ErrorOr<void> WebMWriter::write_audio_frame(ReadonlyBytes data, i64 timestamp_ms)
{
    VERIFY(m_audio.has_value());
    // Every Opus packet stands on its own.
    return write_block(audio_track_number(), data, timestamp_ms, true);
}

ErrorOr<void> WebMWriter::write_video_frame(ReadonlyBytes data, i64 timestamp_ms, bool is_keyframe)
{
    VERIFY(m_video.has_value());
    return write_block(video_track_number(), data, timestamp_ms, is_keyframe);
}

ByteBuffer WebMWriter::take_written_bytes()
{
    return move(m_output);
}

}
