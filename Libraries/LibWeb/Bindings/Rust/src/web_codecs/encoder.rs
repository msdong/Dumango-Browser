/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

//! What VideoEncoder and AudioEncoder share: the codec state, the encode queue, pending flushes, the Reset and Close
//! algorithms, and the encoder of the media server that does the work, which WebCodecs/EncoderBridge.cpp reaches.
//! https://w3c.github.io/webcodecs/#videoencoder-interface

use core::cell::{Cell, RefCell};
use core::ffi::c_void;
use std::collections::VecDeque;

use ak::Utf16String;
use libjs_rust::api::{Gc, GcRefCell, MarkedVec, Realm, Trace, Value, Vm};

use crate::bindings::callback::CallbackFunction;
use crate::bindings::event_target::{CppEvent, CppEventTarget};
use crate::bindings::interface::{
    Interface, Ref, cell_if_abi, with_temporary_execution_context, with_temporary_execution_context_and_callbacks,
};
use crate::bindings::promise::{
    TaskSource, WebIdlPromise, create_promise, create_rejected_promise_from_exception, exception_value,
    queue_a_global_task, reject_promise,
};
use crate::bindings::{CallContext, Exception, WebIdlResult};
use crate::web_codecs::audio_encoder::AudioEncoder;
use crate::web_codecs::video_decoder::CodecState;
use crate::web_codecs::video_encoder::VideoEncoder;

unsafe extern "C" {
    fn web_codecs_encoder_create(
        is_video: bool,
        codec: ak::Span<'_, u8>,
        bitrate: u64,
        constant_bitrate: bool,
        width: u32,
        height: u32,
        framerate: f64,
        realtime: bool,
        sample_rate: u32,
        channel_count: u32,
        opus_frame_duration_us: u32,
        opus_complexity: u32,
        opus_packet_loss_percentage: u32,
        opus_in_band_fec: bool,
        opus_discontinuous_transmission: bool,
        opus_application: u8,
        encoder: *mut c_void,
    ) -> u64;
    fn web_codecs_encoder_encode_video(
        encoder_id: u64,
        bgra_pixels: ak::Span<'_, u8>,
        width: u32,
        height: u32,
        timestamp_us: i64,
        has_duration: bool,
        duration_us: i64,
        key_frame: bool,
    );
    fn web_codecs_encoder_encode_audio(
        encoder_id: u64,
        planar_samples: ak::Span<'_, u8>,
        sample_rate: u32,
        channel_count: u32,
        frame_count: u32,
        timestamp_us: i64,
    );
    fn web_codecs_encoder_flush(encoder_id: u64, flush_id: u64);
    fn web_codecs_encoder_destroy(encoder_id: u64);
    fn web_codecs_encoder_has_codec(codec: ak::Span<'_, u8>) -> bool;
}

/// Whether the media server of this build has an encoder for the codec string, which the caller checked.
pub(crate) fn media_server_has_encoder(codec: &str) -> bool {
    // SAFETY: The codec string is lent for the call.
    unsafe { web_codecs_encoder_has_codec(ak::Span::new(codec.as_bytes())) }
}

/// The most pictures or audio the encoder hands the media server before it hears back, which keeps the rest in the
/// control message queue and bounds what the server holds.
const MAXIMUM_OUTSTANDING_INPUTS: u32 = 16;

/// What the media server needs to create an encoder for a configuration, and what the decoder configuration of its
/// first output names.
#[derive(Clone, Default)]
pub(crate) struct EncoderSettings {
    pub(crate) codec: String,
    pub(crate) bitrate: u64,
    pub(crate) constant_bitrate: bool,
    pub(crate) width: u32,
    pub(crate) height: u32,
    pub(crate) display_width: u32,
    pub(crate) display_height: u32,
    pub(crate) framerate: f64,
    pub(crate) realtime: bool,
    pub(crate) sample_rate: u32,
    pub(crate) channel_count: u32,
    pub(crate) opus_frame_duration_us: u32,
    pub(crate) opus_complexity: u32,
    pub(crate) opus_packet_loss_percentage: u32,
    pub(crate) opus_in_band_fec: bool,
    pub(crate) opus_discontinuous_transmission: bool,
    pub(crate) opus_application: u8,
}

/// A picture or audio to encode.
pub(crate) enum EncoderInput {
    Video {
        pixels: Vec<u8>,
        width: u32,
        height: u32,
        timestamp: i64,
        duration: Option<u64>,
        key_frame: bool,
    },
    Audio {
        samples: Vec<f32>,
        sample_rate: f32,
        channel_count: u32,
        frame_count: u32,
        timestamp: i64,
    },
}

/// A chunk that the media server encoded, with the configuration its decoder needs on the first output of an
/// encoder.
#[derive(Clone, Trace)]
#[gc(crate = libjs_rust)]
pub(crate) struct EncoderOutput {
    #[gc(untraced)]
    pub(crate) data: Box<[u8]>,
    #[gc(untraced)]
    pub(crate) is_key: bool,
    #[gc(untraced)]
    pub(crate) timestamp: i64,
    #[gc(untraced)]
    pub(crate) duration: Option<u64>,
    #[gc(untraced)]
    pub(crate) decoder_config: Option<(EncoderSettings, Option<Vec<u8>>)>,
}

/// A VideoEncoder or an AudioEncoder, whose shared state is its core.
pub(crate) trait Encoder: Interface + Trace + 'static {
    const IS_VIDEO: bool;

    fn core(&self) -> &EncoderCore;

    /// The object itself, which it knows after its allocation.
    fn this(&self) -> Ref<Self>
    where
        Self: Sized;

    /// The chunk and the metadata that the output callback gets for the output.
    fn output_values(&self, cx: &CallContext, output: EncoderOutput) -> WebIdlResult<(Value, Value)>;
}

#[derive(Trace)]
#[gc(crate = libjs_rust)]
pub(crate) struct EncoderCore {
    pub(crate) event_target: CppEventTarget,
    pub(crate) realm: Gc<Realm>,
    /// [[output callback]] and [[error callback]].
    output: CallbackFunction,
    error: CallbackFunction,
    /// [[pending flush promises]], whose flush IDs are those at the same index of `pending_flush_ids`.
    pending_flushes: GcRefCell<Vec<WebIdlPromise>>,
    #[gc(untraced)]
    pending_flush_ids: RefCell<Vec<u64>>,
    /// [[state]].
    #[gc(untraced)]
    state: Cell<CodecState>,
    /// [[encodeQueueSize]].
    #[gc(untraced)]
    encode_queue_size: Cell<u32>,
    /// [[dequeue event scheduled]].
    #[gc(untraced)]
    dequeue_event_scheduled: Cell<bool>,
    /// The encoder of the media server that does the work of the configuration, or 0.
    #[gc(untraced)]
    server_id: Cell<u64>,
    /// The configuration of that encoder, and whether its next output is the first, which carries the decoder
    /// configuration as [[active output config]] changes.
    #[gc(untraced)]
    active_settings: RefCell<Option<EncoderSettings>>,
    #[gc(untraced)]
    output_config_pending: Cell<bool>,
    /// Encoders of earlier configurations that finish their work, by the ID of the flush that ends it.
    #[gc(untraced)]
    retiring: RefCell<Vec<(u64, u64)>>,
    /// Whether the media server has yet to tell that it created the encoder.
    #[gc(untraced)]
    awaiting_creation: Cell<bool>,
    /// The inputs handed to the media server that it has yet to tell it took.
    #[gc(untraced)]
    outstanding_inputs: Cell<u32>,
    #[gc(untraced)]
    next_flush_id: Cell<u64>,
    /// How often the encoder was reset, which cancels the control messages and the outputs queued before.
    #[gc(untraced)]
    resets: Cell<u64>,
    /// [[control message queue]].
    #[gc(untraced)]
    control_messages: RefCell<VecDeque<ControlMessage>>,
}

/// A control message that waits in the queue.
enum ControlMessage {
    /// A configuration, or None for one that the User Agent cannot support.
    Configure(Option<EncoderSettings>),
    Encode(EncoderInput),
    Flush(u64),
}

impl EncoderCore {
    pub(crate) fn new(realm: Gc<Realm>, output: CallbackFunction, error: CallbackFunction) -> Self {
        // 1.-7. Assign a new control message queue, false to [[message queue blocked]], null to [[codec
        //       implementation]], init.output and init.error to [[output callback]] and [[error callback]], null to
        //       [[active encoder config]] and [[active output config]], "unconfigured" to [[state]], 0 to
        //       [[encodeQueueSize]], a new list to [[pending flush promises]], and false to [[dequeue event
        //       scheduled]].
        Self {
            event_target: CppEventTarget::new(),
            realm,
            output,
            error,
            pending_flushes: GcRefCell::new(Vec::new()),
            pending_flush_ids: RefCell::new(Vec::new()),
            state: Cell::new(CodecState::Unconfigured),
            encode_queue_size: Cell::new(0),
            dequeue_event_scheduled: Cell::new(false),
            server_id: Cell::new(0),
            active_settings: RefCell::new(None),
            output_config_pending: Cell::new(false),
            retiring: RefCell::new(Vec::new()),
            awaiting_creation: Cell::new(false),
            outstanding_inputs: Cell::new(0),
            next_flush_id: Cell::new(1),
            resets: Cell::new(0),
            control_messages: RefCell::new(VecDeque::new()),
        }
    }

    pub(crate) fn state(&self) -> CodecState {
        self.state.get()
    }

    pub(crate) fn encode_queue_size(&self) -> u32 {
        self.encode_queue_size.get()
    }

    /// Keeps the object alive while the media server owes it answers or work waits, and lets it be collected
    /// otherwise, which destroys the server's encoder.
    fn update_pending_activity(&self) {
        let is_busy = self.awaiting_creation.get()
            || self.outstanding_inputs.get() > 0
            || !self.pending_flush_ids.borrow().is_empty()
            || !self.retiring.borrow().is_empty()
            || !self.control_messages.borrow().is_empty();
        self.event_target.set_has_pending_activity(self.realm, is_busy);
    }

    /// Destroys the encoders of the media server, which then answer no more.
    fn destroy_server_encoders(&self) {
        let server_id = self.server_id.replace(0);
        if server_id != 0 {
            // SAFETY: No reference to the encoder outlives the call.
            unsafe { web_codecs_encoder_destroy(server_id) };
        }
        for (server_id, _) in self.retiring.borrow_mut().drain(..) {
            // SAFETY: Likewise.
            unsafe { web_codecs_encoder_destroy(server_id) };
        }
        self.active_settings.replace(None);
        self.awaiting_creation.set(false);
        self.outstanding_inputs.set(0);
    }

    /// What LibGC finalizing the object does: the encoders of the media server go away with it.
    pub(crate) fn finalize(&self) {
        let server_id = self.server_id.replace(0);
        if server_id != 0 {
            // SAFETY: The call allocates no cell.
            unsafe { web_codecs_encoder_destroy(server_id) };
        }
        for (server_id, _) in self.retiring.borrow_mut().drain(..) {
            // SAFETY: Likewise.
            unsafe { web_codecs_encoder_destroy(server_id) };
        }
    }
}

/// The configure() steps after the configuration was checked to be valid: the state becomes "configured", and the
/// media server gets an encoder for the configuration, or the encoder closes with a NotSupportedError for a
/// configuration that it cannot support, which `settings` is None for.
/// https://w3c.github.io/webcodecs/#dom-videoencoder-configure
pub(crate) fn configure<T: Encoder>(encoder: &T, vm: &Vm, settings: Option<EncoderSettings>) -> WebIdlResult<()> {
    let core = encoder.core();
    // 2. If [[state]] is "closed", throw an InvalidStateError DOMException.
    if core.state.get() == CodecState::Closed {
        return Err(Exception::Dom(
            "InvalidStateError",
            Utf16String::from_utf8("The encoder is closed"),
        ));
    }
    // 3. Set [[state]] to "configured".
    core.state.set(CodecState::Configured);
    // 4. Queue a control message to configure the encoder using config.
    queue_control_message(encoder, vm, ControlMessage::Configure(settings));
    Ok(())
}

/// https://w3c.github.io/webcodecs/#enqueue-a-control-message
fn queue_control_message<T: Encoder>(encoder: &T, vm: &Vm, message: ControlMessage) {
    encoder.core().control_messages.borrow_mut().push_back(message);
    process_control_messages(encoder, vm);
}

/// https://w3c.github.io/webcodecs/#process-the-control-message-queue
fn process_control_messages<T: Encoder>(encoder: &T, vm: &Vm) {
    let core = encoder.core();
    // While [[message queue blocked]] is false and [[control message queue]] is not empty:
    while core.retiring.borrow().is_empty() {
        // 1. Let front message be the first message in [[control message queue]].
        let Some(message) = core.control_messages.borrow_mut().pop_front() else {
            break;
        };
        // 2. Let outcome be the result of running the control message steps described by front message.
        // 3. If outcome equals "not processed", break. Otherwise, dequeue front message.
        match message {
            ControlMessage::Configure(None) => {
                // 1.-2. If the User Agent cannot support config, run the Close algorithm with NotSupportedError.
                // NB: The encoder of the earlier configuration takes no more work meanwhile.
                let earlier = core.server_id.replace(0);
                if earlier != 0 {
                    // SAFETY: No reference to the encoder outlives the call.
                    unsafe { web_codecs_encoder_destroy(earlier) };
                }
                core.active_settings.replace(None);
                core.awaiting_creation.set(false);
                core.outstanding_inputs.set(0);
                queue_close(encoder, vm, "NotSupportedError", "The configuration is not supported");
            }
            ControlMessage::Configure(Some(settings)) => {
                // NB: The encoder of an earlier configuration first hands out what it has, as if flushed, and then
                //     goes away, while the queue stays blocked.
                let earlier = core.server_id.replace(0);
                if earlier != 0 {
                    let flush_id = core.next_flush_id.get();
                    core.next_flush_id.set(flush_id + 1);
                    core.retiring.borrow_mut().push((earlier, flush_id));
                    // SAFETY: The encoder exists until it is destroyed.
                    unsafe { web_codecs_encoder_flush(earlier, flush_id) };
                    core.control_messages.borrow_mut().push_front(ControlMessage::Configure(Some(settings)));
                    break;
                }
                // 3.-4. Assign a new codec implementation for config to [[codec implementation]], and configure it.
                core.awaiting_creation.set(true);
                core.outstanding_inputs.set(0);
                core.output_config_pending.set(true);
                core.active_settings.replace(Some(settings.clone()));
                // SAFETY: The string is lent for the call, and the encoder's cell stays live while the bridge lists
                //         it.
                let server_id = unsafe {
                    web_codecs_encoder_create(
                        T::IS_VIDEO,
                        ak::Span::new(settings.codec.as_bytes()),
                        settings.bitrate,
                        settings.constant_bitrate,
                        settings.width,
                        settings.height,
                        settings.framerate,
                        settings.realtime,
                        settings.sample_rate,
                        settings.channel_count,
                        settings.opus_frame_duration_us,
                        settings.opus_complexity,
                        settings.opus_packet_loss_percentage,
                        settings.opus_in_band_fec,
                        settings.opus_discontinuous_transmission,
                        settings.opus_application,
                        encoder.this().as_ptr().cast(),
                    )
                };
                core.server_id.set(server_id);
                if server_id == 0 {
                    core.awaiting_creation.set(false);
                }
            }
            ControlMessage::Encode(input) => {
                let server_id = core.server_id.get();
                if server_id == 0 {
                    // NB: The encoder failed or was not supported, which closes it in a task already queued.
                    continue;
                }
                if core.outstanding_inputs.get() >= MAXIMUM_OUTSTANDING_INPUTS {
                    core.control_messages.borrow_mut().push_front(ControlMessage::Encode(input));
                    break;
                }
                if !send_input(encoder, vm, server_id, &input) {
                    continue;
                }
                core.outstanding_inputs.set(core.outstanding_inputs.get().saturating_add(1));
            }
            ControlMessage::Flush(flush_id) => {
                let server_id = core.server_id.get();
                if server_id != 0 {
                    // SAFETY: The encoder exists until it is destroyed.
                    unsafe { web_codecs_encoder_flush(server_id, flush_id) };
                }
            }
        }
    }
    core.update_pending_activity();
}

/// Hands the input to the encoder of the media server, unless it does not match the configuration, which fails the
/// encoder with an EncodingError, as browsers fail audio of another layout.
fn send_input<T: Encoder>(encoder: &T, vm: &Vm, server_id: u64, input: &EncoderInput) -> bool {
    let core = encoder.core();
    match input {
        EncoderInput::Video {
            pixels,
            width,
            height,
            timestamp,
            duration,
            key_frame,
        } => {
            let duration_us = duration.map(|duration| i64::try_from(duration).unwrap_or(i64::MAX));
            // SAFETY: The pixels are lent for the call.
            unsafe {
                web_codecs_encoder_encode_video(
                    server_id,
                    ak::Span::new(pixels),
                    *width,
                    *height,
                    *timestamp,
                    duration_us.is_some(),
                    duration_us.unwrap_or(0),
                    *key_frame,
                )
            };
            true
        }
        EncoderInput::Audio {
            samples,
            sample_rate,
            channel_count,
            frame_count,
            timestamp,
        } => {
            let matches = core.active_settings.borrow().as_ref().is_some_and(|settings| {
                *sample_rate == settings.sample_rate as f32 && *channel_count == settings.channel_count
            });
            if !matches {
                let earlier = core.server_id.replace(0);
                if earlier != 0 {
                    // SAFETY: No reference to the encoder outlives the call.
                    unsafe { web_codecs_encoder_destroy(earlier) };
                }
                core.awaiting_creation.set(false);
                core.outstanding_inputs.set(0);
                queue_close(encoder, vm, "EncodingError", "The audio does not match the configuration");
                return false;
            }
            let bytes: Vec<u8> = samples.iter().flat_map(|sample| sample.to_ne_bytes()).collect();
            // SAFETY: The samples are lent for the call.
            unsafe {
                web_codecs_encoder_encode_audio(
                    server_id,
                    ak::Span::new(&bytes),
                    *sample_rate as u32,
                    *channel_count,
                    *frame_count,
                    *timestamp,
                )
            };
            true
        }
    }
}

/// The encode() steps once the caller took what the encoder needs of the frame or the audio.
/// https://w3c.github.io/webcodecs/#dom-videoencoder-encode
pub(crate) fn encode<T: Encoder>(encoder: &T, vm: &Vm, input: EncoderInput) -> WebIdlResult<()> {
    let core = encoder.core();
    // 2. If [[state]] is not "configured", throw an InvalidStateError.
    if core.state.get() != CodecState::Configured {
        return Err(Exception::Dom(
            "InvalidStateError",
            Utf16String::from_utf8("The encoder is not configured"),
        ));
    }
    // 4. Increment [[encodeQueueSize]].
    core.encode_queue_size.set(core.encode_queue_size.get().saturating_add(1));
    // 5. Queue a control message to encode frameClone.
    //    Running the message: 2. Decrement [[encodeQueueSize]] and run the Schedule Dequeue Event algorithm, which
    //    happens once the media server took the input.
    queue_control_message(encoder, vm, ControlMessage::Encode(input));
    Ok(())
}

/// https://w3c.github.io/webcodecs/#dom-videoencoder-flush
pub(crate) fn flush<T: Encoder>(encoder: &T, vm: &Vm) -> WebIdlPromise {
    let core = encoder.core();
    // 1. If [[state]] is not "configured", return a promise rejected with InvalidStateError DOMException.
    if core.state.get() != CodecState::Configured {
        return create_rejected_promise_from_exception(
            vm,
            core.realm,
            Exception::Dom("InvalidStateError", Utf16String::from_utf8("The encoder is not configured")),
        );
    }
    // 2. Let promise be a new Promise.
    let promise = create_promise(vm, core.realm);
    // 3. Append promise to [[pending flush promises]].
    let flush_id = core.next_flush_id.get();
    core.next_flush_id.set(flush_id + 1);
    core.pending_flushes.borrow_mut(vm).push(promise);
    core.pending_flush_ids.borrow_mut().push(flush_id);
    // 4. Queue a control message to flush the codec with promise.
    queue_control_message(encoder, vm, ControlMessage::Flush(flush_id));
    // 6. Return promise.
    promise
}

/// https://w3c.github.io/webcodecs/#reset-videoencoder
pub(crate) fn reset_with_exception<T: Encoder>(
    encoder: &T,
    vm: &Vm,
    name: &'static str,
    message: &str,
) -> WebIdlResult<()> {
    let core = encoder.core();
    // 1. If [[state]] is "closed", throw an InvalidStateError.
    if core.state.get() == CodecState::Closed {
        return Err(Exception::Dom(
            "InvalidStateError",
            Utf16String::from_utf8("The encoder is closed"),
        ));
    }
    // 2. Set [[state]] to "unconfigured".
    core.state.set(CodecState::Unconfigured);
    // 3. Set [[active encoder config]] to null. 4. Set [[active output config]] to null.
    // 5. Signal [[codec implementation]] to cease producing output for the previous configuration.
    core.destroy_server_encoders();
    // 6. Remove all control messages from the [[control message queue]].
    core.resets.set(core.resets.get() + 1);
    core.control_messages.borrow_mut().clear();
    // 7. If [[encodeQueueSize]] is greater than zero:
    if core.encode_queue_size.get() > 0 {
        // 1. Set [[encodeQueueSize]] to zero.
        core.encode_queue_size.set(0);
        // 2. Run the Schedule Dequeue Event algorithm.
        schedule_dequeue_event(encoder, vm);
    }
    // 8. For each promise in [[pending flush promises]]: reject promise with exception, and remove it.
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
    core.update_pending_activity();
    Ok(())
}

/// https://w3c.github.io/webcodecs/#close-videoencoder
pub(crate) fn close_with_exception<T: Encoder>(
    encoder: &T,
    vm: &Vm,
    name: &'static str,
    message: &str,
) -> WebIdlResult<()> {
    let core = encoder.core();
    // 1. Run the Reset algorithm with exception.
    reset_with_exception(encoder, vm, name, message)?;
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

/// Queues a task that closes the encoder with the error, unless it was closed or reset by then.
fn queue_close<T: Encoder>(encoder: &T, vm: &Vm, name: &'static str, message: &'static str) {
    let core = encoder.core();
    queue_a_global_task(
        vm,
        core.realm.global_object(),
        TaskSource::Unspecified,
        (encoder.this(), name, message, core.resets.get()),
        |vm, (encoder, name, message, resets)| {
            let encoder: &T = &encoder;
            if encoder.core().state.get() != CodecState::Closed && encoder.core().resets.get() == resets {
                // NB: The steps run as one script would, so that the promises they settle react only after them.
                with_temporary_execution_context_and_callbacks(encoder.core().realm, || {
                    let _ = close_with_exception(encoder, vm, name, message);
                });
            }
        },
    );
}

/// https://w3c.github.io/webcodecs/#videoencoder-schedule-dequeue-event
fn schedule_dequeue_event<T: Encoder>(encoder: &T, vm: &Vm) {
    let core = encoder.core();
    // 1. If [[dequeue event scheduled]] equals true, return.
    if core.dequeue_event_scheduled.get() {
        return;
    }
    // 2. Assign true to [[dequeue event scheduled]].
    core.dequeue_event_scheduled.set(true);
    // 3. Queue a task to run the following steps:
    queue_a_global_task(vm, core.realm.global_object(), TaskSource::Unspecified, encoder.this(), |_, encoder| {
        let core = encoder.core();
        // 1. Fire a simple event named dequeue at this.
        core.event_target.dispatch_event(&CppEvent::create(core.realm, "dequeue", false, false, false));
        // 2. Assign false to [[dequeue event scheduled]].
        core.dequeue_event_scheduled.set(false);
    });
}

/// The media server created the encoder (flush ID 0), or ended a flush.
fn flushed<T: Encoder>(encoder: Ref<T>, vm: &Vm, flush_id: u64) {
    let core = encoder.core();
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
        // SAFETY: No reference to the encoder outlives the call.
        unsafe { web_codecs_encoder_destroy(server_id) };
        // NB: The queue that the configuration blocked goes on.
        let target: &T = &encoder;
        process_control_messages(target, vm);
        return;
    }
    // Running the flush message: 3. Queue a task to run these steps: resolve promise, and remove it from
    // [[pending flush promises]].
    queue_a_global_task(
        vm,
        core.realm.global_object(),
        TaskSource::Unspecified,
        (encoder, flush_id),
        |vm, (encoder, flush_id)| {
            let core = encoder.core();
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

/// The media server took a picture or audio of the encode queue.
fn input_consumed<T: Encoder>(encoder: Ref<T>, vm: &Vm) {
    let core = encoder.core();
    core.outstanding_inputs.set(core.outstanding_inputs.get().saturating_sub(1));
    let target: &T = &encoder;
    if core.encode_queue_size.get() > 0 {
        core.encode_queue_size.set(core.encode_queue_size.get() - 1);
        schedule_dequeue_event(target, vm);
    }
    // NB: What waited for the server to take more goes on.
    process_control_messages(target, vm);
}

/// The encoder of the media server failed, which closes the encoder with an error.
fn failed<T: Encoder>(encoder: Ref<T>, vm: &Vm, is_not_supported: bool) {
    let core = encoder.core();
    // NB: The bridge forgot the server's encoder, which no longer answers.
    core.server_id.set(0);
    core.awaiting_creation.set(false);
    core.outstanding_inputs.set(0);
    core.update_pending_activity();
    let target: &T = &encoder;
    if is_not_supported {
        queue_close(target, vm, "NotSupportedError", "The configuration is not supported");
    } else {
        queue_close(target, vm, "EncodingError", "Encoding failed");
    }
}

/// The media server encoded a chunk: the output steps of the encode message, which hand it to the output callback in
/// a task, with the decoder configuration if it is the first of the configuration.
/// https://w3c.github.io/webcodecs/#output-encodedvideochunks
fn chunk_encoded<T: Encoder>(encoder: Ref<T>, vm: &Vm, mut output: EncoderOutput, description: Option<Vec<u8>>) {
    let core = encoder.core();
    if core.output_config_pending.replace(false) {
        if let Some(settings) = core.active_settings.borrow().clone() {
            output.decoder_config = Some((settings, description));
        }
    }
    queue_a_global_task(
        vm,
        core.realm.global_object(),
        TaskSource::Unspecified,
        (encoder, core.resets.get(), output),
        |vm, (encoder, resets, output)| {
            let core = encoder.core();
            if core.state.get() != CodecState::Configured || core.resets.get() != resets {
                return;
            }
            with_temporary_execution_context_and_callbacks(core.realm, || {
                let cx = CallContext::new(vm, core.realm);
                if let Ok((chunk, metadata)) = encoder.output_values(&cx, output) {
                    core.output.invoke_and_report(&[chunk, metadata]);
                }
            });
        },
    );
}

/// Runs the steps for the cell of a VideoEncoder or an AudioEncoder.
///
/// # Safety
///
/// The pointer must be the live cell of a VideoEncoder or an AudioEncoder.
unsafe fn with_encoder(cell: *mut c_void, video: impl FnOnce(Ref<VideoEncoder>), audio: impl FnOnce(Ref<AudioEncoder>)) {
    // SAFETY: The caller passes a live cell.
    if let Some(encoder) = unsafe { cell_if_abi::<VideoEncoder>(cell) } {
        video(encoder);
        // SAFETY: Likewise.
    } else if let Some(encoder) = unsafe { cell_if_abi::<AudioEncoder>(cell) } {
        audio(encoder);
    }
}

/// The media server encoded a chunk for the VideoEncoder or AudioEncoder.
///
/// # Safety
///
/// The pointers must be the live VM and the live cell of a VideoEncoder or an AudioEncoder.
#[unsafe(no_mangle)]
#[allow(clippy::too_many_arguments, reason = "the bridge passes what the media server answered")]
pub unsafe extern "C" fn web_rust_codecs_encoder_chunk(
    vm: *mut c_void,
    cell: *mut c_void,
    data: ak::Span<'_, u8>,
    is_key: bool,
    timestamp: i64,
    has_duration: bool,
    duration: i64,
    has_description: bool,
    description: ak::Span<'_, u8>,
) {
    // SAFETY: The caller passes the live VM.
    let vm = unsafe { &*vm.cast::<Vm>() };
    let output = || EncoderOutput {
        data: data.as_slice().into(),
        is_key,
        timestamp,
        duration: has_duration.then(|| u64::try_from(duration).unwrap_or(0)),
        decoder_config: None,
    };
    let description = || has_description.then(|| description.as_slice().to_vec());
    // SAFETY: The caller passes a live cell of an encoder.
    unsafe {
        with_encoder(
            cell,
            |encoder| chunk_encoded(encoder, vm, output(), description()),
            |encoder| chunk_encoded(encoder, vm, output(), description()),
        );
    }
}

/// The media server took an input of the VideoEncoder or AudioEncoder.
///
/// # Safety
///
/// The pointers must be the live VM and the live cell of a VideoEncoder or an AudioEncoder.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn web_rust_codecs_encoder_input_consumed(vm: *mut c_void, cell: *mut c_void) {
    // SAFETY: The caller passes the live VM.
    let vm = unsafe { &*vm.cast::<Vm>() };
    // SAFETY: The caller passes a live cell of an encoder.
    unsafe {
        with_encoder(cell, |encoder| input_consumed(encoder, vm), |encoder| input_consumed(encoder, vm));
    }
}

/// The media server created the encoder of the VideoEncoder or AudioEncoder, or ended a flush.
///
/// # Safety
///
/// The pointers must be the live VM and the live cell of a VideoEncoder or an AudioEncoder.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn web_rust_codecs_encoder_flushed(vm: *mut c_void, cell: *mut c_void, flush_id: u64) {
    // SAFETY: The caller passes the live VM.
    let vm = unsafe { &*vm.cast::<Vm>() };
    // SAFETY: The caller passes a live cell of an encoder.
    unsafe {
        with_encoder(cell, |encoder| flushed(encoder, vm, flush_id), |encoder| flushed(encoder, vm, flush_id));
    }
}

/// The encoder of the media server failed.
///
/// # Safety
///
/// The pointers must be the live VM and the live cell of a VideoEncoder or an AudioEncoder.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn web_rust_codecs_encoder_failed(
    vm: *mut c_void,
    cell: *mut c_void,
    is_not_supported: bool,
    _message: ak::Span<'_, u8>,
) {
    // SAFETY: The caller passes the live VM.
    let vm = unsafe { &*vm.cast::<Vm>() };
    // SAFETY: The caller passes a live cell of an encoder.
    unsafe {
        with_encoder(
            cell,
            |encoder| failed(encoder, vm, is_not_supported),
            |encoder| failed(encoder, vm, is_not_supported),
        );
    }
}
