/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

//! What VideoDecoder and AudioDecoder share: the codec state, the decode queue, pending flushes, the Reset and Close
//! algorithms, and the decoder of the media server that does the work, which WebCodecs/DecoderBridge.cpp reaches.
//! https://w3c.github.io/webcodecs/#videodecoder-interface

use core::cell::{Cell, RefCell};
use std::collections::VecDeque;
use core::ffi::c_void;

use ak::Utf16String;
use libjs_rust::api::{Gc, GcRefCell, MarkedVec, Realm, Trace, Value, Vm};

use crate::bindings::callback::CallbackFunction;
use crate::bindings::conversions::BufferSource;
use crate::bindings::event_target::{CppEvent, CppEventTarget};
use crate::bindings::interface::{
    Interface, Ref, with_temporary_execution_context, with_temporary_execution_context_and_callbacks,
};
use crate::bindings::promise::{
    TaskSource, WebIdlPromise, create_promise, create_rejected_promise_from_exception, exception_value,
    queue_a_global_task, reject_promise,
};
use crate::bindings::{Exception, WebIdlResult};
use crate::web_codecs::video_decoder::CodecState;
use crate::webidl::buffers::AllowSharedBufferSource;

unsafe extern "C" {
    fn web_codecs_decoder_create(
        is_video: bool,
        codec: ak::Span<'_, u8>,
        description: ak::Span<'_, u8>,
        sample_rate: u32,
        channel_count: u32,
        low_latency: bool,
        decoder: *mut c_void,
    ) -> u64;
    fn web_codecs_decoder_decode(
        decoder_id: u64,
        data: ak::Span<'_, u8>,
        timestamp_us: i64,
        has_duration: bool,
        duration_us: i64,
        is_key: bool,
    );
    fn web_codecs_decoder_flush(decoder_id: u64, flush_id: u64);
    fn web_codecs_decoder_destroy(decoder_id: u64);
    fn web_codecs_decoder_query_support(is_video: bool, codec: ak::Span<'_, u8>) -> bool;
}

/// A VideoDecoder or an AudioDecoder, whose shared state is its core.
pub(crate) trait Decoder: Interface + Trace + 'static {
    const IS_VIDEO: bool;

    fn core(&self) -> &DecoderCore;

    /// The object itself, which it knows after its allocation.
    fn this(&self) -> Ref<Self>
    where
        Self: Sized;
}


/// The codec strings that name one codec exactly, as WebCodecs' codec registry spells them, which leaves out
/// ambiguous ones such as "vp9" and MIME types: https://w3c.github.io/webcodecs-codec-registry/
pub(crate) fn is_registered_codec_string(codec: &str, is_video: bool) -> bool {
    if is_video {
        if let Some(parameters) = codec.strip_prefix("avc1.").or_else(|| codec.strip_prefix("avc3.")) {
            return is_known_avc_profile_and_level(parameters);
        }
        return codec == "vp8"
            || ["vp09.", "av01.", "avc1.", "avc3.", "hvc1.", "hev1."]
                .iter()
                .any(|prefix| codec.starts_with(prefix));
    }
    matches!(
        codec,
        "opus" | "vorbis" | "flac" | "mp3" | "alaw" | "ulaw" | "pcm-u8" | "pcm-s16" | "pcm-s24" | "pcm-s32" | "pcm-f32"
    ) || codec.starts_with("mp4a.")
}

/// Whether the profile and the level of an AVC codec string, https://w3c.github.io/webcodecs/avc_codec_registration.html,
/// are ones of ITU-T H.264 Annex A, G or H. Another may be one of a future edition, whose streams a decoder of today
/// cannot be relied on to decode.
fn is_known_avc_profile_and_level(parameters: &str) -> bool {
    const PROFILES: [u8; 16] = [44, 66, 77, 83, 86, 88, 100, 110, 118, 122, 128, 134, 135, 138, 139, 244];
    const LEVELS: [u8; 20] = [9, 10, 11, 12, 13, 20, 21, 22, 30, 31, 32, 40, 41, 42, 50, 51, 52, 60, 61, 62];
    if parameters.len() != 6 || !parameters.is_ascii() {
        return false;
    }
    let byte = |index: usize| u8::from_str_radix(&parameters[index..index + 2], 16).ok();
    match (byte(0), byte(2), byte(4)) {
        (Some(profile), Some(_), Some(level)) => PROFILES.contains(&profile) && LEVELS.contains(&level),
        _ => false,
    }
}

/// The codec string in UTF-8.
pub(crate) fn codec_string(codec: &Utf16String) -> String {
    String::from_utf16_lossy(&codec.to_utf16())
}

/// Whether the codec string is empty after stripping leading and trailing ASCII whitespace, which makes a
/// configuration invalid.
pub(crate) fn is_blank_codec_string(codec: &str) -> bool {
    codec.trim_matches(|character: char| character.is_ascii_whitespace()).is_empty()
}

/// Whether the description is a detached buffer, which makes a configuration invalid.
pub(crate) fn is_detached_description(description: Option<AllowSharedBufferSource>) -> bool {
    description.is_some_and(|description| BufferSource::from(description).extent().buffer.is_detached())
}

/// A copy of the bytes of the description.
pub(crate) fn description_bytes(description: Option<AllowSharedBufferSource>) -> Vec<u8> {
    match description {
        // SAFETY: Copying runs no script and allocates no cell, so nothing detaches or resizes the buffer meanwhile.
        Some(description) => unsafe { BufferSource::from(description).with_bytes(<[u8]>::to_vec) },
        None => Vec::new(),
    }
}

/// Whether the media server has a decoder for the codec string, which the caller checked is a registered one.
pub(crate) fn media_server_supports(codec: &str, is_video: bool) -> bool {
    // SAFETY: The codec string is lent for the call.
    unsafe { web_codecs_decoder_query_support(is_video, ak::Span::new(codec.as_bytes())) }
}

#[derive(Trace)]
#[gc(crate = libjs_rust)]
pub(crate) struct DecoderCore {
    pub(crate) event_target: CppEventTarget,
    pub(crate) realm: Gc<Realm>,
    /// [[output callback]] and [[error callback]].
    pub(crate) output: CallbackFunction,
    error: CallbackFunction,
    /// [[pending flush promises]], whose flush IDs are those at the same index of `pending_flush_ids`.
    pending_flushes: GcRefCell<Vec<WebIdlPromise>>,
    #[gc(untraced)]
    pending_flush_ids: RefCell<Vec<u64>>,
    /// [[state]].
    #[gc(untraced)]
    state: Cell<CodecState>,
    /// [[decodeQueueSize]].
    #[gc(untraced)]
    decode_queue_size: Cell<u32>,
    /// [[key chunk required]].
    #[gc(untraced)]
    key_chunk_required: Cell<bool>,
    /// [[dequeue event scheduled]].
    #[gc(untraced)]
    dequeue_event_scheduled: Cell<bool>,
    /// The decoder of the media server that does the work of the configuration, or 0.
    #[gc(untraced)]
    server_id: Cell<u64>,
    /// Decoders of earlier configurations that finish their work, by the ID of the flush that ends it.
    #[gc(untraced)]
    retiring: RefCell<Vec<(u64, u64)>>,
    /// Whether the media server has yet to tell that it created the decoder.
    #[gc(untraced)]
    awaiting_creation: Cell<bool>,
    /// The chunks handed to the media server that it has yet to tell it took.
    #[gc(untraced)]
    outstanding_chunks: Cell<u32>,
    #[gc(untraced)]
    next_flush_id: Cell<u64>,
    /// How often the decoder was reset, which cancels the control messages and the outputs queued before.
    #[gc(untraced)]
    resets: Cell<u64>,
    /// [[control message queue]]: the messages that wait while the decoder of an earlier configuration finishes,
    /// which [[message queue blocked]] is.
    #[gc(untraced)]
    control_messages: RefCell<VecDeque<ControlMessage>>,
}

/// A control message that waits in the queue.
enum ControlMessage {
    Configure {
        codec: String,
        description: Vec<u8>,
        sample_rate: u32,
        channel_count: u32,
        low_latency: bool,
    },
    Decode {
        data: Vec<u8>,
        timestamp: i64,
        duration: Option<u64>,
        is_key: bool,
    },
    Flush(u64),
}

impl DecoderCore {
    pub(crate) fn new(realm: Gc<Realm>, output: CallbackFunction, error: CallbackFunction) -> Self {
        // 1.-6. Assign a new control message queue, false to [[message queue blocked]], null to [[codec
        //       implementation]], init.output and init.error to [[output callback]] and [[error callback]], true to
        //       [[key chunk required]], "unconfigured" to [[state]], 0 to [[decodeQueueSize]], a new list to [[pending
        //       flush promises]], and false to [[dequeue event scheduled]].
        Self {
            event_target: CppEventTarget::new(),
            realm,
            output,
            error,
            pending_flushes: GcRefCell::new(Vec::new()),
            pending_flush_ids: RefCell::new(Vec::new()),
            state: Cell::new(CodecState::Unconfigured),
            decode_queue_size: Cell::new(0),
            key_chunk_required: Cell::new(true),
            dequeue_event_scheduled: Cell::new(false),
            server_id: Cell::new(0),
            retiring: RefCell::new(Vec::new()),
            awaiting_creation: Cell::new(false),
            outstanding_chunks: Cell::new(0),
            next_flush_id: Cell::new(1),
            resets: Cell::new(0),
            control_messages: RefCell::new(VecDeque::new()),
        }
    }

    pub(crate) fn state(&self) -> CodecState {
        self.state.get()
    }

    pub(crate) fn decode_queue_size(&self) -> u32 {
        self.decode_queue_size.get()
    }

    /// Keeps the object alive while the media server owes it answers, and lets it be collected otherwise, which
    /// destroys the server's decoder.
    fn update_pending_activity(&self) {
        let is_busy = self.awaiting_creation.get()
            || self.outstanding_chunks.get() > 0
            || !self.pending_flush_ids.borrow().is_empty()
            || !self.retiring.borrow().is_empty();
        self.event_target.set_has_pending_activity(self.realm, is_busy);
    }

    /// Destroys the decoders of the media server, which then answer no more.
    fn destroy_server_decoders(&self) {
        let server_id = self.server_id.replace(0);
        if server_id != 0 {
            // SAFETY: No reference to the decoder outlives the call.
            unsafe { web_codecs_decoder_destroy(server_id) };
        }
        for (server_id, _) in self.retiring.borrow_mut().drain(..) {
            // SAFETY: Likewise.
            unsafe { web_codecs_decoder_destroy(server_id) };
        }
        self.awaiting_creation.set(false);
        self.outstanding_chunks.set(0);
    }

    /// What LibGC finalizing the object does: the decoders of the media server go away with it.
    pub(crate) fn finalize(&self) {
        let server_id = self.server_id.replace(0);
        if server_id != 0 {
            // SAFETY: The call allocates no cell.
            unsafe { web_codecs_decoder_destroy(server_id) };
        }
        for (server_id, _) in self.retiring.borrow_mut().drain(..) {
            // SAFETY: Likewise.
            unsafe { web_codecs_decoder_destroy(server_id) };
        }
    }
}

/// The configure() steps after the configuration was checked to be valid: the state becomes "configured", and the
/// media server gets a decoder for the configuration, or the decoder closes with a NotSupportedError if the codec
/// string names no codec of the registry.
/// https://w3c.github.io/webcodecs/#dom-videodecoder-configure
pub(crate) fn configure<T: Decoder>(
    decoder: &T,
    vm: &Vm,
    codec: &str,
    description: &[u8],
    sample_rate: u32,
    channel_count: u32,
    low_latency: bool,
) -> WebIdlResult<()> {
    let core = decoder.core();
    // 2. If [[state]] is "closed", throw an InvalidStateError DOMException.
    if core.state.get() == CodecState::Closed {
        return Err(Exception::Dom(
            "InvalidStateError",
            Utf16String::from_utf8("The decoder is closed"),
        ));
    }
    // 3. Set [[state]] to "configured".
    core.state.set(CodecState::Configured);
    // 4. Set [[key chunk required]] to true.
    core.key_chunk_required.set(true);

    // 5. Queue a control message to configure the decoder with config.
    //    Running the message: 1.-2. If the User Agent cannot support config, run the Close algorithm with a
    //    NotSupportedError DOMException.
    if !is_registered_codec_string(codec, T::IS_VIDEO) {
        queue_close(decoder, vm, "NotSupportedError", "The codec is not supported");
        return Ok(());
    }

    queue_control_message(
        decoder,
        ControlMessage::Configure {
            codec: codec.to_owned(),
            description: description.to_vec(),
            sample_rate,
            channel_count,
            low_latency,
        },
    );
    Ok(())
}

/// https://w3c.github.io/webcodecs/#enqueue-a-control-message
fn queue_control_message<T: Decoder>(decoder: &T, message: ControlMessage) {
    decoder.core().control_messages.borrow_mut().push_back(message);
    process_control_messages(decoder);
}

/// https://w3c.github.io/webcodecs/#process-the-control-message-queue
fn process_control_messages<T: Decoder>(decoder: &T) {
    let core = decoder.core();
    // While [[message queue blocked]] is false and [[control message queue]] is not empty:
    while core.retiring.borrow().is_empty() {
        // 1. Let front message be the first message in [[control message queue]].
        let Some(message) = core.control_messages.borrow_mut().pop_front() else {
            break;
        };
        // 2. Let outcome be the result of running the control message steps described by front message.
        // 3. If outcome equals "not processed", break. Otherwise, dequeue front message.
        match message {
            ControlMessage::Configure {
                codec,
                description,
                sample_rate,
                channel_count,
                low_latency,
            } => {
                // NB: The decoder of an earlier configuration first hands out what it has, as if flushed, and then
                //     goes away, while the queue stays blocked.
                let earlier = core.server_id.replace(0);
                if earlier != 0 {
                    let flush_id = core.next_flush_id.get();
                    core.next_flush_id.set(flush_id + 1);
                    core.retiring.borrow_mut().push((earlier, flush_id));
                    // SAFETY: The decoder exists until it is destroyed.
                    unsafe { web_codecs_decoder_flush(earlier, flush_id) };
                    core.control_messages.borrow_mut().push_front(ControlMessage::Configure {
                        codec,
                        description,
                        sample_rate,
                        channel_count,
                        low_latency,
                    });
                    core.update_pending_activity();
                    break;
                }
                // 3.-4. Assign a new codec implementation for config to [[codec implementation]], and configure it.
                core.awaiting_creation.set(true);
                core.update_pending_activity();
                // SAFETY: The strings are lent for the call, and the decoder's cell stays live while the bridge lists
                //         it.
                let server_id = unsafe {
                    web_codecs_decoder_create(
                        T::IS_VIDEO,
                        ak::Span::new(codec.as_bytes()),
                        ak::Span::new(&description),
                        sample_rate,
                        channel_count,
                        low_latency,
                        decoder.this().as_ptr().cast(),
                    )
                };
                core.server_id.set(server_id);
                if server_id == 0 {
                    core.awaiting_creation.set(false);
                    core.update_pending_activity();
                }
            }
            ControlMessage::Decode {
                data,
                timestamp,
                duration,
                is_key,
            } => {
                let server_id = core.server_id.get();
                if server_id == 0 {
                    // NB: The decoder failed to be created, which closes it in a task already queued.
                    continue;
                }
                core.outstanding_chunks.set(core.outstanding_chunks.get().saturating_add(1));
                core.update_pending_activity();
                let duration_us = duration.map(|duration| i64::try_from(duration).unwrap_or(i64::MAX));
                // SAFETY: The data is lent for the call.
                unsafe {
                    web_codecs_decoder_decode(
                        server_id,
                        ak::Span::new(&data),
                        timestamp,
                        duration_us.is_some(),
                        duration_us.unwrap_or(0),
                        is_key,
                    )
                };
            }
            ControlMessage::Flush(flush_id) => {
                let server_id = core.server_id.get();
                if server_id != 0 {
                    // SAFETY: The decoder exists until it is destroyed.
                    unsafe { web_codecs_decoder_flush(server_id, flush_id) };
                }
            }
        }
    }
}

/// The decode() steps for a chunk whose data the caller lends.
/// https://w3c.github.io/webcodecs/#dom-videodecoder-decode
pub(crate) fn decode<T: Decoder>(
    decoder: &T,
    data: &[u8],
    timestamp: i64,
    duration: Option<u64>,
    is_key: bool,
) -> WebIdlResult<()> {
    let core = decoder.core();
    // 1. If [[state]] is not "configured", throw an InvalidStateError DOMException.
    if core.state.get() != CodecState::Configured {
        return Err(Exception::Dom(
            "InvalidStateError",
            Utf16String::from_utf8("The decoder is not configured"),
        ));
    }
    // 2. If [[key chunk required]] is true:
    if core.key_chunk_required.get() {
        // 1. If chunk.type is not key, throw a DataError.
        if !is_key {
            return Err(Exception::Dom(
                "DataError",
                Utf16String::from_utf8("A key chunk is required"),
            ));
        }
        // 2. Implementers SHOULD inspect the chunk's [[internal data]] to verify that it is truly a key chunk.
        // 3. Otherwise, assign false to [[key chunk required]].
        core.key_chunk_required.set(false);
    }
    // 3. Increment [[decodeQueueSize]].
    core.decode_queue_size.set(core.decode_queue_size.get().saturating_add(1));
    // 4. Queue a control message to decode the chunk.
    //    Running the message: 3. Decrement [[decodeQueueSize]] and run the Schedule Dequeue Event algorithm, which
    //    happens once the media server took the chunk.
    queue_control_message(
        decoder,
        ControlMessage::Decode {
            data: data.to_vec(),
            timestamp,
            duration,
            is_key,
        },
    );
    Ok(())
}

/// https://w3c.github.io/webcodecs/#dom-videodecoder-flush
pub(crate) fn flush<T: Decoder>(decoder: &T, vm: &Vm) -> WebIdlPromise {
    let core = decoder.core();
    // 1. If [[state]] is not "configured", return a promise rejected with InvalidStateError DOMException.
    if core.state.get() != CodecState::Configured {
        return create_rejected_promise_from_exception(
            vm,
            core.realm,
            Exception::Dom("InvalidStateError", Utf16String::from_utf8("The decoder is not configured")),
        );
    }
    // 2. Set [[key chunk required]] to true.
    core.key_chunk_required.set(true);
    // 3. Let promise be a new Promise.
    let promise = create_promise(vm, core.realm);
    // 4. Append promise to [[pending flush promises]].
    let flush_id = core.next_flush_id.get();
    core.next_flush_id.set(flush_id + 1);
    core.pending_flushes.borrow_mut(vm).push(promise);
    core.pending_flush_ids.borrow_mut().push(flush_id);
    // 5. Queue a control message to flush the codec with promise.
    queue_control_message(decoder, ControlMessage::Flush(flush_id));
    core.update_pending_activity();
    // 7. Return promise.
    promise
}

/// https://w3c.github.io/webcodecs/#reset-videodecoder
pub(crate) fn reset_with_exception<T: Decoder>(decoder: &T, vm: &Vm, name: &'static str, message: &str) -> WebIdlResult<()> {
    let core = decoder.core();
    // 1. If [[state]] is "closed", throw an InvalidStateError.
    if core.state.get() == CodecState::Closed {
        return Err(Exception::Dom(
            "InvalidStateError",
            Utf16String::from_utf8("The decoder is closed"),
        ));
    }
    // 2. Set [[state]] to "unconfigured".
    core.state.set(CodecState::Unconfigured);
    // 3. Signal [[codec implementation]] to cease producing output for the previous configuration.
    core.destroy_server_decoders();
    // 4. Remove all control messages from the [[control message queue]].
    core.resets.set(core.resets.get() + 1);
    core.control_messages.borrow_mut().clear();
    // 5. If [[decodeQueueSize]] is greater than zero:
    if core.decode_queue_size.get() > 0 {
        // 1. Set [[decodeQueueSize]] to zero.
        core.decode_queue_size.set(0);
        // 2. Run the Schedule Dequeue Event algorithm.
        schedule_dequeue_event(decoder, vm);
    }
    // 6. For each promise in [[pending flush promises]]:
    //     1. Reject promise with exception.
    //     2. Remove promise from [[pending flush promises]].
    // NB: Rejecting one allocates, and the page may hold none of the others, so the list has to keep them alive.
    let promises = MarkedVec::new(vm);
    promises.extend_from_slice(&core.pending_flushes.borrow());
    core.pending_flushes.borrow_mut(vm).clear();
    core.pending_flush_ids.borrow_mut().clear();
    if !promises.is_empty() {
        let reason = exception_value(vm, core.realm, Exception::Dom(name, Utf16String::from_utf8(message)));
        with_temporary_execution_context(core.realm, || {
            for promise in promises.values().iter() {
                reject_promise(vm, *promise, reason);
            }
        });
    }
    core.key_chunk_required.set(true);
    core.update_pending_activity();
    Ok(())
}

/// https://w3c.github.io/webcodecs/#close-videodecoder
pub(crate) fn close_with_exception<T: Decoder>(decoder: &T, vm: &Vm, name: &'static str, message: &str) -> WebIdlResult<()> {
    let core = decoder.core();
    // 1. Run the Reset algorithm with exception.
    reset_with_exception(decoder, vm, name, message)?;
    // 2. Set [[state]] to "closed".
    core.state.set(CodecState::Closed);
    // 3. Clear [[codec implementation]] and release associated system resources.
    // 4. If exception is not an AbortError DOMException, invoke the [[error callback]] with exception.
    if name != "AbortError" {
        let error = exception_value(vm, core.realm, Exception::Dom(name, Utf16String::from_utf8(message)));
        with_temporary_execution_context(core.realm, || core.error.invoke_and_report(&[error]));
    }
    Ok(())
}

/// Queues a task that closes the decoder with the error, unless it was closed by then.
fn queue_close<T: Decoder>(decoder: &T, vm: &Vm, name: &'static str, message: &'static str) {
    let core = decoder.core();
    queue_a_global_task(
        vm,
        core.realm.global_object(),
        TaskSource::Unspecified,
        (decoder.this(), name, message, core.resets.get()),
        |vm, (decoder, name, message, resets)| {
            let decoder: &T = &decoder;
            if decoder.core().state.get() != CodecState::Closed && decoder.core().resets.get() == resets {
                // NB: The steps run as one script would, so that the promises they settle react only after them.
                with_temporary_execution_context_and_callbacks(decoder.core().realm, || {
                    let _ = close_with_exception(decoder, vm, name, message);
                });
            }
        },
    );
}

/// https://w3c.github.io/webcodecs/#videodecoder-schedule-dequeue-event
fn schedule_dequeue_event<T: Decoder>(decoder: &T, vm: &Vm) {
    let core = decoder.core();
    // 1. If [[dequeue event scheduled]] equals true, return.
    if core.dequeue_event_scheduled.get() {
        return;
    }
    // 2. Assign true to [[dequeue event scheduled]].
    core.dequeue_event_scheduled.set(true);
    // 3. Queue a task to run the following steps:
    queue_a_global_task(vm, core.realm.global_object(), TaskSource::Unspecified, decoder.this(), |_, decoder| {
        let core = decoder.core();
        // 1. Fire a simple event named dequeue at this.
        core.event_target.dispatch_event(&CppEvent::create(core.realm, "dequeue", false, false, false));
        // 2. Assign false to [[dequeue event scheduled]].
        core.dequeue_event_scheduled.set(false);
    });
}

/// The media server created the decoder (flush ID 0), or ended a flush.
pub(crate) fn flushed<T: Decoder>(decoder: Ref<T>, vm: &Vm, flush_id: u64) {
    let core = decoder.core();
    if flush_id == 0 {
        core.awaiting_creation.set(false);
        core.update_pending_activity();
        return;
    }
    let retired = {
        let mut retiring = core.retiring.borrow_mut();
        retiring
            .iter()
            .position(|(_, id)| *id == flush_id)
            .map(|index| retiring.remove(index).0)
    };
    if let Some(server_id) = retired {
        // SAFETY: No reference to the decoder outlives the call.
        unsafe { web_codecs_decoder_destroy(server_id) };
        // NB: The queue that the configuration blocked goes on.
        let target: &T = &decoder;
        process_control_messages(target);
        core.update_pending_activity();
        return;
    }
    // Running the flush message: 3. Queue a task to run these steps: resolve promise, and remove it from
    // [[pending flush promises]].
    queue_a_global_task(
        vm,
        core.realm.global_object(),
        TaskSource::Unspecified,
        (decoder, flush_id),
        |vm, (decoder, flush_id)| {
            let core = decoder.core();
            let index = core.pending_flush_ids.borrow().iter().position(|id| *id == flush_id);
            if let Some(index) = index {
                core.pending_flush_ids.borrow_mut().remove(index);
                let promise = core.pending_flushes.borrow_mut(vm).remove(index);
                with_temporary_execution_context_and_callbacks(core.realm, || {
                    crate::bindings::promise::resolve_promise(vm, promise, Value::UNDEFINED);
                });
            }
            core.update_pending_activity();
        },
    );
}

/// The media server took a chunk of the decode queue.
pub(crate) fn chunk_consumed<T: Decoder>(decoder: Ref<T>, vm: &Vm) {
    let core = decoder.core();
    core.outstanding_chunks.set(core.outstanding_chunks.get().saturating_sub(1));
    if core.decode_queue_size.get() > 0 {
        core.decode_queue_size.set(core.decode_queue_size.get() - 1);
        let target: &T = &decoder;
        schedule_dequeue_event(target, vm);
    }
    core.update_pending_activity();
}

/// The decoder of the media server failed, which closes the decoder with an error.
pub(crate) fn failed<T: Decoder>(decoder: Ref<T>, vm: &Vm, is_not_supported: bool) {
    let core = decoder.core();
    // NB: The bridge forgot the server's decoder, which no longer answers.
    core.server_id.set(0);
    core.awaiting_creation.set(false);
    core.outstanding_chunks.set(0);
    core.update_pending_activity();
    let target: &T = &decoder;
    if is_not_supported {
        queue_close(target, vm, "NotSupportedError", "The configuration is not supported");
    } else {
        queue_close(target, vm, "EncodingError", "Decoding failed");
    }
}

/// An output of a decoder, which the decoder closes when nobody takes it.
pub(crate) trait DecoderOutput: Interface + Trace + 'static {
    fn discard(object: Ref<Self>)
    where
        Self: Sized;
}

/// Queues a task that hands the output to the output callback, if the decoder is still configured by then.
pub(crate) fn queue_output<T: Decoder, O: DecoderOutput>(decoder: Ref<T>, vm: &Vm, output: Ref<O>) {
    let core = decoder.core();
    queue_a_global_task(
        vm,
        core.realm.global_object(),
        TaskSource::Unspecified,
        (decoder, output, core.resets.get()),
        |vm, (decoder, output, resets)| {
            let core = decoder.core();
            if core.state.get() != CodecState::Configured || core.resets.get() != resets {
                O::discard(output);
                return;
            }
            with_temporary_execution_context_and_callbacks(core.realm, || {
                let cx = crate::bindings::CallContext::new(vm, core.realm);
                match crate::bindings::conversions::ToJs::to_js(output, &cx) {
                    Ok(value) => core.output.invoke_and_report(&[value]),
                    Err(_) => O::discard(output),
                }
            });
        },
    );
}
