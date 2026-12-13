/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

//! TaskPriorityChangeEvent, https://wicg.github.io/scheduling-apis/#sec-task-priority-change-event

use core::ffi::c_void;
use core::ptr::NonNull;

use ak::Utf16String;
use libjs_rust::api::{Gc, Realm, Trace, Vm};

use super::scheduler::TaskPriority;
use crate::bindings::event_target::CppEvent;
use crate::bindings::interface::{Ref, Wrappable, allocate};
use crate::bindings::{CallContext, WebIdlResult};
use crate::dom::event::EventInit;

/// The dictionary TaskPriorityChangeEventInit of Scheduling/TaskPriorityChangeEvent.idl.
pub(crate) struct TaskPriorityChangeEventInit {
    pub(crate) parent: EventInit,
    pub(crate) previous_priority: TaskPriority,
}

// https://wicg.github.io/scheduling-apis/#taskprioritychangeevent
#[derive(Trace)]
#[gc(crate = libjs_rust)]
pub(crate) struct TaskPriorityChangeEvent {
    event: CppEvent,
    #[gc(untraced)]
    previous_priority: TaskPriority,
}

impl Wrappable for TaskPriorityChangeEvent {
    fn cpp_parent(&self) -> Option<NonNull<c_void>> {
        self.event.as_cpp_parent()
    }
}

impl TaskPriorityChangeEvent {
    pub(crate) fn create(
        vm: &Vm,
        realm: Gc<Realm>,
        event_name: &Utf16String,
        event_init: TaskPriorityChangeEventInit,
    ) -> Ref<Self> {
        let event = CppEvent::create_for_owner(
            realm,
            event_name,
            event_init.parent.bubbles,
            event_init.parent.cancelable,
            event_init.parent.composed,
        );
        let object = allocate(vm, |_| Self {
            event,
            previous_priority: event_init.previous_priority,
        });
        object.event.set_owner(object);
        object
    }

    // https://wicg.github.io/scheduling-apis/#dom-taskprioritychangeevent-taskprioritychangeevent
    pub(crate) fn construct(
        cx: &mut CallContext,
        r#type: Utf16String,
        priority_change_event_init_dict: TaskPriorityChangeEventInit,
    ) -> WebIdlResult<Ref<Self>> {
        Ok(Self::create(cx.vm(), cx.realm(), &r#type, priority_change_event_init_dict))
    }

    pub(crate) fn event(&self) -> &CppEvent {
        &self.event
    }

    // https://wicg.github.io/scheduling-apis/#dom-taskprioritychangeevent-previouspriority
    pub(crate) fn previous_priority(&self, _: &mut CallContext) -> WebIdlResult<TaskPriority> {
        // The previousPriority getter steps are to return the value that the attribute was initialized to.
        Ok(self.previous_priority)
    }
}
