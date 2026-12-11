/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

//! https://w3c.github.io/webcodecs/#audiodecoder-interface

use core::cell::Cell;
use core::ffi::c_void;
use core::ptr::NonNull;

use ak::Utf16String;
use libjs_rust::api::{Gc, Realm, Trace, Vm};

use crate::bindings::callback::CallbackFunction;
use crate::bindings::event_target::{CppEventTarget, GetTheParent};
use crate::bindings::interface::{Ref, Wrappable, allocate, cell_if_abi};
use crate::bindings::promise::{WebIdlPromise, create_rejected_promise_from_exception, create_resolved_promise};
use crate::bindings::{CallContext, Exception, WebIdlResult};
use crate::web_codecs::audio_data::AudioData;
use crate::web_codecs::decoder::{self, Decoder, DecoderCore, DecoderOutput};
use crate::web_codecs::encoded_audio_chunk::EncodedAudioChunk;
use crate::web_codecs::video_decoder::{CodecState, clone_description};
use crate::webidl::buffers::AllowSharedBufferSource;

/// The dictionary AudioDecoderInit of WebCodecs/AudioDecoder.idl, whose members the bindings convert.
pub(crate) struct AudioDecoderInit {
    pub(crate) output: CallbackFunction,
    pub(crate) error: CallbackFunction,
}

/// The dictionary AudioDecoderConfig of WebCodecs/AudioDecoder.idl, whose members the bindings convert.
#[derive(Clone)]
pub(crate) struct AudioDecoderConfig {
    pub(crate) codec: Utf16String,
    pub(crate) sample_rate: u32,
    pub(crate) number_of_channels: u32,
    pub(crate) description: Option<AllowSharedBufferSource>,
}

/// The dictionary AudioDecoderSupport of WebCodecs/AudioDecoder.idl, whose members the bindings convert.
pub(crate) struct AudioDecoderSupport {
    pub(crate) supported: Option<bool>,
    pub(crate) config: Option<AudioDecoderConfig>,
}

/// The most channels a configuration may name, as browsers bound them.
const MAXIMUM_CHANNELS: u32 = 32;

/// https://w3c.github.io/webcodecs/#valid-audiodecoderconfig
fn is_valid_config(config: &AudioDecoderConfig, codec: &str) -> bool {
    // 1. If config.codec is empty after stripping leading and trailing ASCII whitespace, return false.
    if decoder::is_blank_codec_string(codec) {
        return false;
    }
    // NB: A configuration without samples per second or channels describes no audio, as browsers judge it.
    if config.sample_rate == 0 || config.number_of_channels == 0 {
        return false;
    }
    // 2. If config.description is [detached], return false.
    if decoder::is_detached_description(config.description) {
        return false;
    }
    // 3. Return true.
    true
}

/// Whether a decoder could support the configuration, which names at most as many channels as browsers handle.
fn is_supportable(config: &AudioDecoderConfig) -> bool {
    config.number_of_channels <= MAXIMUM_CHANNELS
}

/// Whether the configuration has what decoding needs beyond the codec: the codec registry requires a description for
/// FLAC and Vorbis, which isConfigSupported() does not judge, as browsers have it.
/// https://w3c.github.io/webcodecs/flac_codec_registration.html and
/// https://w3c.github.io/webcodecs/vorbis_codec_registration.html
fn has_required_description(config: &AudioDecoderConfig, codec: &str) -> bool {
    !(matches!(codec, "flac" | "vorbis") && config.description.is_none())
}

#[derive(Trace)]
#[gc(crate = libjs_rust)]
pub(crate) struct AudioDecoder {
    core: DecoderCore,
    /// The object itself, which it knows after its allocation.
    #[gc(untraced)]
    this: Cell<Option<Ref<AudioDecoder>>>,
}

impl Wrappable for AudioDecoder {
    fn relevant_realm(&self) -> Option<Gc<Realm>> {
        Some(self.core.realm)
    }

    fn cpp_parent(&self) -> Option<NonNull<c_void>> {
        self.core.event_target.as_cpp_parent()
    }

    const FINALIZES: bool = true;

    fn finalize(object: Ref<Self>) {
        object.core.finalize();
    }
}

impl GetTheParent for AudioDecoder {
    fn get_the_parent(&self) -> Option<CppEventTarget> {
        None
    }
}

impl Decoder for AudioDecoder {
    const IS_VIDEO: bool = false;

    fn core(&self) -> &DecoderCore {
        &self.core
    }

    fn this(&self) -> Ref<Self> {
        self.this.get().expect("a decoder knows itself after allocation")
    }
}

impl DecoderOutput for AudioData {
    fn discard(object: Ref<Self>) {
        object.discard();
    }
}

impl AudioDecoder {
    /// https://w3c.github.io/webcodecs/#dom-audiodecoder-audiodecoder
    pub(crate) fn construct(cx: &mut CallContext, init: AudioDecoderInit) -> WebIdlResult<Ref<Self>> {
        let realm = cx.realm();
        let object = allocate(cx.vm(), |_| AudioDecoder {
            core: DecoderCore::new(realm, init.output, init.error),
            this: Cell::new(None),
        });
        object.this.set(Some(object));
        object.core.event_target.set_owner(object);
        Ok(object)
    }

    pub(crate) fn state(&self, _: &mut CallContext) -> WebIdlResult<CodecState> {
        Ok(self.core.state())
    }

    pub(crate) fn decode_queue_size(&self, _: &mut CallContext) -> WebIdlResult<u32> {
        Ok(self.core.decode_queue_size())
    }

    /// https://w3c.github.io/webcodecs/#dom-audiodecoder-configure
    pub(crate) fn configure(&self, cx: &mut CallContext, config: AudioDecoderConfig) -> WebIdlResult<()> {
        let codec = decoder::codec_string(&config.codec);
        // 1. If config is not a valid AudioDecoderConfig, throw a TypeError.
        if !is_valid_config(&config, &codec) {
            return Err(Exception::TypeError(Utf16String::from_utf8("The decoder configuration is not valid")));
        }
        // NB: A configuration that names more channels than a decoder handles is not supported, which closes the
        //     decoder with a NotSupportedError as an unknown codec does.
        let codec = if is_supportable(&config) && has_required_description(&config, &codec) {
            codec
        } else {
            String::new()
        };
        let description = decoder::description_bytes(config.description);
        decoder::configure(
            self,
            cx.vm(),
            &codec,
            &description,
            config.sample_rate,
            config.number_of_channels,
            false,
        )
    }

    /// https://w3c.github.io/webcodecs/#dom-audiodecoder-decode
    pub(crate) fn decode(&self, _: &mut CallContext, chunk: Ref<EncodedAudioChunk>) -> WebIdlResult<()> {
        decoder::decode(
            self,
            chunk.data(),
            chunk.timestamp_value(),
            chunk.duration_value(),
            chunk.is_key(),
        )
    }

    pub(crate) fn flush(&self, cx: &mut CallContext) -> WebIdlResult<WebIdlPromise> {
        Ok(decoder::flush(self, cx.vm()))
    }

    /// https://w3c.github.io/webcodecs/#dom-audiodecoder-reset
    pub(crate) fn reset(&self, cx: &mut CallContext) -> WebIdlResult<()> {
        decoder::reset_with_exception(self, cx.vm(), "AbortError", "The decoder was reset")
    }

    /// https://w3c.github.io/webcodecs/#dom-audiodecoder-close
    pub(crate) fn close(&self, cx: &mut CallContext) -> WebIdlResult<()> {
        decoder::close_with_exception(self, cx.vm(), "AbortError", "The decoder was closed")
    }

    /// https://w3c.github.io/webcodecs/#dom-audiodecoder-isconfigsupported
    pub(crate) fn is_config_supported(cx: &mut CallContext, config: AudioDecoderConfig) -> WebIdlResult<WebIdlPromise> {
        let (vm, realm) = (cx.vm(), cx.realm());
        let codec = decoder::codec_string(&config.codec);
        // 1. If config is not a valid AudioDecoderConfig, return a promise rejected with TypeError.
        if !is_valid_config(&config, &codec) {
            return Ok(create_rejected_promise_from_exception(
                vm,
                realm,
                Exception::TypeError(Utf16String::from_utf8("The decoder configuration is not valid")),
            ));
        }
        // 2.-4. Check the configuration's support, and resolve p with a support of a clone of config.
        let supported = is_supportable(&config)
            && decoder::is_registered_codec_string(&codec, false)
            && decoder::media_server_supports(&codec, false);
        let config = AudioDecoderConfig {
            description: clone_description(vm, realm, config.description),
            ..config
        };
        let support = AudioDecoderSupport {
            supported: Some(supported),
            config: Some(config),
        };
        let value = crate::bindings::conversions::ToJs::to_js(support, cx)?;
        // 5. Return p.
        Ok(create_resolved_promise(vm, realm, value))
    }
}

/// The media server decoded audio for the AudioDecoder, as planar 32-bit float samples.
///
/// # Safety
///
/// The pointers must be the live VM and the live cell of an AudioDecoder.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn web_rust_codecs_decoder_audio(
    vm: *mut c_void,
    cell: *mut c_void,
    timestamp: i64,
    sample_rate: u32,
    channel_count: u32,
    frame_count: u32,
    planar_samples: ak::Span<'_, u8>,
) {
    // SAFETY: The caller passes the live VM.
    let vm = unsafe { &*vm.cast::<Vm>() };
    // SAFETY: The caller passes a live cell of an AudioDecoder.
    let Some(decoder) = (unsafe { cell_if_abi::<AudioDecoder>(cell) }) else {
        return;
    };
    let samples = planar_samples.as_slice();
    let expected = (channel_count as usize)
        .checked_mul(frame_count as usize)
        .and_then(|count| count.checked_mul(4));
    if sample_rate == 0 || channel_count == 0 || frame_count == 0 || expected != Some(samples.len()) {
        decoder::failed(decoder, vm, false);
        return;
    }
    // NB: The media server hands the channels one after another, which the AudioData interleaves.
    let (channels, frames) = (channel_count as usize, frame_count as usize);
    let mut interleaved = vec![0_u8; samples.len()];
    for channel in 0..channels {
        for frame in 0..frames {
            let from = (channel * frames + frame) * 4;
            let to = (frame * channels + channel) * 4;
            interleaved[to..to + 4].copy_from_slice(&samples[from..from + 4]);
        }
    }
    let data = AudioData::from_decoded(timestamp, sample_rate as f32, channel_count, frame_count, interleaved);
    let data = allocate(vm, |_| data);
    decoder::queue_output(decoder, vm, data);
}
