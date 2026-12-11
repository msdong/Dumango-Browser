/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

//! https://w3c.github.io/webcodecs/#audioencoder-interface

use core::cell::Cell;
use core::ffi::c_void;
use core::ptr::NonNull;

use ak::Utf16String;
use libjs_rust::api::{ArrayBuffer, ArrayBufferShared, Gc, Realm, Trace, Value};

use crate::bindings::callback::CallbackFunction;
use crate::bindings::conversions::ToJs;
use crate::bindings::event_target::{CppEventTarget, GetTheParent};
use crate::bindings::interface::{Ref, Wrappable, allocate};
use crate::bindings::promise::{WebIdlPromise, create_rejected_promise_from_exception, create_resolved_promise};
use crate::bindings::{CallContext, Exception, WebIdlResult};
use crate::media_recorder::media_recorder::BitrateMode;
use crate::web_codecs::audio_data::AudioData;
use crate::web_codecs::audio_decoder::AudioDecoderConfig;
use crate::web_codecs::decoder;
use crate::web_codecs::encoded_audio_chunk::EncodedAudioChunk;
use crate::web_codecs::encoder::{self, Encoder, EncoderCore, EncoderInput, EncoderOutput, EncoderSettings};
use crate::web_codecs::video_decoder::CodecState;
use crate::webidl::buffers::AllowSharedBufferSource;

/// The enumeration OpusBitstreamFormat of WebCodecs/AudioEncoder.idl.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub(crate) enum OpusBitstreamFormat {
    Opus,
    Ogg,
}

/// The enumeration OpusSignal of WebCodecs/AudioEncoder.idl.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub(crate) enum OpusSignal {
    Auto,
    Music,
    Voice,
}

/// The enumeration OpusApplication of WebCodecs/AudioEncoder.idl.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub(crate) enum OpusApplication {
    Voip,
    Audio,
    Lowdelay,
}

/// The dictionary AudioEncoderInit of WebCodecs/AudioEncoder.idl, whose members the bindings convert.
pub(crate) struct AudioEncoderInit {
    pub(crate) output: CallbackFunction,
    pub(crate) error: CallbackFunction,
}

/// The dictionary OpusEncoderConfig of WebCodecs/AudioEncoder.idl, whose members the bindings convert.
#[derive(Clone)]
pub(crate) struct OpusEncoderConfig {
    pub(crate) format: OpusBitstreamFormat,
    pub(crate) signal: OpusSignal,
    pub(crate) application: OpusApplication,
    pub(crate) frame_duration: u64,
    pub(crate) complexity: Option<u32>,
    pub(crate) packetlossperc: u32,
    pub(crate) useinbandfec: bool,
    pub(crate) usedtx: bool,
}

/// The dictionary AudioEncoderConfig of WebCodecs/AudioEncoder.idl, whose members the bindings convert.
#[derive(Clone)]
pub(crate) struct AudioEncoderConfig {
    pub(crate) codec: Utf16String,
    pub(crate) sample_rate: u32,
    pub(crate) number_of_channels: u32,
    pub(crate) bitrate: Option<u64>,
    pub(crate) bitrate_mode: BitrateMode,
    pub(crate) opus: Option<OpusEncoderConfig>,
}

/// The dictionary AudioEncoderSupport of WebCodecs/AudioEncoder.idl, whose members the bindings convert.
pub(crate) struct AudioEncoderSupport {
    pub(crate) supported: Option<bool>,
    pub(crate) config: Option<AudioEncoderConfig>,
}

/// The dictionary EncodedAudioChunkMetadata of WebCodecs/AudioEncoder.idl, whose members the bindings convert.
pub(crate) struct EncodedAudioChunkMetadata {
    pub(crate) decoder_config: Option<AudioDecoderConfig>,
}

/// The complexity of libopus when a page names none, as browsers on desktops pick it.
const DEFAULT_OPUS_COMPLEXITY: u32 = 9;

/// https://w3c.github.io/webcodecs/#valid-audioencoderconfig
fn is_valid_config(config: &AudioEncoderConfig, codec: &str) -> bool {
    // 1. If config.codec is empty after stripping leading and trailing ASCII whitespace, return false.
    if decoder::is_blank_codec_string(codec) {
        return false;
    }
    // NB: A configuration without samples per second or channels describes no audio, and a bitrate of 0 or beyond
    //     what a codec takes none it can meet, as browsers judge them.
    if config.sample_rate == 0 || config.number_of_channels == 0 {
        return false;
    }
    if config.bitrate.is_some_and(|bitrate| bitrate == 0 || bitrate > i32::MAX as u64) {
        return false;
    }
    // 2. If the AudioEncoderConfig has a codec-specific extension and the corresponding registration in the
    //    [WEBCODECS-CODEC-REGISTRY] defines steps to check whether the extension is a valid extension, return the
    //    result of running those steps.
    if codec == "opus" {
        // https://w3c.github.io/webcodecs/opus_codec_registration.html: Opus takes 6 to 510 kbit/s.
        if config.bitrate.is_some_and(|bitrate| !(6000..=510_000).contains(&bitrate)) {
            return false;
        }
        if let Some(opus) = &config.opus {
            // Opus frames last 2.5 ms to 120 ms, in steps of 2.5 ms.
            if opus.frame_duration % 2500 != 0 || !(2500..=120_000).contains(&opus.frame_duration) {
                return false;
            }
            if opus.complexity.is_some_and(|complexity| complexity > 10) || opus.packetlossperc > 100 {
                return false;
            }
        }
    }
    // 3. Return true.
    true
}

/// The settings of the media server's encoder for a valid configuration that it supports, or None.
fn supported_settings(config: &AudioEncoderConfig, codec: &str) -> Option<EncoderSettings> {
    if codec != "opus" || !encoder::media_server_has_encoder(codec) {
        return None;
    }
    // NB: The Opus encoder takes mono and stereo audio, and resamples what libopus does not take, as far as browsers
    //     do.
    if !(1..=2).contains(&config.number_of_channels) || !(3000..=384_000).contains(&config.sample_rate) {
        return None;
    }
    let opus = config.opus.clone();
    if opus.as_ref().is_some_and(|opus| opus.format != OpusBitstreamFormat::Opus) {
        return None;
    }
    Some(EncoderSettings {
        codec: codec.to_owned(),
        bitrate: config.bitrate.unwrap_or(0),
        constant_bitrate: config.bitrate_mode == BitrateMode::Constant,
        sample_rate: config.sample_rate,
        channel_count: config.number_of_channels,
        opus_frame_duration_us: opus.as_ref().map_or(20000, |opus| opus.frame_duration as u32),
        opus_complexity: opus
            .as_ref()
            .and_then(|opus| opus.complexity)
            .unwrap_or(DEFAULT_OPUS_COMPLEXITY),
        opus_packet_loss_percentage: opus.as_ref().map_or(0, |opus| opus.packetlossperc),
        opus_in_band_fec: opus.as_ref().is_some_and(|opus| opus.useinbandfec),
        opus_discontinuous_transmission: opus.as_ref().is_some_and(|opus| opus.usedtx),
        opus_application: match opus.as_ref().map_or(OpusApplication::Audio, |opus| opus.application) {
            OpusApplication::Voip => 0,
            OpusApplication::Audio => 1,
            OpusApplication::Lowdelay => 2,
        },
        ..EncoderSettings::default()
    })
}

#[derive(Trace)]
#[gc(crate = libjs_rust)]
pub(crate) struct AudioEncoder {
    core: EncoderCore,
    /// The object itself, which it knows after its allocation.
    #[gc(untraced)]
    this: Cell<Option<Ref<AudioEncoder>>>,
}

impl Wrappable for AudioEncoder {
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

impl GetTheParent for AudioEncoder {
    fn get_the_parent(&self) -> Option<CppEventTarget> {
        None
    }
}

impl Encoder for AudioEncoder {
    const IS_VIDEO: bool = false;

    fn core(&self) -> &EncoderCore {
        &self.core
    }

    fn this(&self) -> Ref<Self> {
        self.this.get().expect("an encoder knows itself after allocation")
    }

    fn output_values(&self, cx: &CallContext, output: EncoderOutput) -> WebIdlResult<(Value, Value)> {
        let chunk = EncodedAudioChunk::from_encoded(output.is_key, output.timestamp, output.duration, output.data);
        let chunk = allocate(cx.vm(), |_| chunk);
        // https://w3c.github.io/webcodecs/#output-encodedaudiochunks
        let decoder_config = output.decoder_config.map(|(settings, description)| AudioDecoderConfig {
            codec: Utf16String::from_utf8(&settings.codec),
            sample_rate: settings.sample_rate,
            number_of_channels: settings.channel_count,
            description: description.map(|bytes| {
                AllowSharedBufferSource::ArrayBuffer(ArrayBuffer::create_from_bytes(
                    cx.vm(),
                    cx.realm(),
                    &bytes,
                    ArrayBufferShared::No,
                ))
            }),
        });
        let metadata = EncodedAudioChunkMetadata { decoder_config };
        Ok((chunk.to_js(cx)?, metadata.to_js(cx)?))
    }
}

impl AudioEncoder {
    /// https://w3c.github.io/webcodecs/#dom-audioencoder-audioencoder
    pub(crate) fn construct(cx: &mut CallContext, init: AudioEncoderInit) -> WebIdlResult<Ref<Self>> {
        let realm = cx.realm();
        let object = allocate(cx.vm(), |_| AudioEncoder {
            core: EncoderCore::new(realm, init.output, init.error),
            this: Cell::new(None),
        });
        object.this.set(Some(object));
        object.core.event_target.set_owner(object);
        Ok(object)
    }

    pub(crate) fn state(&self, _: &mut CallContext) -> WebIdlResult<CodecState> {
        Ok(self.core.state())
    }

    pub(crate) fn encode_queue_size(&self, _: &mut CallContext) -> WebIdlResult<u32> {
        Ok(self.core.encode_queue_size())
    }

    /// https://w3c.github.io/webcodecs/#dom-audioencoder-configure
    pub(crate) fn configure(&self, cx: &mut CallContext, config: AudioEncoderConfig) -> WebIdlResult<()> {
        let codec = decoder::codec_string(&config.codec);
        // 1. If config is not a valid AudioEncoderConfig, throw a TypeError.
        if !is_valid_config(&config, &codec) {
            return Err(Exception::TypeError(Utf16String::from_utf8("The encoder configuration is not valid")));
        }
        encoder::configure(self, cx.vm(), supported_settings(&config, &codec))
    }

    /// https://w3c.github.io/webcodecs/#dom-audioencoder-encode
    pub(crate) fn encode(&self, cx: &mut CallContext, data: Ref<AudioData>) -> WebIdlResult<()> {
        // 1. If the value of data's [[Detached]] internal slot is true, throw a TypeError.
        // 3. Let dataClone hold the result of running the Clone AudioData algorithm with data.
        // NB: The encoder takes the samples now, which is what a clone would keep alive.
        let Some((sample_rate, channel_count, frame_count, timestamp, samples)) = data.encoder_input() else {
            return Err(Exception::TypeError(Utf16String::from_utf8("The AudioData is closed")));
        };
        encoder::encode(
            self,
            cx.vm(),
            EncoderInput::Audio {
                samples,
                sample_rate,
                channel_count,
                frame_count,
                timestamp,
            },
        )
    }

    pub(crate) fn flush(&self, cx: &mut CallContext) -> WebIdlResult<WebIdlPromise> {
        Ok(encoder::flush(self, cx.vm()))
    }

    /// https://w3c.github.io/webcodecs/#dom-audioencoder-reset
    pub(crate) fn reset(&self, cx: &mut CallContext) -> WebIdlResult<()> {
        encoder::reset_with_exception(self, cx.vm(), "AbortError", "The encoder was reset")
    }

    /// https://w3c.github.io/webcodecs/#dom-audioencoder-close
    pub(crate) fn close(&self, cx: &mut CallContext) -> WebIdlResult<()> {
        encoder::close_with_exception(self, cx.vm(), "AbortError", "The encoder was closed")
    }

    /// https://w3c.github.io/webcodecs/#dom-audioencoder-isconfigsupported
    pub(crate) fn is_config_supported(cx: &mut CallContext, config: AudioEncoderConfig) -> WebIdlResult<WebIdlPromise> {
        let (vm, realm) = (cx.vm(), cx.realm());
        let codec = decoder::codec_string(&config.codec);
        // 1. If config is not a valid AudioEncoderConfig, return a promise rejected with TypeError.
        if !is_valid_config(&config, &codec) {
            return Ok(create_rejected_promise_from_exception(
                vm,
                realm,
                Exception::TypeError(Utf16String::from_utf8("The encoder configuration is not valid")),
            ));
        }
        // 2.-4. Check the configuration's support, and resolve p with a support of a clone of config, whose Opus
        //       options name the complexity the encoder would take.
        let supported = supported_settings(&config, &codec).is_some();
        let mut config = config;
        if let Some(opus) = &mut config.opus {
            opus.complexity.get_or_insert(DEFAULT_OPUS_COMPLEXITY);
        }
        let support = AudioEncoderSupport {
            supported: Some(supported),
            config: Some(config),
        };
        let value = support.to_js(cx)?;
        // 5. Return p.
        Ok(create_resolved_promise(vm, realm, value))
    }
}
