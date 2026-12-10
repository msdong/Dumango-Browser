/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/Checked.h>
#include <AK/FixedArray.h>
#include <AK/OwnPtr.h>
#include <LibAudio/ChannelMap.h>
#include <LibAudio/SampleSpecification.h>
#include <LibCore/EventLoop.h>
#include <LibGfx/Bitmap.h>
#include <LibMediaCodecs/AudioBlock.h>
#include <LibMediaCodecs/AudioDecoder.h>
#include <LibMediaCodecs/AudioDecoderRegistry.h>
#include <LibMediaCodecs/CodecParameters.h>
#include <LibMediaCodecs/CodedFrame.h>
#include <LibMediaCodecs/Color/ColorMetadata.h>
#include <LibMediaCodecs/VideoDecoder.h>
#include <LibMediaCodecs/VideoDecoderRegistry.h>
#include <LibMediaCodecs/VideoFrame.h>
#include <LibThreading/Thread.h>
#include <MediaServer/WebCodecsDecoder.h>

namespace MediaServer {

struct WebCodecsDecoder::State {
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

    // The decoding thread and the creating thread share these under the mutex.
    Mutex mutex;
    ConditionVariable condition { mutex };
    Queue<Job> jobs;
    bool is_closed { false };
    bool decode_completed { false };
    bool storage_was_freed { false };
};

NonnullRefPtr<WebCodecsDecoder> WebCodecsDecoder::create(Configuration configuration, Callbacks callbacks)
{
    auto decoder = adopt_ref(*new WebCodecsDecoder(move(configuration), move(callbacks)));
    decoder->m_state->thread = Threading::Thread::construct("WebCodecs"sv, [decoder]() -> intptr_t {
        decoder->run();
        return 0;
    });
    decoder->m_state->thread->start();
    decoder->m_state->thread->detach();
    return decoder;
}

WebCodecsDecoder::WebCodecsDecoder(Configuration configuration, Callbacks callbacks)
    : m_state(make<State>(move(configuration), move(callbacks)))
{
}

WebCodecsDecoder::~WebCodecsDecoder() = default;

void WebCodecsDecoder::enqueue(Job job)
{
    MutexLocker locker(m_state->mutex);
    if (m_state->is_closed)
        return;
    if (m_state->jobs.size() >= MAXIMUM_QUEUED_JOBS) {
        locker.unlock();
        report_error(false, "Too much work is queued for the decoder"sv);
        return;
    }
    m_state->jobs.enqueue(move(job));
    m_state->condition.broadcast();
}

void WebCodecsDecoder::decode(ByteBuffer data, i64 timestamp_us, Optional<i64> duration_us, bool is_key)
{
    enqueue(DecodeJob { move(data), timestamp_us, duration_us, is_key });
}

void WebCodecsDecoder::flush(u64 flush_id)
{
    enqueue(FlushJob { flush_id });
}

void WebCodecsDecoder::close()
{
    {
        MutexLocker locker(m_state->mutex);
        m_state->is_closed = true;
        m_state->jobs.clear();
        m_state->condition.broadcast();
    }
    // NB: The callbacks hold the connection, which holds this decoder.
    m_state->callbacks_are_dropped = true;
    m_state->callbacks = {};
}

// Runs the steps on the creating thread, unless the decoder was closed by then.
template<typename Steps>
static void post_to_creating_thread(NonnullRefPtr<WebCodecsDecoder> decoder, Core::EventLoop& event_loop, Steps steps)
{
    event_loop.deferred_invoke([decoder = move(decoder), steps = move(steps)] mutable {
        steps(*decoder);
    });
}

void WebCodecsDecoder::report_error(bool is_not_supported, ByteString message)
{
    {
        MutexLocker locker(m_state->mutex);
        m_state->jobs.clear();
    }
    post_to_creating_thread(*this, m_state->event_loop, [is_not_supported, message = move(message)](WebCodecsDecoder& decoder) mutable {
        if (decoder.m_state->callbacks_are_dropped || !decoder.m_state->callbacks.on_error)
            return;
        decoder.m_state->callbacks.on_error(is_not_supported, move(message));
    });
}

static Optional<Audio::ChannelMap> channel_map_for_count(u32 channel_count)
{
    switch (channel_count) {
    case 1:
        return Audio::ChannelMap::mono();
    case 2:
        return Audio::ChannelMap::stereo();
    case 4:
        return Audio::ChannelMap::quadrophonic();
    case 6:
        return Audio::ChannelMap::surround_5_1();
    case 8:
        return Audio::ChannelMap::surround_7_1();
    default:
        return {};
    }
}

static ErrorOr<WebCodecsDecoder::DecodedVideoFrame> convert_video_frame(Media::VideoFrame const& frame)
{
    auto bitmap = TRY(frame.to_bitmap());
    auto width = static_cast<u32>(bitmap->width());
    auto height = static_cast<u32>(bitmap->height());
    Checked<size_t> row_size = width;
    row_size *= 4;
    Checked<size_t> size = row_size;
    size *= height;
    if (width == 0 || height == 0 || size.has_overflow())
        return Error::from_string_literal("The decoded picture has no usable size");
    auto pixels = TRY(Core::AnonymousBuffer::create_with_size(size.value()));
    auto* destination = pixels.data<u8>();
    for (u32 row = 0; row < height; ++row)
        memcpy(destination + row * row_size.value(), bitmap->scanline_u8(static_cast<int>(row)), row_size.value());

    WebCodecsDecoder::DecodedVideoFrame decoded;
    decoded.timestamp_us = frame.timestamp().to_microseconds();
    if (frame.duration() > AK::Duration::zero())
        decoded.duration_us = frame.duration().to_microseconds();
    decoded.width = width;
    decoded.height = height;
    decoded.bitmap_format = static_cast<u8>(bitmap->format());
    decoded.pixels = move(pixels);
    return decoded;
}

// The most audio frames one output holds, which bounds what a stream of tiny blocks can pile up.
static constexpr size_t MAXIMUM_FRAMES_PER_OUTPUT = 1 << 20;

void WebCodecsDecoder::run()
{
    auto& configuration = m_state->configuration;
    NonnullRefPtr protector = *this;

    auto parsed_codec = Media::parse_codec_parameters_string(configuration.codec);
    if (!parsed_codec.has_value()) {
        report_error(true, "The codec is not supported"sv);
        return;
    }
    auto codec_id = parsed_codec->codec_id();

    OwnPtr<Media::VideoDecoder> video_decoder;
    OwnPtr<Media::AudioDecoder> audio_decoder;
    Optional<Audio::SampleSpecification> sample_specification;

    if (configuration.kind == Kind::Video) {
        auto selection = Media::select_video_decoder(*parsed_codec);
        if (!selection.has_value()) {
            report_error(true, "No decoder can decode the codec"sv);
            return;
        }
        auto decoder_or_error = Media::create_video_decoder(selection, codec_id, configuration.description.bytes(), Media::VideoDecoderOptions { .low_latency = configuration.low_latency });
        if (decoder_or_error.is_error()) {
            report_error(true, ByteString::formatted("The decoder cannot be created: {}", decoder_or_error.error().description()));
            return;
        }
        video_decoder = decoder_or_error.release_value();
        auto state = &*m_state;
        video_decoder->set_storage_freed_callback([protector, state] {
            MutexLocker locker(state->mutex);
            state->storage_was_freed = true;
            state->condition.broadcast();
        });
        video_decoder->set_decode_completed_callback([protector, state](Media::DecodeCompletion) {
            // NB: The decoder may hold its locks here, so this only wakes the decoding thread.
            MutexLocker locker(state->mutex);
            state->decode_completed = true;
            state->condition.broadcast();
        });
    } else {
        auto channel_map = channel_map_for_count(configuration.channel_count);
        if (!channel_map.has_value() || configuration.sample_rate == 0) {
            report_error(true, "The channel count or the sample rate is not supported"sv);
            return;
        }
        sample_specification = Audio::SampleSpecification { configuration.sample_rate, *channel_map };
        auto selection = Media::select_audio_decoder(*parsed_codec);
        if (!selection.has_value()) {
            report_error(true, "No decoder can decode the codec"sv);
            return;
        }
        auto decoder_or_error = Media::create_audio_decoder(selection, codec_id, *sample_specification, configuration.description.bytes());
        if (decoder_or_error.is_error()) {
            report_error(true, ByteString::formatted("The decoder cannot be created: {}", decoder_or_error.error().description()));
            return;
        }
        audio_decoder = decoder_or_error.release_value();
    }

    post_to_creating_thread(*this, m_state->event_loop, [](WebCodecsDecoder& decoder) {
        if (!decoder.m_state->callbacks_are_dropped && decoder.m_state->callbacks.on_flushed)
            decoder.m_state->callbacks.on_flushed(0);
    });

    // Waits until the predicate holds or the decoder is closed, and tells whether it was closed.
    auto wait_until = [&](auto predicate) {
        MutexLocker locker(m_state->mutex);
        while (!m_state->is_closed && !predicate())
            m_state->condition.wait();
        return m_state->is_closed;
    };

    auto send_video_frame = [&](Media::VideoFrame const& frame) -> bool {
        auto converted = convert_video_frame(frame);
        if (converted.is_error()) {
            report_error(false, ByteString::formatted("The decoded picture cannot be read: {}", converted.error()));
            return false;
        }
        post_to_creating_thread(*this, m_state->event_loop, [decoded = converted.release_value()](WebCodecsDecoder& decoder) mutable {
            if (!decoder.m_state->callbacks_are_dropped && decoder.m_state->callbacks.on_video_frame)
                decoder.m_state->callbacks.on_video_frame(move(decoded));
        });
        return true;
    };

    // Takes the pictures the decoder has, and with `until_end_of_stream` the ones it holds back, too. Tells whether
    // decoding can go on.
    auto take_video_output = [&](bool until_end_of_stream) -> bool {
        while (true) {
            {
                MutexLocker locker(m_state->mutex);
                if (m_state->is_closed)
                    return false;
                m_state->decode_completed = false;
            }
            auto result = video_decoder->take_next_output(Media::ColorMetadata {});
            if (!result.is_error()) {
                if (!send_video_frame(result.value()))
                    return false;
                continue;
            }
            auto category = result.error().category();
            if (category == Media::DecoderErrorCategory::NeedsMoreInput) {
                if (!until_end_of_stream || !video_decoder->has_any_decode_in_progress())
                    return true;
                if (wait_until([&] { return m_state->decode_completed; }))
                    return false;
                continue;
            }
            if (category == Media::DecoderErrorCategory::TryAgain) {
                if (wait_until([&] { return m_state->storage_was_freed || m_state->decode_completed; }))
                    return false;
                MutexLocker locker(m_state->mutex);
                m_state->storage_was_freed = false;
                continue;
            }
            if (category == Media::DecoderErrorCategory::EndOfStream)
                return true;
            report_error(false, ByteString::formatted("Decoding failed: {}", result.error().description()));
            return false;
        }
    };

    // The audio that one chunk yields goes out as one AudioData, as browsers hand it out, even where the decoder splits
    // it into blocks.
    auto take_audio_output = [&](bool until_end_of_stream) -> bool {
        Media::AudioBlock block;
        Optional<i64> pending_timestamp_us;
        u32 pending_sample_rate = 0;
        Vector<Vector<float>> pending_channels;
        size_t pending_frame_count = 0;

        auto send_pending = [&]() -> bool {
            if (pending_frame_count == 0)
                return true;
            Checked<size_t> size = pending_frame_count;
            size *= pending_channels.size();
            size *= sizeof(float);
            if (size.has_overflow() || pending_frame_count > NumericLimits<u32>::max()) {
                report_error(false, "The decoded audio has no usable size"sv);
                return false;
            }
            auto samples = Core::AnonymousBuffer::create_with_size(size.value());
            if (samples.is_error()) {
                report_error(false, ByteString::formatted("The decoded audio cannot be read: {}", samples.error()));
                return false;
            }
            auto* destination = samples.value().data<float>();
            for (size_t channel = 0; channel < pending_channels.size(); ++channel)
                memcpy(destination + channel * pending_frame_count, pending_channels[channel].data(), pending_frame_count * sizeof(float));

            DecodedAudio decoded;
            decoded.timestamp_us = *pending_timestamp_us;
            decoded.sample_rate = pending_sample_rate;
            decoded.channel_count = static_cast<u32>(pending_channels.size());
            decoded.frame_count = static_cast<u32>(pending_frame_count);
            decoded.planar_samples = samples.release_value();
            post_to_creating_thread(*this, m_state->event_loop, [decoded = move(decoded)](WebCodecsDecoder& decoder) mutable {
                if (!decoder.m_state->callbacks_are_dropped && decoder.m_state->callbacks.on_audio)
                    decoder.m_state->callbacks.on_audio(move(decoded));
            });
            pending_timestamp_us.clear();
            pending_channels.clear();
            pending_frame_count = 0;
            return true;
        };

        while (true) {
            block.clear();
            auto result = audio_decoder->write_next_block(block);
            if (result.is_error()) {
                auto category = result.error().category();
                if (category == Media::DecoderErrorCategory::EndOfStream || category == Media::DecoderErrorCategory::NeedsMoreInput)
                    return send_pending();
                report_error(false, ByteString::formatted("Decoding failed: {}", result.error().description()));
                return false;
            }
            if (block.frame_count() == 0)
                continue;
            // Audio of another layout goes out on its own.
            if (pending_frame_count > 0 && (block.sample_rate() != pending_sample_rate || block.channel_count() != pending_channels.size())) {
                if (!send_pending())
                    return false;
            }
            if (pending_frame_count + block.frame_count() > MAXIMUM_FRAMES_PER_OUTPUT && !send_pending())
                return false;
            if (!pending_timestamp_us.has_value()) {
                pending_timestamp_us = block.media_time_start().to_microseconds();
                pending_sample_rate = block.sample_rate();
                if (pending_channels.try_resize(block.channel_count()).is_error()) {
                    report_error(false, "The decoded audio cannot be stored"sv);
                    return false;
                }
            }
            for (size_t channel = 0; channel < pending_channels.size(); ++channel) {
                if (pending_channels[channel].try_append(static_cast<Media::AudioBlock const&>(block).channel_data(channel).slice(0, block.frame_count()).data(), block.frame_count()).is_error()) {
                    report_error(false, "The decoded audio cannot be stored"sv);
                    return false;
                }
            }
            pending_frame_count += block.frame_count();
            // NB: What a decoder held back until the end of the stream may be the audio of several chunks, which goes
            //     out block by block.
            if (until_end_of_stream && !send_pending())
                return false;
        }
    };

    while (true) {
        Optional<Job> job;
        {
            MutexLocker locker(m_state->mutex);
            while (!m_state->is_closed && m_state->jobs.is_empty() && !m_state->decode_completed)
                m_state->condition.wait();
            if (m_state->is_closed)
                return;
            if (!m_state->jobs.is_empty())
                job = m_state->jobs.dequeue();
        }

        if (!job.has_value()) {
            // A picture finished decoding while no work was queued.
            if (video_decoder && !take_video_output(false))
                return;
            MutexLocker locker(m_state->mutex);
            m_state->decode_completed = false;
            continue;
        }

        auto succeeded = job->visit(
            [&](DecodeJob& decode) -> bool {
                auto data = FixedArray<u8>::create(decode.data.bytes());
                if (data.is_error()) {
                    report_error(false, "The chunk cannot be copied"sv);
                    return false;
                }
                auto timestamp = AK::Duration::from_microseconds(decode.timestamp_us);
                auto duration = AK::Duration::from_microseconds(decode.duration_us.value_or(0));
                auto flags = decode.is_key ? Media::FrameFlags::Keyframe : Media::FrameFlags::None;
                Media::CodedFrame coded_frame { codec_id, timestamp, timestamp, duration, flags, data.release_value() };
                post_to_creating_thread(*this, m_state->event_loop, [](WebCodecsDecoder& decoder) {
                    if (!decoder.m_state->callbacks_are_dropped && decoder.m_state->callbacks.on_chunk_consumed)
                        decoder.m_state->callbacks.on_chunk_consumed();
                });
                if (video_decoder) {
                    // A chunk without data has no picture to decode, which is an error of the stream, as browsers judge it.
                    if (decode.data.bytes().is_empty()) {
                        report_error(false, "The chunk is empty"sv);
                        return false;
                    }
                    auto result = video_decoder->receive_coded_data(coded_frame, Media::DecodeIntent::Output);
                    if (result.is_error()) {
                        report_error(false, ByteString::formatted("Decoding failed: {}", result.error().description()));
                        return false;
                    }
                    return take_video_output(false);
                }
                auto result = audio_decoder->receive_coded_data(coded_frame);
                if (result.is_error()) {
                    report_error(false, ByteString::formatted("Decoding failed: {}", result.error().description()));
                    return false;
                }
                return take_audio_output(false);
            },
            [&](FlushJob& flush) -> bool {
                if (video_decoder) {
                    video_decoder->signal_end_of_stream();
                    if (!take_video_output(true))
                        return false;
                    video_decoder->flush();
                } else {
                    audio_decoder->signal_end_of_stream();
                    if (!take_audio_output(true))
                        return false;
                    audio_decoder->flush();
                }
                post_to_creating_thread(*this, m_state->event_loop, [flush_id = flush.flush_id](WebCodecsDecoder& decoder) {
                    if (!decoder.m_state->callbacks_are_dropped && decoder.m_state->callbacks.on_flushed)
                        decoder.m_state->callbacks.on_flushed(flush_id);
                });
                return true;
            });
        if (!succeeded)
            return;
    }
}

}
