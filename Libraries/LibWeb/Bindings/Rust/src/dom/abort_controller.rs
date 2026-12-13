/*
 * Copyright (c) 2021, Luke Wilde <lukew@serenityos.org>
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

use core::ffi::c_void;

use libjs_rust::api::{Trace, Value, Vm};

use crate::bindings::interface::{
    Inherits, Ref, Wrappable, allocate, cell_from_abi, cell_if_abi, cell_into_abi, realm_arguments,
};
use crate::bindings::{CallContext, WebIdlResult};
use crate::dom::abort_signal::{AbortSignal, AnyAbortSignal};
use crate::scheduling::task_controller::TaskController;

#[derive(Trace)]
#[gc(crate = libjs_rust)]
pub(crate) struct AbortController {
    signal: AnyAbortSignal,
}

impl Wrappable for AbortController {}

impl AbortController {
    // https://dom.spec.whatwg.org/#dom-abortcontroller-abortcontroller
    pub(crate) fn create(vm: &Vm) -> Ref<Self> {
        // 1. Let signal be a new AbortSignal object.
        let signal = AbortSignal::create(vm);

        // 2. Set this’s signal to signal.
        allocate(vm, |_| Self::with_signal(AnyAbortSignal::AbortSignal(signal)))
    }

    /// The state of a controller of the signal, for an interface that inherits from AbortController.
    pub(crate) fn with_signal(signal: AnyAbortSignal) -> Self {
        Self { signal }
    }

    pub(crate) fn construct(cx: &mut CallContext) -> WebIdlResult<Ref<Self>> {
        Ok(Self::create(cx.vm()))
    }

    // https://dom.spec.whatwg.org/#dom-abortcontroller-signal
    pub(crate) fn get_signal(&self, _: &mut CallContext) -> WebIdlResult<AnyAbortSignal> {
        // The signal getter steps are to return this’s signal.
        Ok(self.signal)
    }

    // https://dom.spec.whatwg.org/#dom-abortcontroller-abort
    pub(crate) fn abort(&self, cx: &mut CallContext, reason: Option<Value>) -> WebIdlResult<()> {
        // The abort(reason) method steps are to signal abort on this with reason if it is given.
        self.signal_abort(cx, reason);
        Ok(())
    }

    // https://dom.spec.whatwg.org/#abortcontroller-signal-abort
    fn signal_abort(&self, cx: &CallContext, reason: Option<Value>) {
        // To signal abort on an AbortController controller with an optional reason, signal abort on controller’s signal with reason if it is given.
        self.signal.signal_abort(cx.vm(), reason, cx.realm());
    }
}

/// The part as an AbortController of the controller whose cell LibWeb's C++ code holds.
///
/// # Safety
///
/// `cell` must be the live cell of an AbortController or of a TaskController.
unsafe fn controller_of_cell<'a>(cell: *mut c_void) -> &'a AbortController {
    // SAFETY: Guaranteed by the caller. The controller lives as long as the caller holds its cell.
    unsafe {
        if let Some(controller) = cell_if_abi::<TaskController>(cell) {
            let controller: *const AbortController = controller.parent();
            return &*controller;
        }
        let object = cell_from_abi::<AbortController>(cell);
        let controller: &AbortController = &object;
        let controller: *const AbortController = controller;
        &*controller
    }
}

/// Creates an AbortController.
///
/// # Safety
///
/// `vm` must be the live VM.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn web_rust_abort_controller_create(vm: &Vm) -> *mut c_void {
    cell_into_abi(AbortController::create(vm))
}

/// Returns the controller’s signal.
///
/// # Safety
///
/// `controller` must be a live AbortController cell.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn web_rust_abort_controller_signal(controller: *mut c_void) -> *mut c_void {
    // SAFETY: The caller passes a live AbortController.
    unsafe { controller_of_cell(controller) }.signal.cell_into_abi()
}

/// Aborts the controller with the reason in the realm.
///
/// # Safety
///
/// `vm`, `realm`, `controller`, and `reason` must be live.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn web_rust_abort_controller_abort(
    vm: *mut c_void,
    realm: *mut c_void,
    controller: *mut c_void,
    reason: u64,
) {
    // SAFETY: The caller passes the live VM, realm, controller, and reason.
    let (vm, realm) = unsafe { realm_arguments(vm, realm) };
    let controller = unsafe { controller_of_cell(controller) };
    controller.signal_abort(&CallContext::new(vm, realm), Some(unsafe { Value::from_raw(reason) }));
}
