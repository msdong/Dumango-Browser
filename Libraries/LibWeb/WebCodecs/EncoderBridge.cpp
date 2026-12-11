/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

// The link between WebCodecs' VideoEncoder and AudioEncoder, which Bindings/Rust/src/web_codecs implements, and the
// encoders of the MediaServer, which LibMediaClient reaches.

#include <AK/HashMap.h>
#include <LibGC/Cell.h>
#include <LibJS/HostClassBuilder.h>
#include <LibJS/Runtime/VM.h>
#include <LibMediaClient/Client.h>

namespace Web::WebCodecs {

extern "C" {
void web_rust_codecs_encoder_chunk(JSVM*, GC::Cell*, ReadonlyBytes data, bool is_key, i64 timestamp_us, bool has_duration, i64 duration_us, bool has_description, ReadonlyBytes description);
void web_rust_codecs_encoder_input_consumed(JSVM*, GC::Cell*);
void web_rust_codecs_encoder_flushed(JSVM*, GC::Cell*, u64 flush_id);
void web_rust_codecs_encoder_failed(JSVM*, GC::Cell*, bool is_not_supported, ReadonlyBytes message);

u64 web_codecs_encoder_create(bool is_video, ReadonlyBytes codec, u64 bitrate, bool constant_bitrate, u32 width, u32 height, double framerate, bool realtime, u32 sample_rate, u32 channel_count, u32 opus_frame_duration_us, u32 opus_complexity, u32 opus_packet_loss_percentage, bool opus_in_band_fec, bool opus_discontinuous_transmission, u8 opus_application, GC::Cell* encoder);
void web_codecs_encoder_encode_video(u64 encoder_id, ReadonlyBytes bgra_pixels, u32 width, u32 height, i64 timestamp_us, bool has_duration, i64 duration_us, bool key_frame);
void web_codecs_encoder_encode_audio(u64 encoder_id, ReadonlyBytes planar_samples, u32 sample_rate, u32 channel_count, u32 frame_count, i64 timestamp_us);
void web_codecs_encoder_flush(u64 encoder_id, u64 flush_id);
void web_codecs_encoder_destroy(u64 encoder_id);
bool web_codecs_encoder_has_codec(ReadonlyBytes codec);
}

namespace {

// An encoder of the media server and the VideoEncoder or AudioEncoder whose work it does. The object stays alive while
// it awaits answers, as an event target with pending activity, and otherwise finalizes itself with
// web_codecs_encoder_destroy(), so the cell stays valid while it is listed here.
struct Entry {
    GC::Cell* cell { nullptr };
    RefPtr<MediaClient::Client> client;
};

HashMap<u64, Entry>& encoders()
{
    static thread_local HashMap<u64, Entry> s_encoders;
    return s_encoders;
}

GC::Cell* cell_of(u64 encoder_id)
{
    auto entry = encoders().get(encoder_id);
    return entry.has_value() ? entry->cell : nullptr;
}

// The ID of an encoder, which the callbacks share before the client hands it out.
struct SharedID : public RefCounted<SharedID> {
    u64 value { 0 };
    bool failed_before_creation { false };
};

JSVM* vm()
{
    return JS::HostABI::vm_to_abi(JS::VM::the());
}

}

u64 web_codecs_encoder_create(bool is_video, ReadonlyBytes codec, u64 bitrate, bool constant_bitrate, u32 width, u32 height, double framerate, bool realtime, u32 sample_rate, u32 channel_count, u32 opus_frame_duration_us, u32 opus_complexity, u32 opus_packet_loss_percentage, bool opus_in_band_fec, bool opus_discontinuous_transmission, u8 opus_application, GC::Cell* encoder)
{
    auto client_or_error = MediaClient::Client::acquire();
    if (client_or_error.is_error()) {
        web_rust_codecs_encoder_failed(vm(), encoder, false, "No media server is available"sv.bytes());
        return 0;
    }
    auto client = client_or_error.release_value();

    MediaClient::Client::WebCodecsEncoderConfiguration configuration;
    configuration.is_video = is_video;
    configuration.codec = ByteString { StringView { codec } };
    configuration.bitrate = bitrate;
    configuration.constant_bitrate = constant_bitrate;
    configuration.width = width;
    configuration.height = height;
    configuration.framerate = framerate;
    configuration.realtime = realtime;
    configuration.sample_rate = sample_rate;
    configuration.channel_count = channel_count;
    configuration.opus_frame_duration_us = opus_frame_duration_us;
    configuration.opus_complexity = opus_complexity;
    configuration.opus_packet_loss_percentage = opus_packet_loss_percentage;
    configuration.opus_in_band_fec = opus_in_band_fec;
    configuration.opus_discontinuous_transmission = opus_discontinuous_transmission;
    configuration.opus_application = opus_application;

    // NB: The server answers by the ID that the client hands out, so the callbacks look the encoder up by it.
    auto id = make_ref_counted<SharedID>();
    MediaClient::Client::WebCodecsEncoderCallbacks callbacks;
    callbacks.on_chunk = [id](ByteBuffer data, bool is_key, i64 timestamp_us, Optional<i64> duration_us, Optional<ByteBuffer> description) {
        if (auto* cell = cell_of(id->value)) {
            web_rust_codecs_encoder_chunk(vm(), cell, data.bytes(), is_key, timestamp_us, duration_us.has_value(), duration_us.value_or(0),
                description.has_value(), description.has_value() ? description->bytes() : ReadonlyBytes {});
        }
    };
    callbacks.on_input_consumed = [id] {
        if (auto* cell = cell_of(id->value))
            web_rust_codecs_encoder_input_consumed(vm(), cell);
    };
    callbacks.on_flushed = [id](u64 flush_id) {
        if (auto* cell = cell_of(id->value))
            web_rust_codecs_encoder_flushed(vm(), cell, flush_id);
    };
    callbacks.on_failed = [id](bool is_not_supported, ByteString message) {
        if (id->value == 0) {
            id->failed_before_creation = true;
            return;
        }
        auto entry = encoders().take(id->value);
        if (entry.has_value())
            web_rust_codecs_encoder_failed(vm(), entry->cell, is_not_supported, message.bytes());
    };

    auto encoder_id = client->create_webcodecs_encoder(configuration, move(callbacks));
    id->value = encoder_id;
    if (id->failed_before_creation) {
        web_rust_codecs_encoder_failed(vm(), encoder, false, "No media server is available"sv.bytes());
        return 0;
    }
    encoders().set(encoder_id, Entry { encoder, move(client) });
    return encoder_id;
}

void web_codecs_encoder_encode_video(u64 encoder_id, ReadonlyBytes bgra_pixels, u32 width, u32 height, i64 timestamp_us, bool has_duration, i64 duration_us, bool key_frame)
{
    auto entry = encoders().get(encoder_id);
    if (!entry.has_value())
        return;
    entry->client->webcodecs_encode_video(encoder_id, bgra_pixels, width, height, timestamp_us, has_duration ? Optional<i64> { duration_us } : OptionalNone {}, key_frame);
}

void web_codecs_encoder_encode_audio(u64 encoder_id, ReadonlyBytes planar_samples, u32 sample_rate, u32 channel_count, u32 frame_count, i64 timestamp_us)
{
    auto entry = encoders().get(encoder_id);
    if (!entry.has_value())
        return;
    entry->client->webcodecs_encode_audio(encoder_id, planar_samples, sample_rate, channel_count, frame_count, timestamp_us);
}

void web_codecs_encoder_flush(u64 encoder_id, u64 flush_id)
{
    auto entry = encoders().get(encoder_id);
    if (entry.has_value())
        entry->client->webcodecs_encoder_flush(encoder_id, flush_id);
}

void web_codecs_encoder_destroy(u64 encoder_id)
{
    auto entry = encoders().take(encoder_id);
    if (entry.has_value())
        entry->client->destroy_webcodecs_encoder(encoder_id);
}

// Whether the media server of this build has an encoder for the codec, whose string the caller checked: Opus always,
// and VP8 and VP9 where the build has libvpx, as the media server's own build does.
bool web_codecs_encoder_has_codec(ReadonlyBytes codec)
{
    StringView name { codec };
    if (name == "opus"sv)
        return true;
#ifdef LADYBIRD_HAS_VPX
    return name == "vp8"sv || name.starts_with("vp09.00."sv);
#else
    return false;
#endif
}

}
