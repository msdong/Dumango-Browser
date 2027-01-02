/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

//! ImageDecoder, https://w3c.github.io/webcodecs/#imagedecoder-interface
//!
//! The images are decoded by the sandboxed ImageDecoder process, which WebCodecs/ImageDecoderBridge.cpp reaches, never in
//! this process. The bridge does one piece of work at a time: a probe, which decodes the encoded data that has arrived so
//! far and tells the tracks, or the decoding of one frame of the image that the latest probe found. This object decides
//! what comes next, so its codec work queue is a single flight of such requests.

use core::cell::{Cell, RefCell};
use core::ffi::c_void;

use ak::Utf16String;
use libjs_rust::api::{
    ArrayBuffer, CellRoot, EmbedderCell, Gc, GcRefCell, MarkedVec, Must as _, PropertyKey, Realm, Trace, TypedArrayBase,
    TypedArrayKind, Value, Vm, detach_array_buffer,
};

use crate::bindings::conversions::{ArrayBufferView, BufferSource, ToJs};
use crate::bindings::interface::{
    Ref, Wrappable, Wrapped, allocate, cell_if_abi, with_temporary_execution_context_and_callbacks,
};
use crate::bindings::promise::{
    TaskSource, WebIdlPromise, create_promise, create_rejected_promise_from_exception, create_resolved_promise,
    mark_promise_as_handled, queue_a_global_task, react_to_promise, reject_promise_with_exception, resolve_promise,
};
use crate::bindings::{CallContext, Exception, WebIdlResult};
use crate::html::image_bitmap::ColorSpaceConversion;
use crate::streams::readable_stream::{ReadableStream, ReadableStreamReader, is_readable_stream_locked};
use crate::streams::readable_stream_default_reader::ReadableStreamDefaultReader;
use crate::streams::readable_stream_generic_reader::ReadableStreamGenericReader;
use crate::web_codecs::encoded_chunk::{data_clone_error, take_chunk_data};
use crate::web_codecs::image_track::ImageTrack;
use crate::web_codecs::image_track_list::ImageTrackList;
use crate::web_codecs::video_frame::{VideoFrame, VideoPixelFormat};
use crate::webidl::buffers::AllowSharedBufferSource;

unsafe extern "C" {
    fn web_codecs_image_decoder_create(decoder: *mut c_void) -> u64;
    fn web_codecs_image_decoder_probe(decoder_id: u64, data: ak::Span<'_, u8>, probe_id: u64);
    fn web_codecs_image_decoder_decode_frame(decoder_id: u64, frame_index: u32, request_id: u64);
    fn web_codecs_image_decoder_destroy(decoder_id: u64);
    fn web_codecs_image_decoder_classify_type(r#type: ak::Span<'_, u8>) -> u8;
}

/// How the bridge classifies a MIME type, see web_codecs_image_decoder_classify_type().
const TYPE_INVALID: u8 = 0;
const TYPE_SUPPORTED: u8 = 3;

fn classify_type(r#type: &str) -> u8 {
    // SAFETY: The string is lent for the call.
    unsafe { web_codecs_image_decoder_classify_type(ak::Span::new(r#type.as_bytes())) }
}

/// The typedef ImageBufferSource of WebCodecs/ImageDecoder.idl.
pub(crate) enum ImageBufferSource {
    ArrayBuffer(Gc<ArrayBuffer>),
    SharedArrayBuffer(Gc<ArrayBuffer>),
    ArrayBufferView(ArrayBufferView),
    ReadableStream(Ref<ReadableStream>),
}

/// The dictionary ImageDecoderInit of WebCodecs/ImageDecoder.idl, whose members the bindings convert.
pub(crate) struct ImageDecoderInit<'vm> {
    pub(crate) r#type: Utf16String,
    pub(crate) data: ImageBufferSource,
    // NB: The ImageDecoder process converts every image to sRGB, and scales none, which the specification allows.
    #[allow(dead_code)]
    pub(crate) color_space_conversion: ColorSpaceConversion,
    pub(crate) desired_width: Option<u32>,
    pub(crate) desired_height: Option<u32>,
    pub(crate) prefer_animation: Option<bool>,
    pub(crate) transfer: MarkedVec<'vm, Gc<ArrayBuffer>>,
}

/// The dictionary ImageDecodeOptions of WebCodecs/ImageDecoder.idl.
pub(crate) struct ImageDecodeOptions {
    pub(crate) frame_index: u32,
    // NB: No image is decoded progressively, so every result is a complete frame.
    #[allow(dead_code)]
    pub(crate) complete_frames_only: bool,
}

/// The dictionary ImageDecodeResult of WebCodecs/ImageDecoder.idl.
pub(crate) struct ImageDecodeResult {
    pub(crate) image: Ref<VideoFrame>,
    pub(crate) complete: bool,
}

/// An entry of [[pending decode promises]], with the frame that its control message decodes.
#[derive(Trace, Clone, Copy)]
#[gc(crate = libjs_rust)]
struct PendingDecode {
    promise: WebIdlPromise,
    #[gc(untraced)]
    id: u64,
    #[gc(untraced)]
    frame_index: u32,
    /// Whether the codec work for it is done, and a queued task settles it unless a reset comes first.
    #[gc(untraced)]
    done: bool,
}

/// What the latest probe found out about the image.
#[derive(Clone, Copy)]
struct ImageInfo {
    animated: bool,
    frame_count: u32,
    loop_count: u32,
}

/// The request that the bridge works on.
#[derive(Clone, Copy, PartialEq, Eq)]
enum Work {
    Probe(u64),
    Frame { request_id: u64, decode_id: u64 },
}

#[derive(Trace)]
#[gc(crate = libjs_rust)]
pub(crate) struct ImageDecoder {
    realm: Gc<Realm>,
    /// [[type]]
    #[gc(untraced)]
    r#type: RefCell<Utf16String>,
    /// [[complete]]
    #[gc(untraced)]
    complete: Cell<bool>,
    /// [[completed promise]]
    completed: WebIdlPromise,
    /// [[ImageTrackList]]
    tracks: Ref<ImageTrackList>,
    /// [[prefer animation]]
    #[gc(untraced)]
    prefer_animation: Option<bool>,
    /// [[closed]]
    #[gc(untraced)]
    closed: Cell<bool>,
    /// [[pending decode promises]], in the order of their control messages.
    pending: GcRefCell<Vec<PendingDecode>>,
    /// [[tracks established]]
    #[gc(untraced)]
    tracks_established: Cell<bool>,
    /// Whether the control message to configure the image decoder found the type supported.
    #[gc(untraced)]
    configured: Cell<bool>,
    /// [[encoded data]]
    #[gc(untraced)]
    encoded: RefCell<Vec<u8>>,
    /// Whether [[encoded data]] grew since the latest probe.
    #[gc(untraced)]
    probe_is_stale: Cell<bool>,
    /// How much encoded data a probe of data that is still arriving waits for after one failed, so that data which
    /// cannot be decoded yet is not decoded again for each chunk.
    #[gc(untraced)]
    next_probe_length: Cell<usize>,
    /// Whether a frame waits for more data, because decoding it from the data so far failed.
    #[gc(untraced)]
    frame_needs_data: Cell<bool>,
    #[gc(untraced)]
    info: Cell<Option<ImageInfo>>,
    /// The duration of each frame, in milliseconds.
    #[gc(untraced)]
    durations: RefCell<Vec<u32>>,
    /// The reader of a ReadableStream that the data comes from, while it is read.
    reader: GcRefCell<Option<Ref<ReadableStreamDefaultReader>>>,
    #[gc(untraced)]
    bridge_id: Cell<u64>,
    #[gc(untraced)]
    work: Cell<Option<Work>>,
    #[gc(untraced)]
    next_id: Cell<u64>,
    /// Keeps the object alive while the bridge works for it, as the bridge holds its cell.
    #[gc(untraced)]
    keep_alive: RefCell<Option<CellRoot<EmbedderCell<Wrapped<ImageDecoder>>>>>,
    /// The object itself, which it knows after its allocation.
    #[gc(untraced)]
    this: Cell<Option<Ref<ImageDecoder>>>,
}

impl Wrappable for ImageDecoder {
    fn relevant_realm(&self) -> Option<Gc<Realm>> {
        Some(self.realm)
    }

    const FINALIZES: bool = true;

    fn finalize(object: Ref<Self>) {
        object.release_codec();
    }
}

fn dom_exception(name: &'static str, message: &str) -> Exception {
    Exception::Dom(name, Utf16String::from_utf8(message))
}

/// The bytes of a buffer source, or None if it is detached or out of bounds.
fn buffer_source_bytes(source: BufferSource) -> Option<Vec<u8>> {
    let extent = source.extent();
    if extent.buffer.is_detached() || extent.is_out_of_bounds {
        return None;
    }
    // SAFETY: Copying runs no script and allocates no cell, so nothing detaches or resizes the buffer meanwhile.
    Some(unsafe { source.with_bytes(<[u8]>::to_vec) })
}

impl ImageBufferSource {
    fn as_allow_shared_buffer_source(&self) -> Option<AllowSharedBufferSource> {
        match self {
            Self::ArrayBuffer(buffer) => Some(AllowSharedBufferSource::ArrayBuffer(*buffer)),
            Self::SharedArrayBuffer(buffer) => Some(AllowSharedBufferSource::SharedArrayBuffer(*buffer)),
            Self::ArrayBufferView(view) => Some(AllowSharedBufferSource::ArrayBufferView(view.clone())),
            Self::ReadableStream(_) => None,
        }
    }
}

impl ImageDecoder {
    fn this(&self) -> Ref<Self> {
        self.this.get().expect("an image decoder knows itself after allocation")
    }

    fn next_id(&self) -> u64 {
        let id = self.next_id.get() + 1;
        self.next_id.set(id);
        id
    }

    /// https://w3c.github.io/webcodecs/#dom-imagedecoder-imagedecoder
    pub(crate) fn construct(cx: &mut CallContext, init: ImageDecoderInit<'_>) -> WebIdlResult<Ref<Self>> {
        let (vm, realm) = (cx.vm(), cx.realm());
        let type_string = String::from_utf16_lossy(&init.r#type.to_utf16());

        // 1. If init is not valid ImageDecoderInit, throw a TypeError.
        // AD-HOC: Like other engines, and as WPT expects, a valid MIME type that is not an image type makes decode()
        //         and tracks.ready fail with NotSupportedError, rather than the constructor throw.
        if classify_type(&type_string) == TYPE_INVALID {
            return Err(Exception::type_error("The type is not a valid MIME type"));
        }
        let buffer_bytes = match &init.data {
            ImageBufferSource::ReadableStream(stream) => {
                if stream.disturbed() || is_readable_stream_locked(*stream) {
                    return Err(Exception::type_error("The stream is disturbed or locked"));
                }
                None
            }
            source => {
                let source = BufferSource::from(source.as_allow_shared_buffer_source().expect("a buffer source"));
                match buffer_source_bytes(source) {
                    None => return Err(Exception::type_error("The data is detached")),
                    Some(bytes) if bytes.is_empty() => return Err(Exception::type_error("The data is empty")),
                    Some(bytes) => Some(bytes),
                }
            }
        };
        if init.desired_width.is_some() != init.desired_height.is_some() {
            return Err(Exception::type_error("desiredWidth and desiredHeight must be given together"));
        }

        // 2. If init.transfer contains more than one reference to the same ArrayBuffer, then throw a DataCloneError.
        // 3. For each transferable in init.transfer: if [[Detached]] is true, then throw a DataCloneError.
        let transfer: Vec<Gc<ArrayBuffer>> = (0..init.transfer.len()).filter_map(|index| init.transfer.get(index)).collect();
        for (index, buffer) in transfer.iter().enumerate() {
            if transfer[..index].contains(buffer) {
                return Err(data_clone_error("The transfer list names an ArrayBuffer twice"));
            }
        }
        if transfer.iter().any(|buffer| buffer.is_detached()) {
            return Err(data_clone_error("The transfer list names a detached ArrayBuffer"));
        }

        // 4.-17. Let d be a new ImageDecoder object, initialized as the steps say.
        let ready = create_promise(vm, realm);
        mark_promise_as_handled(vm, ready);
        let tracks = allocate(vm, |_| ImageTrackList {
            ready,
            tracks: GcRefCell::new(Vec::new()),
            selected_index: Cell::new(-1),
        });
        let completed = create_promise(vm, realm);
        mark_promise_as_handled(vm, completed);
        let decoder = allocate(vm, |_| ImageDecoder {
            realm,
            r#type: RefCell::new(init.r#type.clone()),
            complete: Cell::new(false),
            completed,
            tracks,
            prefer_animation: init.prefer_animation,
            closed: Cell::new(false),
            pending: GcRefCell::new(Vec::new()),
            tracks_established: Cell::new(false),
            configured: Cell::new(false),
            encoded: RefCell::new(Vec::new()),
            probe_is_stale: Cell::new(false),
            next_probe_length: Cell::new(0),
            frame_needs_data: Cell::new(false),
            info: Cell::new(None),
            durations: RefCell::new(Vec::new()),
            reader: GcRefCell::new(None),
            bridge_id: Cell::new(0),
            work: Cell::new(None),
            next_id: Cell::new(0),
            keep_alive: RefCell::new(None),
            this: Cell::new(None),
        });
        decoder.this.set(Some(decoder));
        // SAFETY: The cell stays live while the bridge lists it, as finalizing the object removes it.
        decoder
            .bridge_id
            .set(unsafe { web_codecs_image_decoder_create(decoder.as_ptr().cast()) });

        match init.data {
            // 18. If init's data member is of type ReadableStream:
            ImageBufferSource::ReadableStream(stream) => {
                // 1.-2. Assign a new list to [[encoded data]], and false to [[complete]].
                // 3.-4. Queue a control message to configure the image decoder with init, and process the queue.
                Self::queue_configure(decoder, vm, type_string);
                // 5. Let reader be the result of getting a reader for data.
                let reader = ReadableStream::get_a_reader(stream, vm)?;
                *decoder.reader.borrow_mut(vm) = Some(reader);
                // 6. In parallel, perform the Fetch Stream Data Loop on d with reader.
                Self::fetch_stream_data(decoder, vm);
                // 20. For each transferable in init.transfer: perform DetachArrayBuffer on transferable.
                for buffer in transfer {
                    detach_array_buffer(vm, buffer, None)?;
                }
            }
            // 19. Otherwise:
            data => {
                // 1.-3. Assign a copy of init.data to [[encoded data]].
                // 20. For each transferable in init.transfer: perform DetachArrayBuffer on transferable.
                let source = data.as_allow_shared_buffer_source().expect("a buffer source");
                let bytes = if init.transfer.len() > 0 {
                    take_chunk_data(vm, source, &init.transfer)?
                } else {
                    buffer_bytes.expect("the bytes of a buffer source")
                };
                *decoder.encoded.borrow_mut() = bytes;
                decoder.probe_is_stale.set(true);
                // 4. Assign true to [[complete]].
                decoder.complete.set(true);
                // 5. Resolve [[completed promise]].
                resolve_promise(vm, completed, Value::UNDEFINED);
                // 6.-8. Queue control messages to configure the image decoder with init and to decode track metadata,
                //       and process the queue.
                Self::queue_configure(decoder, vm, type_string);
            }
        }

        // 21. Return d.
        Ok(decoder)
    }

    /// The control message to configure the image decoder, after which the decoding of track metadata starts. Runs as
    /// a task, so that a decoder that turns out unsupported fails the decode() calls made right after construction.
    fn queue_configure(decoder: Ref<Self>, vm: &Vm, type_string: String) {
        let supported = classify_type(&type_string) == TYPE_SUPPORTED;
        queue_a_global_task(
            vm,
            decoder.realm.global_object(),
            TaskSource::Unspecified,
            (decoder, supported),
            |vm, (decoder, supported)| {
                if decoder.closed.get() {
                    return;
                }
                // 1.-2. If the type is not supported, run the Close ImageDecoder algorithm with a NotSupportedError.
                if !supported {
                    with_temporary_execution_context_and_callbacks(decoder.realm, || {
                        decoder.close_with(vm, || dom_exception("NotSupportedError", "The image type is not supported"));
                    });
                    return;
                }
                // 3.-6. Assign [[codec implementation]] and configure it, then decode the track metadata.
                decoder.configured.set(true);
                Self::advance(decoder, vm);
            },
        );
    }

    /// https://w3c.github.io/webcodecs/#imagedecoder-fetch-stream-data-loop
    fn fetch_stream_data(decoder: Ref<Self>, vm: &Vm) {
        let Some(reader) = *decoder.reader.borrow() else {
            return;
        };
        // 1.-2. Read a chunk from reader given readRequest.
        let Ok(promise) = ReadableStreamDefaultReader::read(&reader, &mut CallContext::new(vm, decoder.realm)) else {
            return;
        };
        react_to_promise(
            vm,
            promise,
            decoder,
            Some(|cx, decoder, result| {
                Self::stream_chunk(decoder, cx.vm(), result);
                Ok(Value::UNDEFINED)
            }),
            // error steps: queue a task to run the Close ImageDecoder algorithm with a NotReadableError.
            Some(|cx, decoder, _| {
                *decoder.reader.borrow_mut(cx.vm()) = None;
                Self::queue_close(decoder, cx.vm(), "NotReadableError", "The stream could not be read");
                Ok(Value::UNDEFINED)
            }),
        );
    }

    fn stream_chunk(decoder: Ref<Self>, vm: &Vm, result: Value) {
        // 1. If [[closed]] is true, abort these steps.
        if decoder.closed.get() || !result.is_object() {
            return;
        }
        let result = result.as_object();
        let done = result.get(vm, &PropertyKey::from_utf8("done")).must();
        if done.as_bool() {
            // close steps:
            *decoder.reader.borrow_mut(vm) = None;
            // 1. Assign true to [[complete]].
            decoder.complete.set(true);
            // 2. Resolve [[completed promise]].
            resolve_promise(vm, decoder.completed, Value::UNDEFINED);
            Self::advance(decoder, vm);
            return;
        }
        let value = result.get(vm, &PropertyKey::from_utf8("value")).must();
        let chunk = value
            .is_object()
            .then(|| value.as_object().downcast::<TypedArrayBase>())
            .flatten()
            .filter(|typed_array| typed_array.kind() == TypedArrayKind::Uint8Array);
        // 2. If chunk is not a Uint8Array object, queue a task to run the Close ImageDecoder algorithm with a DataError.
        let Some(chunk) = chunk else {
            Self::queue_close(decoder, vm, "DataError", "The stream gave a chunk that is not a Uint8Array");
            return;
        };
        // 3.-4. Append the bytes to [[encoded data]].
        if let Some(bytes) = buffer_source_bytes(BufferSource::TypedArray(chunk))
            && !bytes.is_empty()
        {
            decoder.encoded.borrow_mut().extend_from_slice(&bytes);
            decoder.probe_is_stale.set(true);
            decoder.frame_needs_data.set(false);
        }
        // 5.-6. Run the Establish Tracks or the Update Tracks algorithm.
        Self::advance(decoder, vm);
        // 7. Run the Fetch Stream Data Loop algorithm with reader.
        Self::fetch_stream_data(decoder, vm);
    }

    fn queue_close(decoder: Ref<Self>, vm: &Vm, name: &'static str, message: &'static str) {
        queue_a_global_task(
            vm,
            decoder.realm.global_object(),
            TaskSource::Unspecified,
            (decoder, name, message),
            |vm, (decoder, name, message)| {
                if decoder.closed.get() {
                    return;
                }
                with_temporary_execution_context_and_callbacks(decoder.realm, || {
                    decoder.close_with(vm, || dom_exception(name, message));
                });
            },
        );
    }

    fn set_work(&self, work: Option<Work>) {
        self.work.set(work);
        let mut keep_alive = self.keep_alive.borrow_mut();
        if work.is_some() {
            if keep_alive.is_none() {
                *keep_alive = Some(CellRoot::new(self.this()));
            }
        } else {
            *keep_alive = None;
        }
    }

    fn start_probe(decoder: Ref<Self>) {
        let probe_id = decoder.next_id();
        decoder.probe_is_stale.set(false);
        decoder.set_work(Some(Work::Probe(probe_id)));
        let encoded = decoder.encoded.borrow();
        // SAFETY: The bytes are lent for the call, and the plugin copies them.
        unsafe { web_codecs_image_decoder_probe(decoder.bridge_id.get(), ak::Span::new(&encoded), probe_id) };
    }

    /// Runs the codec work that can run now: the decoding of track metadata, the Update Tracks algorithm, and the
    /// control messages to decode a frame, one at a time and in order.
    fn advance(decoder: Ref<Self>, vm: &Vm) {
        loop {
            if decoder.closed.get() || !decoder.configured.get() || decoder.work.get().is_some() {
                return;
            }
            let length = decoder.encoded.borrow().len();
            let has_data = length > 0 && (decoder.complete.get() || length >= decoder.next_probe_length.get());

            // Establish Tracks, https://w3c.github.io/webcodecs/#imagedecoder-establish-tracks
            if !decoder.tracks_established.get() {
                if decoder.probe_is_stale.get() && has_data {
                    Self::start_probe(decoder);
                } else if decoder.complete.get() && !decoder.probe_is_stale.get() {
                    // 2.1. If [[encoded data]] does not tell the tracks and complete is true, close the decoder.
                    Self::queue_close(decoder, vm, "EncodingError", "The image could not be decoded");
                }
                return;
            }

            let Some(head) = decoder.pending.borrow().iter().find(|entry| !entry.done).copied() else {
                // Update Tracks, https://w3c.github.io/webcodecs/#imagedecoder-update-tracks, once all data arrived.
                if decoder.probe_is_stale.get() && decoder.complete.get() {
                    Self::start_probe(decoder);
                }
                return;
            };
            let info = decoder.info.get().expect("established tracks come with the image's details");

            // Decode Complete Frame, https://w3c.github.io/webcodecs/#imagedecoder-decode-complete-frame
            // 4. Wait for [[encoded data]] to hold the whole frame, to be found malformed, or for complete to be true.
            //    NB: A frame of an animation is whole once the decoder tells it, while a still image waits for all data.
            let complete = decoder.complete.get();
            let frame_is_known = head.frame_index < info.frame_count;
            let frame_is_whole = complete || (info.animated && !decoder.frame_needs_data.get());
            if frame_is_known && frame_is_whole && !decoder.probe_is_stale.get() {
                let request_id = decoder.next_id();
                decoder.set_work(Some(Work::Frame {
                    request_id,
                    decode_id: head.id,
                }));
                // SAFETY: The call allocates no cell, and answers later.
                unsafe {
                    web_codecs_image_decoder_decode_frame(decoder.bridge_id.get(), head.frame_index, request_id)
                };
                return;
            }
            if decoder.probe_is_stale.get() && has_data && (complete || !frame_is_known || !frame_is_whole) {
                Self::start_probe(decoder);
                return;
            }
            if !complete {
                return;
            }
            // 6. If [[encoded data]] does not hold the whole frame, run the Reject Infeasible Decode algorithm.
            Self::settle_later(decoder, vm, head.id, Err(Exception::RangeError(Utf16String::from_utf8(
                "The frame index is out of range",
            ))));
        }
    }

    /// Marks the pending decode as done, and queues a task to settle it unless a reset or close comes first.
    /// https://w3c.github.io/webcodecs/#imagedecoder-resolve-decode
    /// https://w3c.github.io/webcodecs/#imagedecoder-reject-infeasible-decode
    fn settle_later(decoder: Ref<Self>, vm: &Vm, decode_id: u64, result: Result<Ref<VideoFrame>, Exception>) {
        if let Some(entry) = decoder
            .pending
            .borrow_mut(vm)
            .iter_mut()
            .find(|entry| entry.id == decode_id)
        {
            entry.done = true;
        }
        match result {
            Ok(frame) => queue_a_global_task(
                vm,
                decoder.realm.global_object(),
                TaskSource::Unspecified,
                (decoder, frame, decode_id),
                |vm, (decoder, frame, decode_id)| {
                    // 1. If [[closed]] is true or promise is not an element of [[pending decode promises]], abort.
                    let Some(promise) = decoder.take_pending(vm, decode_id) else {
                        frame.discard();
                        return;
                    };
                    // 2.-4. Remove promise from [[pending decode promises]], and resolve it with result.
                    with_temporary_execution_context_and_callbacks(decoder.realm, || {
                        let cx = CallContext::new(vm, decoder.realm);
                        let result = ImageDecodeResult {
                            image: frame,
                            complete: true,
                        };
                        match result.to_js(&cx) {
                            Ok(value) => resolve_promise(vm, promise, value),
                            Err(_) => frame.discard(),
                        }
                    });
                },
            ),
            Err(exception) => {
                // NB: Only RangeError comes here, which the task creates in the decoder's realm.
                debug_assert!(matches!(exception, Exception::RangeError(_)));
                queue_a_global_task(
                    vm,
                    decoder.realm.global_object(),
                    TaskSource::Unspecified,
                    (decoder, decode_id),
                    |vm, (decoder, decode_id)| {
                        let Some(promise) = decoder.take_pending(vm, decode_id) else {
                            return;
                        };
                        with_temporary_execution_context_and_callbacks(decoder.realm, || {
                            reject_promise_with_exception(
                                vm,
                                promise,
                                Exception::RangeError(Utf16String::from_utf8("The frame index is out of range")),
                            );
                        });
                    },
                )
            }
        };
    }

    fn take_pending(&self, vm: &Vm, decode_id: u64) -> Option<WebIdlPromise> {
        if self.closed.get() {
            return None;
        }
        let mut pending = self.pending.borrow_mut(vm);
        let index = pending.iter().position(|entry| entry.id == decode_id)?;
        Some(pending.remove(index).promise)
    }

    /// The bridge probed the encoded data.
    fn probed(decoder: Ref<Self>, vm: &Vm, probe_id: u64, info: Option<(ImageInfo, Vec<u32>)>) {
        if decoder.work.get() != Some(Work::Probe(probe_id)) {
            return;
        }
        decoder.set_work(None);
        if decoder.closed.get() {
            return;
        }
        let Some((info, durations)) = info else {
            // A probe of all the data that fails finds the data malformed; one of some of it waits for more.
            if decoder.complete.get() && !decoder.probe_is_stale.get() {
                Self::queue_close(decoder, vm, "EncodingError", "The image could not be decoded");
            } else {
                let length = decoder.encoded.borrow().len();
                decoder
                    .next_probe_length
                    .set(length.saturating_add((length / 4).max(16 * 1024)));
                Self::advance(decoder, vm);
            }
            return;
        };

        decoder.next_probe_length.set(0);
        let previous = decoder.info.replace(Some(info));
        *decoder.durations.borrow_mut() = durations;
        if !decoder.tracks_established.get() {
            Self::establish_tracks(decoder, vm, info);
        } else if previous.is_some_and(|previous| info.frame_count > previous.frame_count) {
            // Update Tracks: queue a task to assign the new frame count to the track.
            queue_a_global_task(
                vm,
                decoder.realm.global_object(),
                TaskSource::Unspecified,
                (decoder, info.frame_count),
                |_, (decoder, frame_count)| {
                    if let Some(track) = decoder.tracks.tracks.borrow().first() {
                        track.frame_count.set(track.frame_count.get().max(frame_count));
                    }
                },
            );
        }
        Self::advance(decoder, vm);
    }

    /// https://w3c.github.io/webcodecs/#imagedecoder-establish-tracks
    fn establish_tracks(decoder: Ref<Self>, vm: &Vm, info: ImageInfo) {
        // NB: Every image that the ImageDecoder process decodes has one track, which Get Default Selected Track Index
        //     selects whatever [[prefer animation]] says.
        let _ = decoder.prefer_animation;
        // 8.-9. Assign the selected track index, and true to [[tracks established]].
        decoder.tracks_established.set(true);
        // 10. Queue a task to assign the new track list, the selected index, and resolve [[ready promise]].
        queue_a_global_task(
            vm,
            decoder.realm.global_object(),
            TaskSource::Unspecified,
            (decoder, info.animated, info.frame_count, info.loop_count),
            |vm, (decoder, animated, frame_count, loop_count)| {
                if decoder.closed.get() {
                    return;
                }
                let info = ImageInfo {
                    animated,
                    frame_count,
                    loop_count,
                };
                // 5. For each image track found in [[encoded data]], let newTrack be a new ImageTrack.
                // NB: The decoder tells how often an animation plays, 0 for forever, while the repetition count is how
                //     often it repeats after it played once.
                let repetition_count = if !info.animated {
                    0.0
                } else if info.loop_count == 0 {
                    f32::INFINITY
                } else {
                    (info.loop_count - 1) as f32
                };
                let track = allocate(vm, |_| ImageTrack {
                    decoder,
                    index: 0,
                    animated: info.animated,
                    frame_count: Cell::new(info.frame_count),
                    repetition_count,
                    selected: Cell::new(true),
                });
                *decoder.tracks.tracks.borrow_mut(vm) = vec![track];
                decoder.tracks.selected_index.set(0);
                with_temporary_execution_context_and_callbacks(decoder.realm, || {
                    resolve_promise(vm, decoder.tracks.ready, Value::UNDEFINED);
                });
            },
        );
    }

    /// The bridge decoded a frame, or failed to.
    #[allow(clippy::too_many_arguments)]
    fn frame_decoded(decoder: Ref<Self>, vm: &Vm, request_id: u64, frame: Option<(VideoPixelFormat, u32, u32, Vec<u8>)>) {
        let Some(Work::Frame {
            request_id: expected,
            decode_id,
        }) = decoder.work.get()
        else {
            return;
        };
        if expected != request_id {
            return;
        }
        decoder.set_work(None);
        if decoder.closed.get() {
            return;
        }
        // NB: A reset took the decode away while the frame was decoded.
        let Some(entry) = decoder.pending.borrow().iter().find(|entry| entry.id == decode_id).copied() else {
            Self::advance(decoder, vm);
            return;
        };

        let Some((format, width, height, pixels)) = frame else {
            // 8. If decoding produces an error, run the Fatally Reject Bad Data algorithm.
            //    NB: A frame of an animation that is still arriving fails until all of it is there.
            if !decoder.complete.get() {
                decoder.frame_needs_data.set(true);
                Self::advance(decoder, vm);
                return;
            }
            Self::queue_close(decoder, vm, "EncodingError", "The frame could not be decoded");
            return;
        };

        // 11. Let decodeResult be a new ImageDecodeResult, whose image is a VideoFrame with the output, its timestamp
        //     and its duration.
        let info = decoder.info.get().expect("a decoded frame comes with the image's details");
        let (timestamp, duration) = {
            let durations = decoder.durations.borrow();
            let index = entry.frame_index as usize;
            let elapsed: u64 = durations.iter().take(index).map(|&duration| u64::from(duration)).sum();
            let duration = info
                .animated
                .then(|| durations.get(index).map(|&duration| u64::from(duration) * 1000))
                .flatten();
            (i64::try_from(elapsed * 1000).unwrap_or(i64::MAX), duration)
        };
        match VideoFrame::from_decoded(decoder.realm, format, width, height, pixels, timestamp, duration, None, 0.0, false) {
            Ok(frame) => {
                let frame = allocate(vm, |_| frame);
                // 12. Run the Resolve Decode algorithm with promise and decodeResult.
                Self::settle_later(decoder, vm, decode_id, Ok(frame));
            }
            Err(_) => Self::queue_close(decoder, vm, "EncodingError", "The frame could not be decoded"),
        }
        Self::advance(decoder, vm);
    }

    /// The ImageTrack setter of selected, https://w3c.github.io/webcodecs/#dom-imagetrack-selected
    pub(crate) fn select_track(decoder: Ref<Self>, vm: &Vm, track: &ImageTrack, selected: bool) {
        // 1. If [[ImageDecoder]]'s [[closed]] slot is true, abort these steps.
        if decoder.closed.get() {
            return;
        }
        // 2.-4. If newValue equals [[selected]], abort these steps; otherwise assign it.
        if track.selected.get() == selected {
            return;
        }
        track.selected.set(selected);
        // 5.-8. Unselect the track that was selected, and let selectedIndex be this track's index or -1.
        let tracks = decoder.tracks;
        if let Ok(old_index) = usize::try_from(tracks.selected_index.get())
            && old_index != track.index
            && let Some(old_track) = tracks.tracks.borrow().get(old_index)
        {
            old_track.selected.set(false);
        }
        let selected_index = if selected {
            i32::try_from(track.index).unwrap_or(-1)
        } else {
            -1
        };
        // 9. Assign selectedIndex to parentTrackList [[selected index]].
        tracks.selected_index.set(selected_index);
        // 10. Run the Reset ImageDecoder algorithm on [[ImageDecoder]].
        decoder.reset_with(vm, || dom_exception("AbortError", "The selected track changed"));
        // 11. Enqueue the steps that assign selectedIndex to [[internal selected track index]].
        // NB: With one track, the codec work only decodes while a track is selected, which decode() checks.
    }

    /// https://w3c.github.io/webcodecs/#imagedecoder-reset-imagedecoder
    fn reset_with(&self, vm: &Vm, exception: impl Fn() -> Exception) {
        // 1. Signal [[codec implementation]] to abort any active decoding operation.
        // NB: The answer to a frame request in flight finds its decode gone and is dropped.
        // 2. For each decodePromise in [[pending decode promises]], reject it with exception and remove it.
        // NB: Rejecting one allocates, and the page may hold none of the others, so the list has to keep them alive.
        let pending = MarkedVec::new(vm);
        pending.extend_from_slice(&self.pending.borrow());
        self.pending.borrow_mut(vm).clear();
        for entry in pending.values().iter() {
            reject_promise_with_exception(vm, entry.promise, exception());
        }
    }

    /// https://w3c.github.io/webcodecs/#imagedecoder-close-imagedecoder
    fn close_with(&self, vm: &Vm, exception: impl Fn() -> Exception) {
        // 1. Run the Reset ImageDecoder algorithm with exception.
        self.reset_with(vm, &exception);
        // 2. Assign true to [[closed]].
        self.closed.set(true);
        // 3. Clear [[codec implementation]] and release associated system resources.
        self.release_codec();
        self.encoded.borrow_mut().clear();
        self.encoded.borrow_mut().shrink_to_fit();
        // AD-HOC: Like other engines, and as WPT expects, a closed decoder has an empty type, and stops reading its
        //         stream, so that the stream's source can tell.
        *self.r#type.borrow_mut() = Utf16String::from_utf8("");
        if let Some(reader) = self.reader.borrow_mut(vm).take() {
            let promise = ReadableStreamGenericReader::cancel(
                vm,
                ReadableStreamReader::ReadableStreamDefaultReader(reader),
                None,
            );
            mark_promise_as_handled(vm, promise);
        }
        // 4. If [[ImageTrackList]] is empty, reject [[ready promise]] with exception. Otherwise remove all its entries
        //    and assign -1 to its [[selected index]].
        let tracks = self.tracks;
        if tracks.tracks.borrow().is_empty() {
            reject_promise_with_exception(vm, tracks.ready, exception());
        } else {
            tracks.tracks.borrow_mut(vm).clear();
            tracks.selected_index.set(-1);
        }
        // 5. If [[complete]] is false, reject [[completed promise]] with exception.
        if !self.complete.get() {
            reject_promise_with_exception(vm, self.completed, exception());
        }
    }

    /// Lets go of the codec of the ImageDecoder process, and of what keeps this object alive for it.
    fn release_codec(&self) {
        let bridge_id = self.bridge_id.replace(0);
        if bridge_id != 0 {
            // SAFETY: The call allocates no cell.
            unsafe { web_codecs_image_decoder_destroy(bridge_id) };
        }
        self.work.set(None);
        if let Ok(mut keep_alive) = self.keep_alive.try_borrow_mut() {
            *keep_alive = None;
        }
    }

    pub(crate) fn r#type(&self, _: &mut CallContext) -> WebIdlResult<Utf16String> {
        Ok(self.r#type.borrow().clone())
    }

    pub(crate) fn complete(&self, _: &mut CallContext) -> WebIdlResult<bool> {
        Ok(self.complete.get())
    }

    pub(crate) fn completed(&self, _: &mut CallContext) -> WebIdlResult<WebIdlPromise> {
        Ok(self.completed)
    }

    pub(crate) fn tracks(&self, _: &mut CallContext) -> WebIdlResult<Ref<ImageTrackList>> {
        Ok(self.tracks)
    }

    /// https://w3c.github.io/webcodecs/#dom-imagedecoder-decode
    pub(crate) fn decode(&self, cx: &mut CallContext, options: ImageDecodeOptions) -> WebIdlResult<WebIdlPromise> {
        let (vm, realm) = (cx.vm(), cx.realm());
        // 1. If [[closed]] is true, return a Promise rejected with an InvalidStateError DOMException.
        if self.closed.get() {
            return Ok(create_rejected_promise_from_exception(
                vm,
                realm,
                dom_exception("InvalidStateError", "The decoder is closed"),
            ));
        }
        // 2. If [[ImageTrackList]]'s [[selected index]] is -1, return a Promise rejected with an InvalidStateError.
        // AD-HOC: Like other engines, and as WPT expects, a decode() before the tracks are known waits for them.
        if self.tracks_established.get() && !self.tracks.tracks.borrow().is_empty() && self.tracks.selected_index.get() == -1
        {
            return Ok(create_rejected_promise_from_exception(
                vm,
                realm,
                dom_exception("InvalidStateError", "No track is selected"),
            ));
        }
        // 3.-5. Let promise be a new Promise, and append it to [[pending decode promises]].
        let promise = create_promise(vm, realm);
        let id = self.next_id();
        self.pending.borrow_mut(vm).push(PendingDecode {
            promise,
            id,
            frame_index: options.frame_index,
            done: false,
        });
        // 6.-7. Queue a control message to decode the image with options and promise, and process the queue.
        Self::advance(self.this(), vm);
        // 8. Return promise.
        Ok(promise)
    }

    /// https://w3c.github.io/webcodecs/#dom-imagedecoder-reset
    pub(crate) fn reset(&self, cx: &mut CallContext) -> WebIdlResult<()> {
        self.reset_with(cx.vm(), || dom_exception("AbortError", "The decoder was reset"));
        Ok(())
    }

    /// https://w3c.github.io/webcodecs/#dom-imagedecoder-close
    pub(crate) fn close(&self, cx: &mut CallContext) -> WebIdlResult<()> {
        if !self.closed.get() {
            self.close_with(cx.vm(), || dom_exception("AbortError", "The decoder was closed"));
        }
        Ok(())
    }

    /// https://w3c.github.io/webcodecs/#dom-imagedecoder-istypesupported
    pub(crate) fn is_type_supported(cx: &mut CallContext, r#type: Utf16String) -> WebIdlResult<WebIdlPromise> {
        let (vm, realm) = (cx.vm(), cx.realm());
        // 1. If type is not a valid image MIME type, return a Promise rejected with TypeError.
        let class = classify_type(&String::from_utf16_lossy(&r#type.to_utf16()));
        if class < 2 {
            return Ok(create_rejected_promise_from_exception(
                vm,
                realm,
                Exception::type_error("The type is not a valid image MIME type"),
            ));
        }
        // 2.-4. Let p be a new Promise, resolved with the result of the Check Type Support algorithm.
        Ok(create_resolved_promise(vm, realm, Value::from_bool(class == TYPE_SUPPORTED)))
    }
}

/// The Gfx::BitmapFormat that the bridge hands out frames in.
fn pixel_format(bitmap_format: u8) -> Option<VideoPixelFormat> {
    match bitmap_format {
        1 => Some(VideoPixelFormat::BGRX),
        2 => Some(VideoPixelFormat::BGRA),
        3 => Some(VideoPixelFormat::RGBX),
        4 => Some(VideoPixelFormat::RGBA),
        _ => None,
    }
}

/// The bridge probed the encoded data of an ImageDecoder.
///
/// # Safety
///
/// The pointers must be the live VM and the live cell of an ImageDecoder.
#[unsafe(no_mangle)]
#[allow(clippy::too_many_arguments)]
pub unsafe extern "C" fn web_rust_codecs_image_decoder_probed(
    vm: *mut c_void,
    cell: *mut c_void,
    probe_id: u64,
    ok: bool,
    animated: bool,
    frame_count: u32,
    loop_count: u32,
    durations_ms: ak::Span<'_, u32>,
) {
    // SAFETY: The caller passes the live VM.
    let vm = unsafe { &*vm.cast::<Vm>() };
    // SAFETY: The caller passes a live cell of an ImageDecoder.
    let Some(decoder) = (unsafe { cell_if_abi::<ImageDecoder>(cell) }) else {
        return;
    };
    let info = ok.then(|| {
        (
            ImageInfo {
                animated,
                frame_count,
                loop_count,
            },
            durations_ms.as_slice().to_vec(),
        )
    });
    ImageDecoder::probed(decoder, vm, probe_id, info);
}

/// The bridge decoded a frame for an ImageDecoder, as tightly packed, unpremultiplied pixels, or failed to.
///
/// # Safety
///
/// The pointers must be the live VM and the live cell of an ImageDecoder.
#[unsafe(no_mangle)]
#[allow(clippy::too_many_arguments)]
pub unsafe extern "C" fn web_rust_codecs_image_decoder_frame(
    vm: *mut c_void,
    cell: *mut c_void,
    request_id: u64,
    ok: bool,
    width: u32,
    height: u32,
    bitmap_format: u8,
    pixels: ak::Span<'_, u8>,
) {
    // SAFETY: The caller passes the live VM.
    let vm = unsafe { &*vm.cast::<Vm>() };
    // SAFETY: The caller passes a live cell of an ImageDecoder.
    let Some(decoder) = (unsafe { cell_if_abi::<ImageDecoder>(cell) }) else {
        return;
    };
    let frame = ok
        .then(|| {
            let format = pixel_format(bitmap_format)?;
            let pixels = pixels.as_slice();
            let expected = (width as usize).checked_mul(height as usize)?.checked_mul(4)?;
            (width != 0 && height != 0 && pixels.len() == expected).then(|| (format, width, height, pixels.to_vec()))
        })
        .flatten();
    ImageDecoder::frame_decoded(decoder, vm, request_id, frame);
}
