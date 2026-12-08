/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/ByteBuffer.h>
#include <AK/OwnPtr.h>
#include <AK/Time.h>
#include <AK/Utf16String.h>
#include <AK/Vector.h>
#include <LibGC/Function.h>
#include <LibWeb/Bindings/MediaRecorder.h>
#include <LibWeb/DOM/EventTarget.h>
#include <LibWeb/Forward.h>
#include <LibWeb/MediaCapture/MediaStreamTrack.h>
#include <LibWeb/WebIDL/ExceptionOr.h>

namespace Media::FFmpeg {

class FFmpegAudioEncoder;

}

namespace Web::WebRTC {

class VP8Encoder;

}

namespace Web::MediaRecorder {

class WebMWriter;

using MediaRecorderOptions = Bindings::MediaRecorderOptions;
using RecordingState = Bindings::RecordingState;
using BitrateMode = Bindings::BitrateMode;

// https://w3c.github.io/mediacapture-record/#mediarecorder-api
// Records into WebM: Opus for audio, and VP8 for video where the browser has libvpx.
class MediaRecorder final : public DOM::EventTarget {
    WEB_WRAPPABLE(MediaRecorder, DOM::EventTarget);
    GC_DECLARE_ALLOCATOR(MediaRecorder);

public:
    static WebIDL::ExceptionOr<GC::Ref<MediaRecorder>> create_for_constructor(JS::Object& relevant_global_object, GC::Ref<MediaCapture::MediaStream>, MediaRecorderOptions const& = {});
    virtual ~MediaRecorder() override;

    static bool is_type_supported(Utf16String const& type);

    GC::Ref<MediaCapture::MediaStream> stream() const { return m_stream; }
    Utf16String const& mime_type() const { return m_mime_type; }
    RecordingState state() const { return m_state; }
    u32 video_bits_per_second() const { return m_video_bits_per_second; }
    u32 audio_bits_per_second() const { return m_audio_bits_per_second; }
    BitrateMode audio_bitrate_mode() const { return m_audio_bitrate_mode; }

    WebIDL::ExceptionOr<void> start(Optional<u32> timeslice);
    void stop();
    WebIDL::ExceptionOr<void> pause();
    WebIDL::ExceptionOr<void> resume();
    WebIDL::ExceptionOr<void> request_data();

    WebIDL::CallbackType* onstart();
    void set_onstart(WebIDL::CallbackType*);
    WebIDL::CallbackType* onstop();
    void set_onstop(WebIDL::CallbackType*);
    WebIDL::CallbackType* ondataavailable();
    void set_ondataavailable(WebIDL::CallbackType*);
    WebIDL::CallbackType* onpause();
    void set_onpause(WebIDL::CallbackType*);
    WebIDL::CallbackType* onresume();
    void set_onresume(WebIDL::CallbackType*);
    WebIDL::CallbackType* onerror();
    void set_onerror(WebIDL::CallbackType*);

    virtual GC::Ptr<Bindings::Wrappable> relevant_global_impl() const override { return m_global_object; }

    // Called on the main thread with 20 ms of 48 kHz stereo audio from the recorded audio track.
    void audio_frames_arrived(u64 generation, Vector<float> interleaved_samples);

private:
    MediaRecorder(GC::Ref<DOM::EventTarget> global_object, GC::Ref<MediaCapture::MediaStream>, MediaRecorderOptions const&);

    virtual void visit_edges(Cell::Visitor&) override;
    virtual void finalize() override;

    JS::Realm& relevant_realm() const;
    JS::Object& relevant_global_object() const;

    Utf16String chosen_mime_type() const;
    bool records_video() const;

    ErrorOr<void> start_gathering();
    void stop_gathering();
    void inactivate();
    void deliver_collected_data(bool even_if_empty);
    template<typename Callable, typename... Values>
    void queue_a_task(GC::CaptureList<Values...>&&, Callable&&);
    void fire_blob_event(ByteBuffer);
    void fire_error_event(FlyString const& error_name, Utf16String message);
    void fail_with_error(FlyString const& error_name, Utf16String message);
    void tick();

    void video_frame_arrived();
    ErrorOr<void> encode_audio(Vector<float> const& samples);
    ErrorOr<void> drain_audio_encoder();
    void collect_written_bytes();

    i64 elapsed_ms() const;

    GC::Ref<DOM::EventTarget> m_global_object;
    GC::Ref<MediaCapture::MediaStream> m_stream;
    Utf16String m_constrained_mime_type;
    Utf16String m_mime_type;
    RecordingState m_state { RecordingState::Inactive };
    u32 m_constrained_video_bits_per_second { 0 };
    u32 m_constrained_audio_bits_per_second { 0 };
    u32 m_video_bits_per_second { 0 };
    u32 m_audio_bits_per_second { 0 };
    BitrateMode m_audio_bitrate_mode { BitrateMode::Variable };

    // The recording in progress.
    u64 m_id { 0 };
    u64 m_generation { 0 };
    Optional<u32> m_timeslice;
    MonotonicTime m_started_at { MonotonicTime::now() };
    MonotonicTime m_last_delivery { MonotonicTime::now() };
    AK::Duration m_paused_duration;
    Optional<MonotonicTime> m_paused_at;
    Vector<GC::Ref<MediaCapture::MediaStreamTrack>> m_recorded_track_set;
    GC::Ptr<MediaCapture::MediaStreamTrack> m_audio_track;
    GC::Ptr<MediaCapture::MediaStreamTrack> m_video_track;
    RefPtr<MediaCapture::AudioFrameSink> m_audio_sink;
    GC::Ptr<GC::Function<void()>> m_video_observer;
    GC::Ptr<Platform::Timer> m_tick_timer;
    OwnPtr<WebMWriter> m_writer;
    OwnPtr<Media::FFmpeg::FFmpegAudioEncoder> m_audio_encoder;
    OwnPtr<WebRTC::VP8Encoder> m_video_encoder;
    Optional<i64> m_audio_base_ms;
    u64 m_audio_samples_since_base { 0 };
    Optional<MonotonicTime> m_last_video_frame_at;
    bool m_needs_video_keyframe { true };
    i64 m_last_video_keyframe_ms { 0 };
    ByteBuffer m_collected;
};

}
