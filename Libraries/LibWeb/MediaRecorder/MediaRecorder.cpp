/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/HashMap.h>
#include <LibCore/EventLoop.h>
#include <LibGC/Heap.h>
#include <LibGC/Root.h>
#include <LibJS/Runtime/Realm.h>
#include <LibMedia/FFmpeg/FFmpegAudioConverter.h>
#include <LibMedia/FFmpeg/FFmpegAudioEncoder.h>
#include <LibMediaCodecs/AudioBlock.h>
#include <LibMediaCodecs/CodecID.h>
#include <LibWeb/Bindings/Wrappable.h>
#include <LibWeb/Bindings/WrapperWorld.h>
#include <LibWeb/DOM/Document.h>
#include <LibWeb/FileAPI/Blob.h>
#include <LibWeb/HTML/ErrorEvent.h>
#include <LibWeb/HTML/EventLoop/EventLoop.h>
#include <LibWeb/HTML/EventNames.h>
#include <LibWeb/HTML/Scripting/Environments.h>
#include <LibWeb/HTML/Window.h>
#include <LibWeb/HTML/WindowOrWorkerGlobalScope.h>
#include <LibWeb/HighResolutionTime/TimeOrigin.h>
#include <LibWeb/MediaCapture/MediaStream.h>
#include <LibWeb/MediaCapture/MediaStreamTrack.h>
#include <LibWeb/MediaRecorder/BlobEvent.h>
#include <LibWeb/MediaRecorder/MediaRecorder.h>
#include <LibWeb/MediaRecorder/WebMWriter.h>
#include <LibWeb/Platform/Timer.h>
#include <LibWeb/WebIDL/DOMException.h>
#include <LibWeb/WebRTC/VPXCodec.h>
#include <LibWebCommon/MimeSniff/MimeType.h>

namespace Web::MediaRecorder {

GC_DEFINE_ALLOCATOR(MediaRecorder);

static constexpr u32 sample_rate = 48000;
static constexpr size_t channel_count = 2;
static constexpr size_t frames_per_packet = 960; // 20 ms of Opus.
static constexpr u32 default_audio_bits_per_second = 128'000;
static constexpr u32 default_video_bits_per_second = 2'500'000;
static constexpr u32 video_frame_rate = 30;
// The page hears of a timeslice no sooner than this, like in other browsers.
static constexpr u32 minimum_timeslice_ms = 10;
// Audio the producer has handed over but the main thread has not encoded yet. Recording keeps every frame, so this
// only stops a stalled page from piling up memory (about five seconds).
static constexpr size_t maximum_pending_audio_frames = 250;

// The recorders that are recording, by id. A recording keeps its recorder alive, as the page may drop every reference
// to it and still expect its events. Only touched on the main thread.
static HashMap<u64, GC::Root<MediaRecorder>>& recording_recorders()
{
    static HashMap<u64, GC::Root<MediaRecorder>> recorders;
    return recorders;
}

static u64 s_next_recorder_id = 1;

struct AudioProducerState : public AtomicRefCounted<AudioProducerState> {
    OwnPtr<Media::FFmpeg::FFmpegAudioConverter> converter;
    u64 source_frames { 0 };
    Vector<float> accumulator;
    Atomic<size_t> pending_frames { 0 };
};

struct ParsedType {
    bool is_video { false };
    bool wants_opus { false };
    bool wants_vp8 { false };
    bool has_codecs { false };
};

static Optional<ParsedType> parse_supported_type(Utf16String const& type)
{
    auto mime_type = MimeSniff::MimeType::parse(type.utf16_view());
    if (!mime_type.has_value())
        return {};
    ParsedType parsed;
    if (mime_type->type() == "video"sv && mime_type->subtype() == "webm"sv)
        parsed.is_video = true;
    else if (!(mime_type->type() == "audio"sv && mime_type->subtype() == "webm"sv))
        return {};

    if (auto codecs = mime_type->parameters().get("codecs"sv); codecs.has_value()) {
        parsed.has_codecs = true;
        for (auto codec : codecs->bytes_as_string_view().split_view(',')) {
            codec = codec.trim_whitespace();
            if (codec.equals_ignoring_ascii_case("opus"sv)) {
                parsed.wants_opus = true;
            } else if (parsed.is_video && (codec.equals_ignoring_ascii_case("vp8"sv) || codec.equals_ignoring_ascii_case("vp8.0"sv))) {
                parsed.wants_vp8 = true;
            } else {
                return {};
            }
        }
    }
    if (parsed.is_video && !WebRTC::vpx_is_available())
        return {};
    return parsed;
}

// https://w3c.github.io/mediacapture-record/#is-type-supported
bool MediaRecorder::is_type_supported(Utf16String const& type)
{
    // 1. If type is an empty string, then return true.
    if (type.is_empty())
        return true;
    // 2. If type is not a valid MIME type string, then return false.
    // 3. If the MediaRecorder does not support the combination of media type/subtype, and container specified in type
    //    then return false.
    // 4. If type specifies a codec the MediaRecorder does not support, return false.
    return parse_supported_type(type).has_value();
}

// https://w3c.github.io/mediacapture-record/#dom-mediarecorder-mediarecorder
WebIDL::ExceptionOr<GC::Ref<MediaRecorder>> MediaRecorder::create_for_constructor(JS::Object& relevant_global_object, GC::Ref<MediaCapture::MediaStream> stream, MediaRecorderOptions const& options)
{
    // 3. Let type be options' mimeType.
    // 4. If invoking is type supported with type and the value true returns false, throw a NotSupportedError.
    if (!is_type_supported(options.mime_type))
        return WebIDL::NotSupportedError::create(Utf16String::formatted("MediaRecorder cannot record {}", options.mime_type));

    auto* global_scope = HTML::window_or_worker_global_scope_from_global_object(relevant_global_object);
    VERIFY(global_scope);
    return GC::Heap::the().allocate<MediaRecorder>(global_scope->this_impl(), stream, options);
}

MediaRecorder::MediaRecorder(GC::Ref<DOM::EventTarget> global_object, GC::Ref<MediaCapture::MediaStream> stream, MediaRecorderOptions const& options)
    : m_global_object(global_object)
    , m_stream(stream)
{
    // 5. ... 10. Initialize recorder's slots from options.
    m_constrained_mime_type = options.mime_type;
    m_mime_type = options.mime_type;
    m_audio_bitrate_mode = options.audio_bitrate_mode;

    // If bitsPerSecond is given, it is split between the tracks, most of it for the video.
    if (options.bits_per_second.has_value()) {
        auto total = *options.bits_per_second;
        m_constrained_audio_bits_per_second = options.audio_bits_per_second.value_or(min<u32>(default_audio_bits_per_second, total / 10));
        m_constrained_video_bits_per_second = options.video_bits_per_second.value_or(total > m_constrained_audio_bits_per_second ? total - m_constrained_audio_bits_per_second : total);
    } else {
        m_constrained_audio_bits_per_second = options.audio_bits_per_second.value_or(default_audio_bits_per_second);
        m_constrained_video_bits_per_second = options.video_bits_per_second.value_or(default_video_bits_per_second);
    }
    // Opus takes 6 to 510 kb/s.
    m_constrained_audio_bits_per_second = clamp<u32>(m_constrained_audio_bits_per_second, 6'000, 510'000);
    m_constrained_video_bits_per_second = clamp<u32>(m_constrained_video_bits_per_second, 100'000, 20'000'000);
    m_audio_bits_per_second = m_constrained_audio_bits_per_second;
    m_video_bits_per_second = m_constrained_video_bits_per_second;
}

MediaRecorder::~MediaRecorder() = default;

void MediaRecorder::visit_edges(Cell::Visitor& visitor)
{
    Base::visit_edges(visitor);
    visitor.visit(m_global_object);
    visitor.visit(m_stream);
    visitor.visit(m_recorded_track_set);
    visitor.visit(m_audio_track);
    visitor.visit(m_video_track);
    visitor.visit(m_video_observer);
    visitor.visit(m_tick_timer);
}

void MediaRecorder::finalize()
{
    Base::finalize();
    if (m_audio_sink)
        m_audio_sink->deactivate();
}

JS::Realm& MediaRecorder::relevant_realm() const
{
    return HTML::relevant_realm(HTML::relevant_window_or_worker_global_scope(*m_global_object));
}

JS::Object& MediaRecorder::relevant_global_object() const
{
    return HTML::relevant_global_object(HTML::relevant_window_or_worker_global_scope(*m_global_object));
}

bool MediaRecorder::records_video() const
{
    if (!m_constrained_mime_type.is_empty()) {
        auto parsed = parse_supported_type(m_constrained_mime_type);
        if (!parsed.has_value() || !parsed->is_video)
            return false;
        if (parsed->has_codecs && !parsed->wants_vp8)
            return false;
    }
    return WebRTC::vpx_is_available() && !m_stream->get_video_tracks().is_empty();
}

Utf16String MediaRecorder::chosen_mime_type() const
{
    bool has_audio = m_audio_track != nullptr;
    bool has_video = m_video_track != nullptr;
    auto parsed = parse_supported_type(m_constrained_mime_type);
    bool video_container = has_video || (parsed.has_value() && parsed->is_video);
    StringBuilder builder;
    builder.append(video_container ? "video/webm"sv : "audio/webm"sv);
    if (has_video && has_audio)
        builder.append(";codecs=vp8,opus"sv);
    else if (has_video)
        builder.append(";codecs=vp8"sv);
    else if (has_audio)
        builder.append(";codecs=opus"sv);
    return Utf16String::from_utf8(builder.string_view());
}

i64 MediaRecorder::elapsed_ms() const
{
    auto now = m_paused_at.value_or(MonotonicTime::now());
    return ((now - m_started_at) - m_paused_duration).to_milliseconds();
}

template<typename Callable, typename... Values>
void MediaRecorder::queue_a_task(GC::CaptureList<Values...>&& captures, Callable&& steps)
{
    HTML::queue_global_task(HTML::Task::Source::DOMManipulation, relevant_global_object(),
        GC::create_function(heap(), move(captures), forward<Callable>(steps)));
}

// https://w3c.github.io/mediacapture-record/#fire-a-blob-event
void MediaRecorder::fire_blob_event(ByteBuffer bytes)
{
    auto blob = FileAPI::Blob::create(move(bytes), m_mime_type);
    BlobEventInit init { {}, blob, HighResolutionTime::current_high_resolution_time(relevant_global_object()) };
    dispatch_event(BlobEvent::create(HTML::EventNames::dataavailable, init, HighResolutionTime::current_high_resolution_time(relevant_global_object())));
}

// https://w3c.github.io/mediacapture-record/#fire-an-error-event
void MediaRecorder::fire_error_event(FlyString const& error_name, Utf16String message)
{
    auto& realm = relevant_realm();
    auto exception = WebIDL::DOMException::create(error_name, message);
    HTML::ErrorEventInit init {};
    init.message = message;
    init.error = Bindings::wrap(Bindings::host_defined_wrapper_world(realm), realm, exception);
    dispatch_event(HTML::ErrorEvent::create(HTML::EventNames::error, init, HighResolutionTime::current_high_resolution_time(relevant_global_object())));
}

// https://w3c.github.io/mediacapture-record/#inactivate-the-recorder
void MediaRecorder::inactivate()
{
    // 1. Set recorder's mimeType attribute to the value of the [[ConstrainedMimeType]] slot.
    m_mime_type = m_constrained_mime_type;
    // 2. Set recorder's state attribute to inactive.
    m_state = RecordingState::Inactive;
    // 3. Set recorder's videoBitsPerSecond and audioBitsPerSecond to their constrained values.
    m_video_bits_per_second = m_constrained_video_bits_per_second;
    m_audio_bits_per_second = m_constrained_audio_bits_per_second;
}

void MediaRecorder::fail_with_error(FlyString const& error_name, Utf16String message)
{
    if (m_state == RecordingState::Inactive)
        return;
    stop_gathering();
    auto bytes = move(m_collected);
    // The page sees the recorder stop at once; the events follow in a task.
    m_state = RecordingState::Inactive;
    queue_a_task(GC::captures(*this, error_name, move(message), move(bytes)), [](MediaRecorder& recorder, FlyString& error_name, Utf16String& message, ByteBuffer& bytes) {
        // 1. Inactivate the recorder with recorder.
        recorder.inactivate();
        // 2. Fire an error event at recorder.
        recorder.fire_error_event(error_name, move(message));
        // 3. Fire a blob event named dataavailable at recorder with blob.
        recorder.fire_blob_event(move(bytes));
        // 4. Fire an event named stop at recorder.
        recorder.dispatch_event(DOM::Event::create(HTML::EventNames::stop, HighResolutionTime::current_high_resolution_time(recorder.relevant_global_object())));
    });
}

// https://w3c.github.io/mediacapture-record/#dom-mediarecorder-start
WebIDL::ExceptionOr<void> MediaRecorder::start(Optional<u32> timeslice)
{
    // 1. Let recorder be the MediaRecorder object on which the method was invoked.
    // 2. Let stream be the value of recorder's stream attribute.
    // 3. Let tracks be the set of live tracks in stream's track set.
    // 4. If the value of recorder's state attribute is not inactive, throw an InvalidStateError.
    if (m_state != RecordingState::Inactive)
        return WebIDL::InvalidStateError::create("MediaRecorder is already recording"_utf16);

    // 5. If the isolation properties of stream disallow access from recorder, throw a SecurityError.
    // NB: Streams here are never isolated.

    // 6. If stream is inactive, throw a NotSupportedError.
    if (!m_stream->active())
        return WebIDL::NotSupportedError::create("The stream to record is inactive"_utf16);

    // 7. ... 13. Constrain the configuration to the type, the bitrates and the bitrate mode.
    m_audio_track = nullptr;
    m_video_track = nullptr;
    for (auto& track : m_stream->get_audio_tracks()) {
        if (track->track_ready_state() == MediaCapture::MediaStreamTrackState::Live) {
            m_audio_track = track;
            break;
        }
    }
    auto parsed = parse_supported_type(m_constrained_mime_type);
    bool audio_allowed = !parsed.has_value() || !parsed->has_codecs || parsed->wants_opus;
    if (!audio_allowed)
        m_audio_track = nullptr;
    if (records_video()) {
        for (auto& track : m_stream->get_video_tracks()) {
            if (track->track_ready_state() == MediaCapture::MediaStreamTrackState::Live) {
                m_video_track = track;
                break;
            }
        }
    }

    // 14. For each track in tracks, if the User Agent cannot record the track using the current configuration, then
    //     throw a NotSupportedError.
    if (!m_audio_track && !m_video_track) {
        if (!m_stream->get_video_tracks().is_empty() && !WebRTC::vpx_is_available())
            return WebIDL::NotSupportedError::create("This browser cannot record video"_utf16);
        return WebIDL::NotSupportedError::create("The stream has no track this MediaRecorder can record"_utf16);
    }

    // 15. Set recorder's state to recording.
    m_state = RecordingState::Recording;
    m_timeslice = timeslice.map([](u32 value) { return max(value, minimum_timeslice_ms); });
    m_recorded_track_set.clear();
    for (auto& track : m_stream->get_tracks())
        m_recorded_track_set.append(track);

    // 16. Run the following steps in parallel:
    if (auto result = start_gathering(); result.is_error()) {
        // If the UA cannot start recording, inactivate it and report the error.
        auto message = Utf16String::formatted("MediaRecorder could not start: {}", result.error());
        m_state = RecordingState::Inactive;
        queue_a_task(GC::captures(*this, move(message)), [](MediaRecorder& recorder, Utf16String& message) {
            recorder.inactivate();
            recorder.fire_error_event("NotSupportedError"_fly_string, move(message));
            recorder.dispatch_event(DOM::Event::create(HTML::EventNames::stop, HighResolutionTime::current_high_resolution_time(recorder.relevant_global_object())));
        });
        return {};
    }

    auto chosen = chosen_mime_type();
    queue_a_task(GC::captures(*this, move(chosen)), [](MediaRecorder& recorder, Utf16String& chosen) {
        // Once data is being gathered, set mimeType to the type in use and fire start.
        if (recorder.m_state == RecordingState::Inactive)
            return;
        recorder.m_mime_type = move(chosen);
        recorder.dispatch_event(DOM::Event::create(HTML::EventNames::start, HighResolutionTime::current_high_resolution_time(recorder.relevant_global_object())));
    });

    // 17. Return undefined.
    return {};
}

ErrorOr<void> MediaRecorder::start_gathering()
{
    m_id = s_next_recorder_id++;
    ++m_generation;
    m_started_at = MonotonicTime::now();
    m_last_delivery = m_started_at;
    m_paused_duration = {};
    m_paused_at = {};
    m_audio_base_ms = {};
    m_audio_samples_since_base = 0;
    m_last_video_frame_at = {};
    m_needs_video_keyframe = true;
    m_last_video_keyframe_ms = 0;
    m_collected.clear();

    Optional<WebMWriter::AudioTrack> audio_track;
    if (m_audio_track) {
        auto sample_spec = Audio::SampleSpecification(sample_rate, Audio::ChannelMap::stereo());
        auto encoder = Media::FFmpeg::FFmpegAudioEncoder::try_create(Media::CodecID::Opus, sample_spec, static_cast<int>(m_audio_bits_per_second));
        if (encoder.is_error())
            return Error::from_string_literal("the Opus encoder is unavailable");
        m_audio_encoder = encoder.release_value();

        WebMWriter::AudioTrack track;
        track.sample_rate = sample_rate;
        track.channels = channel_count;
        auto pre_skip = static_cast<u16>(max(0, m_audio_encoder->initial_padding()));
        auto extradata = m_audio_encoder->extradata();
        if (extradata.size() >= 19 && extradata.slice(0, 8) == "OpusHead"sv.bytes()) {
            track.opus_head = TRY(ByteBuffer::copy(extradata));
        } else {
            // https://www.rfc-editor.org/rfc/rfc7845#section-5.1
            u8 head[19] = { 'O', 'p', 'u', 's', 'H', 'e', 'a', 'd', 1, channel_count,
                static_cast<u8>(pre_skip & 0xFF), static_cast<u8>(pre_skip >> 8),
                static_cast<u8>(sample_rate & 0xFF), static_cast<u8>((sample_rate >> 8) & 0xFF), static_cast<u8>((sample_rate >> 16) & 0xFF), static_cast<u8>(sample_rate >> 24),
                0, 0, 0 };
            track.opus_head = TRY(ByteBuffer::copy(head, sizeof(head)));
        }
        track.codec_delay_ns = static_cast<u64>(pre_skip) * 1'000'000'000ull / sample_rate;
        audio_track = move(track);
    }

    Optional<WebMWriter::VideoTrack> video_track;
    if (m_video_track) {
        auto size = m_video_track->video_frame_size();
        if (!size.has_value()) {
            auto const& settings = m_video_track->get_settings();
            if (settings.width.has_value() && settings.height.has_value())
                size = Gfx::IntSize { static_cast<int>(*settings.width), static_cast<int>(*settings.height) };
        }
        video_track = WebMWriter::VideoTrack { size.value_or(Gfx::IntSize { 640, 480 }) };
    }

    m_writer = make<WebMWriter>(move(audio_track), move(video_track));
    TRY(m_writer->write_header());
    collect_written_bytes();

    recording_recorders().set(m_id, GC::make_root(*this));

    if (m_audio_track) {
        auto converter = Media::FFmpeg::FFmpegAudioConverter::try_create();
        if (converter.is_error() || converter.value()->set_output_sample_specification(Audio::SampleSpecification(sample_rate, Audio::ChannelMap::stereo())).is_error())
            return Error::from_string_literal("the audio converter is unavailable");
        auto producer = adopt_ref(*new AudioProducerState);
        producer->converter = converter.release_value();

        // The track's sink runs on the producer thread; encoding and everything the page sees happen on the main loop.
        auto main_loop_weak = Core::EventLoop::current_weak();
        auto sink = adopt_ref(*new MediaCapture::AudioFrameSink);
        sink->on_frames = [id = m_id, generation = m_generation, producer, main_loop_weak](float const* samples, size_t frame_count, u8 channels, u32 source_rate) {
            if (channels == 0 || frame_count == 0 || source_rate == 0)
                return;
            auto block_capacity = Media::AudioBlock::max_frame_count(channel_count);
            for (size_t offset = 0; offset < frame_count; offset += block_capacity) {
                auto count = min(block_capacity, frame_count - offset);
                Media::AudioBlock input;
                auto timestamp = AK::Duration::from_microseconds(static_cast<i64>(producer->source_frames) * 1'000'000 / source_rate);
                producer->source_frames += count;
                input.initialize(Audio::SampleSpecification(source_rate, Audio::ChannelMap::stereo()), timestamp, count);
                for (size_t c = 0; c < channel_count; ++c) {
                    auto output = input.channel_data(c);
                    for (size_t f = 0; f < count; ++f)
                        output[f] = samples[(offset + f) * channels + (c < channels ? c : 0)];
                }
                if (producer->converter->push_block(input).is_error())
                    return;
            }
            auto& accumulator = producer->accumulator;
            while (true) {
                Media::AudioBlock converted;
                if (producer->converter->retrieve_block(converted).is_error() || converted.is_empty())
                    break;
                auto left = converted.channel_data(0);
                auto right = converted.channel_data(1);
                for (size_t f = 0; f < converted.frame_count(); ++f) {
                    accumulator.append(clamp(left[f], -1.0f, 1.0f));
                    accumulator.append(clamp(right[f], -1.0f, 1.0f));
                }
            }
            constexpr size_t interleaved_samples = frames_per_packet * channel_count;
            while (accumulator.size() >= interleaved_samples) {
                Vector<float> packet;
                if (packet.try_append(accumulator.data(), interleaved_samples).is_error())
                    break;
                accumulator.remove(0, interleaved_samples);
                auto strong = main_loop_weak->take();
                if (!strong || producer->pending_frames.load() >= maximum_pending_audio_frames)
                    continue;
                producer->pending_frames.fetch_add(1);
                strong->deferred_invoke([id, generation, producer, packet = move(packet)]() mutable {
                    producer->pending_frames.fetch_sub(1);
                    auto recorder = recording_recorders().get(id);
                    if (!recorder.has_value())
                        return;
                    (*recorder)->audio_frames_arrived(generation, move(packet));
                });
            }
        };
        m_audio_track->add_audio_sink(sink);
        m_audio_sink = move(sink);
    }

    if (m_video_track) {
        m_video_observer = GC::create_function(heap(), GC::captures(*this), [](MediaRecorder& self) { self.video_frame_arrived(); });
        m_video_track->add_video_frame_observer(*m_video_observer);
        // The first frame may already be there.
        video_frame_arrived();
    }

    m_tick_timer = Platform::Timer::create_repeating(heap(), AK::Duration::from_milliseconds(minimum_timeslice_ms), GC::create_function(heap(), GC::captures(*this), [](MediaRecorder& self) { self.tick(); }));
    m_tick_timer->start();
    return {};
}

void MediaRecorder::stop_gathering()
{
    if (m_audio_track && m_audio_sink)
        m_audio_track->remove_audio_sink(*m_audio_sink);
    if (m_audio_sink)
        m_audio_sink->deactivate();
    m_audio_sink = nullptr;
    if (m_video_track && m_video_observer)
        m_video_track->remove_video_frame_observer(*m_video_observer);
    m_video_observer = nullptr;
    if (m_tick_timer)
        m_tick_timer->stop();
    m_tick_timer = nullptr;
    ++m_generation;

    // Whatever the encoders still hold belongs to the recording.
    if (m_audio_encoder && m_writer) {
        m_audio_encoder->signal_end_of_stream();
        (void)drain_audio_encoder();
    }
    collect_written_bytes();
    m_audio_encoder = nullptr;
    m_video_encoder = nullptr;
    m_writer = nullptr;
    m_audio_track = nullptr;
    m_video_track = nullptr;
    m_recorded_track_set.clear();
    recording_recorders().remove(m_id);
}

void MediaRecorder::collect_written_bytes()
{
    if (!m_writer || !m_writer->has_written_bytes())
        return;
    auto bytes = m_writer->take_written_bytes();
    if (m_collected.try_append(bytes.bytes()).is_error())
        fail_with_error("UnknownError"_fly_string, "MediaRecorder ran out of memory"_utf16);
}

void MediaRecorder::audio_frames_arrived(u64 generation, Vector<float> interleaved_samples)
{
    if (generation != m_generation || m_state != RecordingState::Recording || !m_audio_encoder)
        return;
    if (auto result = encode_audio(interleaved_samples); result.is_error())
        fail_with_error("UnknownError"_fly_string, Utf16String::formatted("Audio could not be encoded: {}", result.error()));
}

ErrorOr<void> MediaRecorder::encode_audio(Vector<float> const& samples)
{
    if (!m_audio_base_ms.has_value()) {
        // The audio starts where the recording is now, which keeps it in step with the video after a pause.
        m_audio_base_ms = elapsed_ms();
        m_audio_samples_since_base = 0;
        m_audio_encoder->flush();
    }
    Media::AudioBlock block;
    auto timestamp = AK::Duration::from_microseconds(static_cast<i64>(m_audio_samples_since_base) * 1'000'000 / sample_rate);
    block.initialize(Audio::SampleSpecification(sample_rate, Audio::ChannelMap::stereo()), timestamp, frames_per_packet);
    for (size_t c = 0; c < channel_count; ++c) {
        auto channel = block.channel_data(c);
        for (size_t f = 0; f < frames_per_packet; ++f)
            channel[f] = samples[f * channel_count + c];
    }
    m_audio_samples_since_base += frames_per_packet;
    if (auto result = m_audio_encoder->receive_pcm_data(timestamp, block); result.is_error())
        return Error::from_string_literal("the Opus encoder refused the audio");
    return drain_audio_encoder();
}

ErrorOr<void> MediaRecorder::drain_audio_encoder()
{
    while (true) {
        Media::FFmpeg::FFmpegAudioEncoder::Packet packet;
        auto got_packet = m_audio_encoder->write_next_packet(packet);
        if (got_packet.is_error())
            return Error::from_string_literal("the Opus encoder failed");
        if (!got_packet.value())
            break;
        auto timestamp_ms = m_audio_base_ms.value_or(0) + packet.timestamp.to_milliseconds();
        TRY(m_writer->write_audio_frame(packet.data.bytes(), timestamp_ms));
    }
    collect_written_bytes();
    return {};
}

void MediaRecorder::video_frame_arrived()
{
    if (m_state != RecordingState::Recording || !m_video_track || !m_writer)
        return;
    auto now = MonotonicTime::now();
    if (m_last_video_frame_at.has_value() && (now - *m_last_video_frame_at).to_milliseconds() < static_cast<i64>(1000 / video_frame_rate) - 5)
        return;
    auto frame = m_video_track->current_video_frame();
    if (!frame.has_value() || frame->format() != Gfx::BitmapFormat::BGRx8888)
        return;
    m_last_video_frame_at = now;

    auto size = frame->size();
    if (!m_video_encoder || m_video_encoder->size() != size) {
        auto encoder = WebRTC::VP8Encoder::create(size, video_frame_rate, max(100u, m_video_bits_per_second / 1000));
        if (encoder.is_error()) {
            fail_with_error("UnknownError"_fly_string, "The video could not be encoded"_utf16);
            return;
        }
        m_video_encoder = encoder.release_value();
        m_needs_video_keyframe = true;
    }

    // A keyframe every few seconds lets a player seek in the recording.
    auto timestamp_ms = elapsed_ms();
    bool force_keyframe = exchange(m_needs_video_keyframe, false) || timestamp_ms - m_last_video_keyframe_ms >= 2000;
    auto pitch = Gfx::Bitmap::minimum_pitch(size.width(), frame->format());
    auto encoded = m_video_encoder->encode(frame->pixels(), pitch, force_keyframe);
    if (encoded.is_error()) {
        fail_with_error("UnknownError"_fly_string, "The video could not be encoded"_utf16);
        return;
    }
    for (auto& payload : encoded.value()) {
        // https://datatracker.ietf.org/doc/html/rfc6386#section-9.1: bit 0 of the frame tag is 0 for a key frame.
        bool is_keyframe = !payload.is_empty() && (payload[0] & 1) == 0;
        if (is_keyframe)
            m_last_video_keyframe_ms = timestamp_ms;
        if (m_writer->write_video_frame(payload.bytes(), timestamp_ms, is_keyframe).is_error()) {
            fail_with_error("UnknownError"_fly_string, "MediaRecorder ran out of memory"_utf16);
            return;
        }
    }
    collect_written_bytes();
}

void MediaRecorder::tick()
{
    if (m_state == RecordingState::Inactive)
        return;

    // A recording ends with its page.
    if (auto* window = as_if<HTML::Window>(*m_global_object); window && !window->associated_document().is_fully_active()) {
        stop();
        return;
    }

    // If at any point, a track is added to or removed from stream's track set, the UA MUST stop gathering data.
    auto tracks = m_stream->get_tracks();
    bool track_set_changed = tracks.size() != m_recorded_track_set.size();
    for (size_t i = 0; !track_set_changed && i < tracks.size(); ++i)
        track_set_changed = tracks[i].ptr() != m_recorded_track_set[i].ptr();
    if (track_set_changed) {
        fail_with_error("InvalidModificationError"_fly_string, "The tracks of the recorded stream changed"_utf16);
        return;
    }

    // When all tracks being recorded have ended, the recording stops.
    bool all_ended = true;
    for (auto& track : m_recorded_track_set) {
        if (track->track_ready_state() == MediaCapture::MediaStreamTrackState::Live)
            all_ended = false;
    }
    if (all_ended) {
        stop();
        return;
    }

    // Without new frames, a still picture is recorded again now and then, so the video keeps its length.
    if (m_state == RecordingState::Recording && m_video_track && m_last_video_frame_at.has_value() && (MonotonicTime::now() - *m_last_video_frame_at).to_milliseconds() >= 1000)
        video_frame_arrived();

    if (m_state == RecordingState::Recording && m_timeslice.has_value() && (MonotonicTime::now() - m_last_delivery).to_milliseconds() >= *m_timeslice)
        deliver_collected_data(false);
}

void MediaRecorder::deliver_collected_data(bool even_if_empty)
{
    m_last_delivery = MonotonicTime::now();
    if (m_collected.is_empty() && !even_if_empty)
        return;
    auto bytes = move(m_collected);
    queue_a_task(GC::captures(*this, move(bytes)), [](MediaRecorder& recorder, ByteBuffer& bytes) {
        recorder.fire_blob_event(move(bytes));
    });
}

// https://w3c.github.io/mediacapture-record/#dom-mediarecorder-stop
void MediaRecorder::stop()
{
    // 1. If state is "inactive", abort these steps.
    if (m_state == RecordingState::Inactive)
        return;
    // 2. Inactivate the recorder with recorder.
    stop_gathering();
    auto bytes = move(m_collected);
    inactivate();
    // 3. Queue a task that runs the following steps:
    queue_a_task(GC::captures(*this, move(bytes)), [](MediaRecorder& recorder, ByteBuffer& bytes) {
        // 1. Stop gathering data.
        // 2. Let blob be the Blob of collected data so far, then fire a blob event named dataavailable at recorder with blob.
        recorder.fire_blob_event(move(bytes));
        // 3. Fire an event named stop at recorder.
        recorder.dispatch_event(DOM::Event::create(HTML::EventNames::stop, HighResolutionTime::current_high_resolution_time(recorder.relevant_global_object())));
    });
}

// https://w3c.github.io/mediacapture-record/#dom-mediarecorder-pause
WebIDL::ExceptionOr<void> MediaRecorder::pause()
{
    // 1. If state is inactive, throw an InvalidStateError.
    if (m_state == RecordingState::Inactive)
        return WebIDL::InvalidStateError::create("MediaRecorder is not recording"_utf16);
    // 2. If state is paused, abort these steps.
    if (m_state == RecordingState::Paused)
        return {};
    // 3. Set state to paused, and queue a task that stops gathering data into blob and fires pause.
    m_state = RecordingState::Paused;
    m_paused_at = MonotonicTime::now();
    queue_a_task(GC::captures(*this), [](MediaRecorder& recorder) {
        recorder.dispatch_event(DOM::Event::create(HTML::EventNames::pause, HighResolutionTime::current_high_resolution_time(recorder.relevant_global_object())));
    });
    return {};
}

// https://w3c.github.io/mediacapture-record/#dom-mediarecorder-resume
WebIDL::ExceptionOr<void> MediaRecorder::resume()
{
    // 1. If state is inactive, throw an InvalidStateError.
    if (m_state == RecordingState::Inactive)
        return WebIDL::InvalidStateError::create("MediaRecorder is not recording"_utf16);
    // 2. If state is recording, abort these steps.
    if (m_state == RecordingState::Recording)
        return {};
    // 3. Set state to recording, and queue a task that resumes gathering data into the current blob and fires resume.
    m_state = RecordingState::Recording;
    if (m_paused_at.has_value())
        m_paused_duration += MonotonicTime::now() - *m_paused_at;
    m_paused_at = {};
    // The audio and video pick up where the recording stopped.
    m_audio_base_ms = {};
    m_needs_video_keyframe = true;
    queue_a_task(GC::captures(*this), [](MediaRecorder& recorder) {
        recorder.dispatch_event(DOM::Event::create(HTML::EventNames::resume, HighResolutionTime::current_high_resolution_time(recorder.relevant_global_object())));
    });
    return {};
}

// https://w3c.github.io/mediacapture-record/#dom-mediarecorder-requestdata
WebIDL::ExceptionOr<void> MediaRecorder::request_data()
{
    // 1. If state is inactive throw an InvalidStateError.
    if (m_state == RecordingState::Inactive)
        return WebIDL::InvalidStateError::create("MediaRecorder is not recording"_utf16);
    // Otherwise queue a task that fires a blob event with the data so far (which may be empty), and gathers
    // subsequent data into a new Blob.
    deliver_collected_data(true);
    return {};
}

WebIDL::CallbackType* MediaRecorder::onstart() { return event_handler_attribute(HTML::EventNames::start); }
void MediaRecorder::set_onstart(WebIDL::CallbackType* handler) { set_event_handler_attribute(HTML::EventNames::start, handler); }
WebIDL::CallbackType* MediaRecorder::onstop() { return event_handler_attribute(HTML::EventNames::stop); }
void MediaRecorder::set_onstop(WebIDL::CallbackType* handler) { set_event_handler_attribute(HTML::EventNames::stop, handler); }
WebIDL::CallbackType* MediaRecorder::ondataavailable() { return event_handler_attribute(HTML::EventNames::dataavailable); }
void MediaRecorder::set_ondataavailable(WebIDL::CallbackType* handler) { set_event_handler_attribute(HTML::EventNames::dataavailable, handler); }
WebIDL::CallbackType* MediaRecorder::onpause() { return event_handler_attribute(HTML::EventNames::pause); }
void MediaRecorder::set_onpause(WebIDL::CallbackType* handler) { set_event_handler_attribute(HTML::EventNames::pause, handler); }
WebIDL::CallbackType* MediaRecorder::onresume() { return event_handler_attribute(HTML::EventNames::resume); }
void MediaRecorder::set_onresume(WebIDL::CallbackType* handler) { set_event_handler_attribute(HTML::EventNames::resume, handler); }
WebIDL::CallbackType* MediaRecorder::onerror() { return event_handler_attribute(HTML::EventNames::error); }
void MediaRecorder::set_onerror(WebIDL::CallbackType* handler) { set_event_handler_attribute(HTML::EventNames::error, handler); }

}
