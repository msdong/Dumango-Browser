/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

//! TaskController, https://wicg.github.io/scheduling-apis/#sec-task-controller

use libjs_rust::api::Trace;

use super::scheduler::TaskPriority;
use super::task_signal::TaskSignal;
use crate::bindings::interface::{Inherits, Ref, Wrappable, allocate};
use crate::bindings::{CallContext, WebIdlResult};
use crate::dom::abort_controller::AbortController;
use crate::dom::abort_signal::AnyAbortSignal;

/// The dictionary TaskControllerInit of Scheduling/TaskController.idl.
pub(crate) struct TaskControllerInit {
    pub(crate) priority: TaskPriority,
}

// https://wicg.github.io/scheduling-apis/#taskcontroller
#[derive(Trace)]
#[gc(crate = libjs_rust)]
pub(crate) struct TaskController {
    controller: AbortController,
    signal: Ref<TaskSignal>,
}

impl Inherits<AbortController> for TaskController {
    fn parent(&self) -> &AbortController {
        &self.controller
    }
}

impl Wrappable for TaskController {}

impl TaskController {
    // https://wicg.github.io/scheduling-apis/#dom-taskcontroller-taskcontroller
    pub(crate) fn construct(cx: &mut CallContext, init: TaskControllerInit) -> WebIdlResult<Ref<Self>> {
        // 1. Let signal be a new TaskSignal object.
        // 2. Set signal's priority to init["priority"].
        let signal = TaskSignal::create(cx.vm(), init.priority);

        // 3. Set this's signal to signal.
        Ok(allocate(cx.vm(), |_| Self {
            controller: AbortController::with_signal(AnyAbortSignal::TaskSignal(signal)),
            signal,
        }))
    }

    // https://wicg.github.io/scheduling-apis/#dom-taskcontroller-setpriority
    pub(crate) fn set_priority(&self, cx: &mut CallContext, priority: TaskPriority) -> WebIdlResult<()> {
        // The setPriority(priority) method steps are to signal priority change on this's signal given priority.
        self.signal.signal_priority_change(cx.vm(), cx.realm(), priority)
    }
}
