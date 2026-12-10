/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

//! https://w3c.github.io/webcodecs/#videodecoder-interface

use core::cell::Cell;
use core::ffi::c_void;
use core::ptr::NonNull;

use ak::Utf16String;
use libjs_rust::api::{ArrayBuffer, ArrayBufferShared, Gc, Realm, Trace, Vm};

use crate::bindings::callback::CallbackFunction;
use crate::bindings::event_target::GetTheParent;
use crate::bindings::interface::{Ref, Wrappable, allocate, cell_if_abi};
use crate::bindings::promise::{WebIdlPromise, create_rejected_promise_from_exception, create_resolved_promise};
use crate::bindings::{CallContext, Exception, WebIdlResult};
use crate::web_codecs::audio_decoder::AudioDecoder;
use crate::web_codecs::decoder::{self, Decoder, DecoderCore, DecoderOutput};
use crate::web_codecs::encoded_video_chunk::EncodedVideoChunk;
use crate::web_codecs::video_color_space::VideoColorSpaceInit;
use crate::web_codecs::video_frame::{VideoFrame, VideoPixelFormat};
use crate::webidl::buffers::AllowSharedBufferSource;

/// The enumeration HardwareAcceleration of WebCodecs/VideoDecoder.idl.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub(crate) enum HardwareAcceleration {
    NoPreference,
    PreferHardware,
    PreferSoftware,
}

/// The enumeration CodecState of WebCodecs/VideoDecoder.idl.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub(crate) enum CodecState {
    Unconfigured,
    Configured,
    Closed,
}

/// The dictionary VideoDecoderInit of WebCodecs/VideoDecoder.idl, whose members the bindings convert.
pub(crate) struct VideoDecoderInit {
    pub(crate) output: CallbackFunction,
    pub(crate) error: CallbackFunction,
}

/// The dictionary VideoDecoderConfig of WebCodecs/VideoDecoder.idl, whose members the bindings convert.
#[derive(Clone)]
pub(crate) struct VideoDecoderConfig {
    pub(crate) codec: Utf16String,
    pub(crate) description: Option<AllowSharedBufferSource>,
    pub(crate) coded_width: Option<u32>,
    pub(crate) coded_height: Option<u32>,
    pub(crate) display_aspect_width: Option<u32>,
    pub(crate) display_aspect_height: Option<u32>,
    pub(crate) color_space: Option<VideoColorSpaceInit>,
    pub(crate) hardware_acceleration: HardwareAcceleration,
    pub(crate) optimize_for_latency: Option<bool>,
    pub(crate) rotation: f64,
    pub(crate) flip: bool,
}

/// The dictionary VideoDecoderSupport of WebCodecs/VideoDecoder.idl, whose members the bindings convert.
pub(crate) struct VideoDecoderSupport {
    pub(crate) supported: Option<bool>,
    pub(crate) config: Option<VideoDecoderConfig>,
}

/// https://w3c.github.io/webcodecs/#valid-videodecoderconfig
fn is_valid_config(config: &VideoDecoderConfig, codec: &str) -> bool {
    // 1. If config.codec is empty after stripping leading and trailing ASCII whitespace, return false.
    if decoder::is_blank_codec_string(codec) {
        return false;
    }
    // 2. If one of config.codedWidth or config.codedHeight is provided and the other isn't, return false.
    if config.coded_width.is_some() != config.coded_height.is_some() {
        return false;
    }
    // 3. If config.codedWidth = 0 or config.codedHeight = 0, return false.
    if config.coded_width == Some(0) || config.coded_height == Some(0) {
        return false;
    }
    // 4. If one of config.displayAspectWidth or config.displayAspectHeight is provided and the other isn't, return
    //    false.
    if config.display_aspect_width.is_some() != config.display_aspect_height.is_some() {
        return false;
    }
    // 5. If config.displayAspectWidth = 0 or config.displayAspectHeight = 0, return false.
    if config.display_aspect_width == Some(0) || config.display_aspect_height == Some(0) {
        return false;
    }
    // 6. If config.description is [detached], return false.
    if decoder::is_detached_description(config.description) {
        return false;
    }
    // 7. Return true.
    true
}

/// A copy of the description in a new ArrayBuffer, as a cloned configuration holds it.
pub(crate) fn clone_description(
    vm: &Vm,
    realm: Gc<Realm>,
    description: Option<AllowSharedBufferSource>,
) -> Option<AllowSharedBufferSource> {
    description.map(|description| {
        let bytes = decoder::description_bytes(Some(description));
        AllowSharedBufferSource::ArrayBuffer(ArrayBuffer::create_from_bytes(vm, realm, &bytes, ArrayBufferShared::No))
    })
}

#[derive(Trace)]
#[gc(crate = libjs_rust)]
pub(crate) struct VideoDecoder {
    core: DecoderCore,
    /// [[active decoder config]]'s display aspect, rotation and flip, which the frames it outputs take.
    #[gc(untraced)]
    display_aspect: Cell<Option<(u32, u32)>>,
    #[gc(untraced)]
    rotation: Cell<f64>,
    #[gc(untraced)]
    flip: Cell<bool>,
    /// The object itself, which it knows after its allocation.
    #[gc(untraced)]
    this: Cell<Option<Ref<VideoDecoder>>>,
}

impl Wrappable for VideoDecoder {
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

impl GetTheParent for VideoDecoder {
    fn get_the_parent(&self) -> Option<crate::bindings::event_target::CppEventTarget> {
        None
    }
}

impl Decoder for VideoDecoder {
    const IS_VIDEO: bool = true;

    fn core(&self) -> &DecoderCore {
        &self.core
    }

    fn this(&self) -> Ref<Self> {
        self.this.get().expect("a decoder knows itself after allocation")
    }
}

impl DecoderOutput for VideoFrame {
    fn discard(object: Ref<Self>) {
        object.discard();
    }
}

impl VideoDecoder {
    /// https://w3c.github.io/webcodecs/#dom-videodecoder-videodecoder
    pub(crate) fn construct(cx: &mut CallContext, init: VideoDecoderInit) -> WebIdlResult<Ref<Self>> {
        let realm = cx.realm();
        let object = allocate(cx.vm(), |_| VideoDecoder {
            core: DecoderCore::new(realm, init.output, init.error),
            display_aspect: Cell::new(None),
            rotation: Cell::new(0.0),
            flip: Cell::new(false),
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

    /// https://w3c.github.io/webcodecs/#dom-videodecoder-configure
    pub(crate) fn configure(&self, cx: &mut CallContext, config: VideoDecoderConfig) -> WebIdlResult<()> {
        let codec = decoder::codec_string(&config.codec);
        // 1. If config is not a valid VideoDecoderConfig, throw a TypeError.
        if !is_valid_config(&config, &codec) {
            return Err(Exception::TypeError(Utf16String::from_utf8("The decoder configuration is not valid")));
        }
        let description = decoder::description_bytes(config.description);
        decoder::configure(
            self,
            cx.vm(),
            &codec,
            &description,
            0,
            0,
            config.optimize_for_latency.unwrap_or(false),
        )?;
        self.display_aspect
            .set(config.display_aspect_width.zip(config.display_aspect_height));
        self.rotation.set(config.rotation);
        self.flip.set(config.flip);
        Ok(())
    }

    /// https://w3c.github.io/webcodecs/#dom-videodecoder-decode
    pub(crate) fn decode(&self, _: &mut CallContext, chunk: Ref<EncodedVideoChunk>) -> WebIdlResult<()> {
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

    /// https://w3c.github.io/webcodecs/#dom-videodecoder-reset
    pub(crate) fn reset(&self, cx: &mut CallContext) -> WebIdlResult<()> {
        // Run the Reset VideoDecoder algorithm with an AbortError DOMException.
        decoder::reset_with_exception(self, cx.vm(), "AbortError", "The decoder was reset")
    }

    /// https://w3c.github.io/webcodecs/#dom-videodecoder-close
    pub(crate) fn close(&self, cx: &mut CallContext) -> WebIdlResult<()> {
        // Run the Close VideoDecoder algorithm with an AbortError DOMException.
        decoder::close_with_exception(self, cx.vm(), "AbortError", "The decoder was closed")
    }

    /// https://w3c.github.io/webcodecs/#dom-videodecoder-isconfigsupported
    pub(crate) fn is_config_supported(cx: &mut CallContext, config: VideoDecoderConfig) -> WebIdlResult<WebIdlPromise> {
        let (vm, realm) = (cx.vm(), cx.realm());
        let codec = decoder::codec_string(&config.codec);
        // 1. If config is not a valid VideoDecoderConfig, return a promise rejected with TypeError.
        if !is_valid_config(&config, &codec) {
            return Ok(create_rejected_promise_from_exception(
                vm,
                realm,
                Exception::TypeError(Utf16String::from_utf8("The decoder configuration is not valid")),
            ));
        }
        // 2. Let p be a new Promise.
        // 3. Let checkSupportQueue be the result of starting a new parallel queue.
        // 4. Enqueue the following steps to checkSupportQueue:
        //     1. Let supported be the result of running the Check Configuration Support algorithm with config.
        let supported = decoder::is_registered_codec_string(&codec, true) && decoder::media_server_supports(&codec, true);
        //     2. Queue a task to run the following steps:
        //         1. Let decoderSupport be a newly constructed VideoDecoderSupport, initialized as follows:
        //             1. Set config to the result of running the Clone Configuration algorithm with config.
        //             2. Set supported to supported.
        //         2. Resolve p with decoderSupport.
        let config = VideoDecoderConfig {
            description: clone_description(vm, realm, config.description),
            ..config
        };
        let support = VideoDecoderSupport {
            supported: Some(supported),
            config: Some(config),
        };
        let value = crate::bindings::conversions::ToJs::to_js(support, cx)?;
        // 5. Return p.
        Ok(create_resolved_promise(vm, realm, value))
    }
}

/// The pixel format of a Gfx::BitmapFormat that the media server hands out frames in.
fn pixel_format(bitmap_format: u8) -> Option<VideoPixelFormat> {
    match bitmap_format {
        1 => Some(VideoPixelFormat::BGRX),
        2 => Some(VideoPixelFormat::BGRA),
        3 => Some(VideoPixelFormat::RGBX),
        4 => Some(VideoPixelFormat::RGBA),
        _ => None,
    }
}

/// The media server decoded a frame for the VideoDecoder.
///
/// # Safety
///
/// The pointers must be the live VM and the live cell of a VideoDecoder.
#[unsafe(no_mangle)]
#[allow(clippy::too_many_arguments)]
pub unsafe extern "C" fn web_rust_codecs_decoder_video_frame(
    vm: *mut c_void,
    cell: *mut c_void,
    timestamp: i64,
    has_duration: bool,
    duration: i64,
    width: u32,
    height: u32,
    bitmap_format: u8,
    pixels: ak::Span<'_, u8>,
) {
    // SAFETY: The caller passes the live VM.
    let vm = unsafe { &*vm.cast::<Vm>() };
    // SAFETY: The caller passes a live cell of a VideoDecoder.
    let Some(decoder) = (unsafe { cell_if_abi::<VideoDecoder>(cell) }) else {
        return;
    };
    let Some(format) = pixel_format(bitmap_format) else {
        decoder::failed(decoder, vm, false);
        return;
    };
    let pixels = pixels.as_slice();
    let expected = (width as usize).checked_mul(height as usize).and_then(|count| count.checked_mul(4));
    if width == 0 || height == 0 || expected != Some(pixels.len()) {
        decoder::failed(decoder, vm, false);
        return;
    }
    let duration = has_duration.then(|| u64::try_from(duration).unwrap_or(0));
    let frame = VideoFrame::from_decoded(
        decoder.core.realm,
        format,
        width,
        height,
        pixels.to_vec(),
        timestamp,
        duration,
        decoder.display_aspect.get(),
        decoder.rotation.get(),
        decoder.flip.get(),
    );
    match frame {
        Ok(frame) => {
            let frame = allocate(vm, |_| frame);
            decoder::queue_output(decoder, vm, frame);
        }
        Err(_) => decoder::failed(decoder, vm, false),
    }
}

/// The media server took a chunk of the decoder's queue.
///
/// # Safety
///
/// The pointers must be the live VM and the live cell of a VideoDecoder or an AudioDecoder.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn web_rust_codecs_decoder_chunk_consumed(vm: *mut c_void, cell: *mut c_void) {
    // SAFETY: The caller passes the live VM.
    let vm = unsafe { &*vm.cast::<Vm>() };
    // SAFETY: The caller passes a live cell of a decoder.
    if let Some(decoder) = unsafe { cell_if_abi::<VideoDecoder>(cell) } {
        decoder::chunk_consumed(decoder, vm);
    } else if let Some(decoder) = unsafe { cell_if_abi::<AudioDecoder>(cell) } {
        decoder::chunk_consumed(decoder, vm);
    }
}

/// The media server created the decoder (flush ID 0) or ended a flush.
///
/// # Safety
///
/// The pointers must be the live VM and the live cell of a VideoDecoder or an AudioDecoder.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn web_rust_codecs_decoder_flushed(vm: *mut c_void, cell: *mut c_void, flush_id: u64) {
    // SAFETY: The caller passes the live VM.
    let vm = unsafe { &*vm.cast::<Vm>() };
    // SAFETY: The caller passes a live cell of a decoder.
    if let Some(decoder) = unsafe { cell_if_abi::<VideoDecoder>(cell) } {
        decoder::flushed(decoder, vm, flush_id);
    } else if let Some(decoder) = unsafe { cell_if_abi::<AudioDecoder>(cell) } {
        decoder::flushed(decoder, vm, flush_id);
    }
}

/// The decoder of the media server failed, and no longer answers.
///
/// # Safety
///
/// The pointers must be the live VM and the live cell of a VideoDecoder or an AudioDecoder.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn web_rust_codecs_decoder_failed(
    vm: *mut c_void,
    cell: *mut c_void,
    is_not_supported: bool,
    _message: ak::Span<'_, u8>,
) {
    // SAFETY: The caller passes the live VM.
    let vm = unsafe { &*vm.cast::<Vm>() };
    // SAFETY: The caller passes a live cell of a decoder.
    if let Some(decoder) = unsafe { cell_if_abi::<VideoDecoder>(cell) } {
        decoder::failed(decoder, vm, is_not_supported);
    } else if let Some(decoder) = unsafe { cell_if_abi::<AudioDecoder>(cell) } {
        decoder::failed(decoder, vm, is_not_supported);
    }
}
