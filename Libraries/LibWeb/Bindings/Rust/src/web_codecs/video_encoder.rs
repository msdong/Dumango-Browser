/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

//! https://w3c.github.io/webcodecs/#videoencoder-interface

use core::cell::Cell;
use core::ffi::c_void;
use core::ptr::NonNull;

use ak::Utf16String;
use libjs_rust::api::{Gc, Realm, Trace, Value};

use crate::bindings::callback::CallbackFunction;
use crate::bindings::conversions::ToJs;
use crate::bindings::event_target::{CppEventTarget, GetTheParent};
use crate::bindings::interface::{Ref, Wrappable, allocate};
use crate::bindings::promise::{WebIdlPromise, create_rejected_promise_from_exception, create_resolved_promise};
use crate::bindings::{CallContext, Exception, WebIdlResult};
use crate::web_codecs::decoder;
use crate::web_codecs::encoded_video_chunk::EncodedVideoChunk;
use crate::web_codecs::encoder::{self, Encoder, EncoderCore, EncoderInput, EncoderOutput, EncoderSettings};
use crate::web_codecs::video_color_space::{
    VideoColorPrimaries, VideoColorSpaceInit, VideoMatrixCoefficients, VideoTransferCharacteristics,
};
use crate::web_codecs::video_decoder::{CodecState, HardwareAcceleration, VideoDecoderConfig};
use crate::web_codecs::video_frame::{AlphaOption, VideoFrame};

/// The enumeration VideoEncoderBitrateMode of WebCodecs/VideoEncoder.idl.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub(crate) enum VideoEncoderBitrateMode {
    Constant,
    Variable,
    Quantizer,
}

/// The enumeration LatencyMode of WebCodecs/VideoEncoder.idl.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub(crate) enum LatencyMode {
    Quality,
    Realtime,
}

/// The enumeration AvcBitstreamFormat of WebCodecs/VideoEncoder.idl.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub(crate) enum AvcBitstreamFormat {
    Annexb,
    Avc,
}

/// The dictionary VideoEncoderInit of WebCodecs/VideoEncoder.idl, whose members the bindings convert.
pub(crate) struct VideoEncoderInit {
    pub(crate) output: CallbackFunction,
    pub(crate) error: CallbackFunction,
}

/// The dictionary AvcEncoderConfig of WebCodecs/VideoEncoder.idl, whose members the bindings convert.
#[derive(Clone)]
pub(crate) struct AvcEncoderConfig {
    pub(crate) format: AvcBitstreamFormat,
}

/// The dictionary VideoEncoderConfig of WebCodecs/VideoEncoder.idl, whose members the bindings convert.
#[derive(Clone)]
pub(crate) struct VideoEncoderConfig {
    pub(crate) codec: Utf16String,
    pub(crate) width: u32,
    pub(crate) height: u32,
    pub(crate) display_width: Option<u32>,
    pub(crate) display_height: Option<u32>,
    pub(crate) bitrate: Option<u64>,
    pub(crate) framerate: Option<f64>,
    pub(crate) hardware_acceleration: HardwareAcceleration,
    pub(crate) alpha: AlphaOption,
    pub(crate) scalability_mode: Option<Utf16String>,
    pub(crate) bitrate_mode: VideoEncoderBitrateMode,
    pub(crate) latency_mode: LatencyMode,
    pub(crate) content_hint: Option<Utf16String>,
    pub(crate) avc: Option<AvcEncoderConfig>,
}

/// The dictionary VideoEncoderSupport of WebCodecs/VideoEncoder.idl, whose members the bindings convert.
pub(crate) struct VideoEncoderSupport {
    pub(crate) supported: Option<bool>,
    pub(crate) config: Option<VideoEncoderConfig>,
}

/// The dictionary VideoEncoderEncodeOptions of WebCodecs/VideoEncoder.idl, whose members the bindings convert.
pub(crate) struct VideoEncoderEncodeOptions {
    pub(crate) key_frame: bool,
}

/// The dictionary SvcOutputMetadata of WebCodecs/VideoEncoder.idl, whose members the bindings convert.
pub(crate) struct SvcOutputMetadata {
    pub(crate) temporal_layer_id: Option<u32>,
}

/// The dictionary EncodedVideoChunkMetadata of WebCodecs/VideoEncoder.idl, whose members the bindings convert.
pub(crate) struct EncodedVideoChunkMetadata {
    pub(crate) decoder_config: Option<VideoDecoderConfig>,
    pub(crate) svc: Option<SvcOutputMetadata>,
}

/// The largest picture the encoders of the media server take, as libvpx's VP8 bounds it.
const MAXIMUM_DIMENSION: u32 = 16384;

/// https://w3c.github.io/webcodecs/#valid-videoencoderconfig
fn is_valid_config(config: &VideoEncoderConfig, codec: &str) -> bool {
    // 1. If config.codec is empty after stripping leading and trailing ASCII whitespace, return false.
    if decoder::is_blank_codec_string(codec) {
        return false;
    }
    // 2. If config.width = 0 or config.height = 0, return false.
    if config.width == 0 || config.height == 0 {
        return false;
    }
    // 3. If config.displayWidth = 0 or config.displayHeight = 0, return false.
    if config.display_width == Some(0) || config.display_height == Some(0) {
        return false;
    }
    // NB: A bitrate of 0 asks for no bits at all, which browsers reject as invalid.
    if config.bitrate == Some(0) {
        return false;
    }
    // 4. Return true.
    true
}

/// Whether the string names profile 0 of VP9 at a level of its specification, with 8 bits and 4:2:0 subsampling,
/// as https://www.webmproject.org/vp9/mp4/#codecs-parameter-string spells it.
fn is_vp9_profile_0(codec: &str) -> bool {
    const LEVELS: [&str; 14] = [
        "10", "11", "20", "21", "30", "31", "40", "41", "50", "51", "52", "60", "61", "62",
    ];
    let fields: Vec<&str> = codec.split('.').collect();
    if fields.first() != Some(&"vp09") || !(fields.len() == 4 || (5..=9).contains(&fields.len())) {
        return false;
    }
    if fields[1..].iter().any(|field| field.len() != 2 || !field.bytes().all(|byte| byte.is_ascii_digit())) {
        return false;
    }
    if fields[1] != "00" || !LEVELS.contains(&fields[2]) || fields[3] != "08" {
        return false;
    }
    // The chroma subsampling, when given, is one of 4:2:0.
    fields.get(4).is_none_or(|chroma| *chroma == "00" || *chroma == "01")
}

/// The settings of the media server's encoder for a valid configuration that it supports, or None.
fn supported_settings(config: &VideoEncoderConfig, codec: &str) -> Option<EncoderSettings> {
    if codec != "vp8" && !is_vp9_profile_0(codec) {
        return None;
    }
    if !encoder::media_server_has_encoder(codec) {
        return None;
    }
    if config.width > MAXIMUM_DIMENSION || config.height > MAXIMUM_DIMENSION {
        return None;
    }
    // NB: No encoder of the media server runs on hardware, and none keeps an alpha channel.
    if config.hardware_acceleration == HardwareAcceleration::PreferHardware || config.alpha == AlphaOption::Keep {
        return None;
    }
    if config.bitrate_mode == VideoEncoderBitrateMode::Quantizer {
        return None;
    }
    if let Some(mode) = &config.scalability_mode {
        if decoder::codec_string(mode) != "L1T1" {
            return None;
        }
    }
    if config.framerate.is_some_and(|framerate| !(framerate > 0.0 && framerate.is_finite())) {
        return None;
    }
    Some(EncoderSettings {
        codec: codec.to_owned(),
        bitrate: config.bitrate.unwrap_or(0),
        constant_bitrate: config.bitrate_mode == VideoEncoderBitrateMode::Constant,
        width: config.width,
        height: config.height,
        display_width: config.display_width.unwrap_or(config.width),
        display_height: config.display_height.unwrap_or(config.height),
        framerate: config.framerate.unwrap_or(0.0),
        realtime: config.latency_mode == LatencyMode::Realtime,
        ..EncoderSettings::default()
    })
}

#[derive(Trace)]
#[gc(crate = libjs_rust)]
pub(crate) struct VideoEncoder {
    core: EncoderCore,
    /// The object itself, which it knows after its allocation.
    #[gc(untraced)]
    this: Cell<Option<Ref<VideoEncoder>>>,
}

impl Wrappable for VideoEncoder {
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

impl GetTheParent for VideoEncoder {
    fn get_the_parent(&self) -> Option<CppEventTarget> {
        None
    }
}

impl Encoder for VideoEncoder {
    const IS_VIDEO: bool = true;

    fn core(&self) -> &EncoderCore {
        &self.core
    }

    fn this(&self) -> Ref<Self> {
        self.this.get().expect("an encoder knows itself after allocation")
    }

    fn output_values(&self, cx: &CallContext, output: EncoderOutput) -> WebIdlResult<(Value, Value)> {
        let chunk = EncodedVideoChunk::from_encoded(output.is_key, output.timestamp, output.duration, output.data);
        let chunk = allocate(cx.vm(), |_| chunk);
        // https://w3c.github.io/webcodecs/#output-encodedvideochunks
        let decoder_config = output.decoder_config.map(|(settings, _)| VideoDecoderConfig {
            codec: Utf16String::from_utf8(&settings.codec),
            description: None,
            coded_width: Some(settings.width),
            coded_height: Some(settings.height),
            display_aspect_width: Some(settings.display_width),
            display_aspect_height: Some(settings.display_height),
            // NB: The encoders take the pixels as BT.709 in the limited range.
            color_space: Some(VideoColorSpaceInit {
                primaries: Some(VideoColorPrimaries::Bt709),
                transfer: Some(VideoTransferCharacteristics::Bt709),
                matrix: Some(VideoMatrixCoefficients::Bt709),
                full_range: Some(false),
            }),
            hardware_acceleration: HardwareAcceleration::NoPreference,
            optimize_for_latency: None,
            rotation: 0.0,
            flip: false,
        });
        let metadata = EncodedVideoChunkMetadata {
            decoder_config,
            svc: None,
        };
        Ok((chunk.to_js(cx)?, metadata.to_js(cx)?))
    }
}

impl VideoEncoder {
    /// https://w3c.github.io/webcodecs/#dom-videoencoder-videoencoder
    pub(crate) fn construct(cx: &mut CallContext, init: VideoEncoderInit) -> WebIdlResult<Ref<Self>> {
        let realm = cx.realm();
        let object = allocate(cx.vm(), |_| VideoEncoder {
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

    /// https://w3c.github.io/webcodecs/#dom-videoencoder-configure
    pub(crate) fn configure(&self, cx: &mut CallContext, config: VideoEncoderConfig) -> WebIdlResult<()> {
        let codec = decoder::codec_string(&config.codec);
        // 1. If config is not a valid VideoEncoderConfig, throw a TypeError.
        if !is_valid_config(&config, &codec) {
            return Err(Exception::TypeError(Utf16String::from_utf8("The encoder configuration is not valid")));
        }
        encoder::configure(self, cx.vm(), supported_settings(&config, &codec))
    }

    /// https://w3c.github.io/webcodecs/#dom-videoencoder-encode
    pub(crate) fn encode(
        &self,
        cx: &mut CallContext,
        frame: Ref<VideoFrame>,
        options: VideoEncoderEncodeOptions,
    ) -> WebIdlResult<()> {
        // 1. If the value of frame's [[Detached]] internal slot is true, throw a TypeError.
        // 3. Let frameClone hold the result of running the Clone VideoFrame algorithm with frame.
        // NB: The encoder takes the pixels of the frame now, which is what a clone would keep alive.
        let Some((pixels, width, height, timestamp, duration)) = frame.encoder_input() else {
            return Err(Exception::TypeError(Utf16String::from_utf8("The VideoFrame is closed")));
        };
        encoder::encode(
            self,
            cx.vm(),
            EncoderInput::Video {
                pixels,
                width,
                height,
                timestamp,
                duration,
                key_frame: options.key_frame,
            },
        )
    }

    pub(crate) fn flush(&self, cx: &mut CallContext) -> WebIdlResult<WebIdlPromise> {
        Ok(encoder::flush(self, cx.vm()))
    }

    /// https://w3c.github.io/webcodecs/#dom-videoencoder-reset
    pub(crate) fn reset(&self, cx: &mut CallContext) -> WebIdlResult<()> {
        encoder::reset_with_exception(self, cx.vm(), "AbortError", "The encoder was reset")
    }

    /// https://w3c.github.io/webcodecs/#dom-videoencoder-close
    pub(crate) fn close(&self, cx: &mut CallContext) -> WebIdlResult<()> {
        encoder::close_with_exception(self, cx.vm(), "AbortError", "The encoder was closed")
    }

    /// https://w3c.github.io/webcodecs/#dom-videoencoder-isconfigsupported
    pub(crate) fn is_config_supported(cx: &mut CallContext, config: VideoEncoderConfig) -> WebIdlResult<WebIdlPromise> {
        let (vm, realm) = (cx.vm(), cx.realm());
        let codec = decoder::codec_string(&config.codec);
        // 1. If config is not a valid VideoEncoderConfig, return a promise rejected with TypeError.
        if !is_valid_config(&config, &codec) {
            return Ok(create_rejected_promise_from_exception(
                vm,
                realm,
                Exception::TypeError(Utf16String::from_utf8("The encoder configuration is not valid")),
            ));
        }
        // 2.-4. Check the configuration's support, and resolve p with a support of a clone of config.
        let supported = supported_settings(&config, &codec).is_some();
        let support = VideoEncoderSupport {
            supported: Some(supported),
            config: Some(config),
        };
        let value = support.to_js(cx)?;
        // 5. Return p.
        Ok(create_resolved_promise(vm, realm, value))
    }
}
