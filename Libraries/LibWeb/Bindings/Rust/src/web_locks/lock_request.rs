/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

use core::cell::Cell;

use ak::Utf16String;
use libjs_rust::api::{EmbedderCell, EmbedderClass, EmbedderValue, Gc, Trace, Vm};

use crate::bindings::callback::PromiseCallbackFunction;
use crate::bindings::interface::Ref;
use crate::bindings::promise::{WebIdlPromise, reject_promise};
use crate::dom::abort_signal::{AbortSignal, AnyAbortSignal};
use crate::web_locks::abstract_operations::{queue_web_locks_task, send_abort};
use crate::web_locks::lock_manager::{LockManager, LockMode};

#[derive(Trace)]
#[gc(crate = libjs_rust)]
pub(crate) struct LockRequest {
    #[gc(untraced)]
    pub(crate) id: u64,
    pub(crate) manager: Ref<LockManager>,
    #[gc(untraced)]
    pub(crate) name: Utf16String,
    #[gc(untraced)]
    pub(crate) mode: LockMode,
    pub(crate) callback: PromiseCallbackFunction,
    pub(crate) promise: WebIdlPromise,
    pub(crate) signal: Option<AnyAbortSignal>,
    pub(crate) abort_algorithm_id: Cell<Option<u64>>,
}

pub(crate) static LOCK_REQUEST_CLASS: EmbedderClass<LockRequest> = EmbedderClass::new("LockRequest");

impl EmbedderValue for LockRequest {
    const CLASS: &'static EmbedderClass<Self> = &LOCK_REQUEST_CLASS;
}

pub(crate) type LockRequestRef = Gc<EmbedderCell<LockRequest>>;

impl LockRequest {
    // https://w3c.github.io/web-locks/#abort-the-request
    pub(crate) fn abort_request(this: LockRequestRef, vm: &Vm) {
        // 1. Assert: these steps are running on the lock task queue.

        // 2. Let manager be request’s manager.
        let manager = this.manager;

        // 3-7. Remove request from the queue for its name, and process the queue.
        // NB: The UI process keeps the queue. A request it already granted is no longer pending here, and the lock goes
        //     back once its callback task sees the aborted signal.
        if manager.pending_requests.borrow_mut(vm).0.remove(&this.id).is_some() {
            send_abort(manager.realm, this.id);
        }
    }

    // https://w3c.github.io/web-locks/#signal-to-abort-the-request
    pub(crate) fn signal_to_abort_request(this: LockRequestRef, vm: &Vm, signal: &AbortSignal) {
        // 1. Enqueue the steps to abort the request request to the lock task queue.
        queue_web_locks_task(vm, this.manager.realm, this, |vm, request| {
            Self::abort_request(request, vm);
        });

        // 2. Reject request’s promise with signal’s abort reason.
        reject_promise(vm, this.promise, signal.reason());
    }
}
