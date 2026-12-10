/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

// The link between WebCodecs' VideoDecoder and AudioDecoder, which Bindings/Rust/src/web_codecs implements, and the
// decoders of the MediaServer, which LibMediaClient reaches.

#include <AK/HashMap.h>
#include <LibGC/Cell.h>
#include <LibJS/HostClassBuilder.h>
#include <LibJS/Runtime/VM.h>
#include <LibMediaClient/Client.h>

namespace Web::WebCodecs {

extern "C" {
void web_rust_codecs_decoder_video_frame(JSVM*, GC::Cell*, i64 timestamp_us, bool has_duration, i64 duration_us, u32 width, u32 height, u8 bitmap_format, ReadonlyBytes pixels);
void web_rust_codecs_decoder_audio(JSVM*, GC::Cell*, i64 timestamp_us, u32 sample_rate, u32 channel_count, u32 frame_count, ReadonlyBytes planar_samples);
void web_rust_codecs_decoder_chunk_consumed(JSVM*, GC::Cell*);
void web_rust_codecs_decoder_flushed(JSVM*, GC::Cell*, u64 flush_id);
void web_rust_codecs_decoder_failed(JSVM*, GC::Cell*, bool is_not_supported, ReadonlyBytes message);

u64 web_codecs_decoder_create(bool is_video, ReadonlyBytes codec, ReadonlyBytes description, u32 sample_rate, u32 channel_count, bool low_latency, GC::Cell* decoder);
void web_codecs_decoder_decode(u64 decoder_id, ReadonlyBytes data, i64 timestamp_us, bool has_duration, i64 duration_us, bool is_key);
void web_codecs_decoder_flush(u64 decoder_id, u64 flush_id);
void web_codecs_decoder_destroy(u64 decoder_id);
bool web_codecs_decoder_query_support(bool is_video, ReadonlyBytes codec);
}

namespace {

// A decoder of the media server and the VideoDecoder or AudioDecoder whose work it does. The object stays alive while
// it awaits answers, as an event target with pending activity, and otherwise finalizes itself with
// web_codecs_decoder_destroy(), so the cell stays valid while it is listed here.
struct Entry {
    GC::Cell* cell { nullptr };
    RefPtr<MediaClient::Client> client;
};

HashMap<u64, Entry>& decoders()
{
    static thread_local HashMap<u64, Entry> s_decoders;
    return s_decoders;
}

GC::Cell* cell_of(u64 decoder_id)
{
    auto entry = decoders().get(decoder_id);
    return entry.has_value() ? entry->cell : nullptr;
}

// The ID of a decoder, which the callbacks share before the client hands it out.
struct SharedID : public RefCounted<SharedID> {
    u64 value { 0 };
    bool failed_before_creation { false };
};

JSVM* vm()
{
    return JS::HostABI::vm_to_abi(JS::VM::the());
}

}

u64 web_codecs_decoder_create(bool is_video, ReadonlyBytes codec, ReadonlyBytes description, u32 sample_rate, u32 channel_count, bool low_latency, GC::Cell* decoder)
{
    auto client_or_error = MediaClient::Client::acquire();
    if (client_or_error.is_error()) {
        web_rust_codecs_decoder_failed(vm(), decoder, false, "No media server is available"sv.bytes());
        return 0;
    }
    auto client = client_or_error.release_value();

    // NB: The server answers by the ID that the client hands out, so the callbacks look the decoder up by it.
    auto id = make_ref_counted<SharedID>();
    MediaClient::Client::WebCodecsDecoderCallbacks callbacks;
    callbacks.on_video_frame = [id](i64 timestamp_us, Optional<i64> duration_us, u32 width, u32 height, u8 bitmap_format, Core::AnonymousBuffer pixels) {
        if (auto* cell = cell_of(id->value))
            web_rust_codecs_decoder_video_frame(vm(), cell, timestamp_us, duration_us.has_value(), duration_us.value_or(0), width, height, bitmap_format, pixels.bytes());
    };
    callbacks.on_audio = [id](i64 timestamp_us, u32 sample_rate, u32 channel_count, u32 frame_count, Core::AnonymousBuffer planar_samples) {
        if (auto* cell = cell_of(id->value))
            web_rust_codecs_decoder_audio(vm(), cell, timestamp_us, sample_rate, channel_count, frame_count, planar_samples.bytes());
    };
    callbacks.on_chunk_consumed = [id] {
        if (auto* cell = cell_of(id->value))
            web_rust_codecs_decoder_chunk_consumed(vm(), cell);
    };
    callbacks.on_flushed = [id](u64 flush_id) {
        if (auto* cell = cell_of(id->value))
            web_rust_codecs_decoder_flushed(vm(), cell, flush_id);
    };
    callbacks.on_failed = [id](bool is_not_supported, ByteString message) {
        if (id->value == 0) {
            id->failed_before_creation = true;
            return;
        }
        auto entry = decoders().take(id->value);
        if (entry.has_value())
            web_rust_codecs_decoder_failed(vm(), entry->cell, is_not_supported, message.bytes());
    };

    auto decoder_id = client->create_webcodecs_decoder(is_video, StringView { codec }, description, sample_rate, channel_count, low_latency, move(callbacks));
    id->value = decoder_id;
    if (id->failed_before_creation) {
        web_rust_codecs_decoder_failed(vm(), decoder, false, "No media server is available"sv.bytes());
        return 0;
    }
    decoders().set(decoder_id, Entry { decoder, move(client) });
    return decoder_id;
}

void web_codecs_decoder_decode(u64 decoder_id, ReadonlyBytes data, i64 timestamp_us, bool has_duration, i64 duration_us, bool is_key)
{
    auto entry = decoders().get(decoder_id);
    if (!entry.has_value())
        return;
    entry->client->webcodecs_decode(decoder_id, data, timestamp_us, has_duration ? Optional<i64> { duration_us } : OptionalNone {}, is_key);
}

void web_codecs_decoder_flush(u64 decoder_id, u64 flush_id)
{
    auto entry = decoders().get(decoder_id);
    if (entry.has_value())
        entry->client->webcodecs_flush(decoder_id, flush_id);
}

void web_codecs_decoder_destroy(u64 decoder_id)
{
    auto entry = decoders().take(decoder_id);
    if (entry.has_value())
        entry->client->destroy_webcodecs_decoder(decoder_id);
}

// Whether the media server has a decoder for the codec string. The kind is the caller's to check, as the codec
// registry's strings name either a video or an audio codec.
bool web_codecs_decoder_query_support(bool, ReadonlyBytes codec)
{
    auto client_or_error = MediaClient::Client::acquire();
    if (client_or_error.is_error())
        return false;
    return client_or_error.value()->query_decoder_capabilities(StringView { codec }).has_value();
}

}
