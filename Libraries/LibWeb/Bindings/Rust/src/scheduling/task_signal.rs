/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

//! TaskSignal, https://wicg.github.io/scheduling-apis/#sec-task-signal

use core::cell::Cell;
use core::ffi::c_void;
use core::ptr::NonNull;

use ak::Utf16String;
use libjs_rust::api::{Gc, GcRefCell, MarkedVec, Realm, Trace, Vm};

use super::scheduler::TaskPriority;
use super::task_priority_change_event::{TaskPriorityChangeEvent, TaskPriorityChangeEventInit};
use crate::bindings::cpp_cell::CppCell;
use crate::bindings::event_target::{CppEventTarget, GetTheParent};
use crate::bindings::interface::{Inherits, Ref, Wrappable, allocate, cell_if_abi};
use crate::bindings::{CallContext, Exception, WebIdlResult};
use crate::dom::abort_signal::{AbortAlgorithm, AbortSignal, AnyAbortSignal};
use crate::dom::event::EventInit;

/// The union (TaskPriority or TaskSignal) of Scheduling/TaskSignal.idl, whose members the bindings convert.
#[derive(Clone, Copy, Trace)]
#[gc(crate = libjs_rust)]
pub(crate) enum TaskPriorityOrTaskSignal {
    TaskPriority(#[gc(untraced)] TaskPriority),
    TaskSignal(Ref<TaskSignal>),
}

/// The dictionary TaskSignalAnyInit of Scheduling/TaskSignal.idl.
#[derive(Clone, Copy, Trace)]
#[gc(crate = libjs_rust)]
pub(crate) struct TaskSignalAnyInit {
    pub(crate) priority: TaskPriorityOrTaskSignal,
}

// https://wicg.github.io/scheduling-apis/#tasksignal
#[derive(Trace)]
#[gc(crate = libjs_rust)]
pub(crate) struct TaskSignal {
    signal: AbortSignal,
    #[gc(untraced)]
    priority: Cell<TaskPriority>,
    priority_changing: Cell<bool>,
    // NB: The identifiers increase, so the list stays sorted by them.
    priority_change_algorithms: GcRefCell<Vec<(u64, AbortAlgorithm)>>,
    next_priority_change_algorithm_id: Cell<u64>,
    // AD-HOC: The source signal and the dependent signals are strongly traced, as those of an AbortSignal are.
    source_signal: GcRefCell<Option<Ref<TaskSignal>>>,
    dependent_signals: GcRefCell<Vec<Ref<TaskSignal>>>,
    dependent: Cell<bool>,
}

impl Inherits<AbortSignal> for TaskSignal {
    fn parent(&self) -> &AbortSignal {
        &self.signal
    }
}

impl Wrappable for TaskSignal {
    fn cpp_parent(&self) -> Option<NonNull<c_void>> {
        self.signal.event_target().as_cpp_parent()
    }

    const OWNS_EXTERNAL_MEMORY: bool = true;

    fn external_memory_size(&self) -> usize {
        self.signal
            .external_memory_size()
            .saturating_add(
                self.priority_change_algorithms
                    .borrow()
                    .capacity()
                    .saturating_mul(size_of::<(u64, AbortAlgorithm)>()),
            )
            .saturating_add(
                self.dependent_signals
                    .borrow()
                    .capacity()
                    .saturating_mul(size_of::<Ref<Self>>()),
            )
    }
}

impl GetTheParent for TaskSignal {
    fn get_the_parent(&self) -> Option<CppEventTarget> {
        None
    }
}

impl TaskSignal {
    /// A new TaskSignal with the priority.
    pub(crate) fn create(vm: &Vm, priority: TaskPriority) -> Ref<Self> {
        let signal = allocate(vm, |_| Self {
            signal: AbortSignal::new_unowned(),
            priority: Cell::new(priority),
            priority_changing: Cell::new(false),
            priority_change_algorithms: GcRefCell::default(),
            next_priority_change_algorithm_id: Cell::new(0),
            source_signal: GcRefCell::default(),
            dependent_signals: GcRefCell::default(),
            dependent: Cell::new(false),
        });
        signal.signal.set_owner(signal);
        signal
    }

    // https://wicg.github.io/scheduling-apis/#dom-tasksignal-priority
    pub(crate) fn priority(&self, _: &mut CallContext) -> WebIdlResult<TaskPriority> {
        // The priority getter steps are to return this's priority.
        Ok(self.priority.get())
    }

    // https://wicg.github.io/scheduling-apis/#dom-tasksignal-any
    pub(crate) fn any(
        cx: &mut CallContext,
        signals: MarkedVec<'_, AnyAbortSignal>,
        init: TaskSignalAnyInit,
    ) -> WebIdlResult<Ref<Self>> {
        // The static any(signals, init) method steps are to return the result of creating a dependent task signal
        // from signals, init, and the current realm.
        Ok(Self::create_dependent_task_signal(cx.vm(), &signals.values(), init))
    }

    // https://wicg.github.io/scheduling-apis/#create-a-dependent-task-signal
    fn create_dependent_task_signal(vm: &Vm, signals: &[AnyAbortSignal], init: TaskSignalAnyInit) -> Ref<Self> {
        // 1. Let resultSignal be the result of creating a dependent signal from signals using the TaskSignal
        //    interface and realm.
        let result_signal = Self::create(vm, TaskPriority::UserVisible);
        AbortSignal::make_dependent_abort_signal(vm, signals, AnyAbortSignal::TaskSignal(result_signal));

        // 2. Set resultSignal's dependent to true.
        result_signal.dependent.set(true);

        match init.priority {
            // 3. If init["priority"] is a TaskPriority, then set resultSignal's priority to init["priority"].
            TaskPriorityOrTaskSignal::TaskPriority(priority) => result_signal.priority.set(priority),
            // 4. Otherwise:
            TaskPriorityOrTaskSignal::TaskSignal(mut source_signal) => {
                // 1. Let sourceSignal be init["priority"].
                // 2. Set resultSignal's priority to sourceSignal's priority.
                result_signal.priority.set(source_signal.priority.get());

                // 3. If sourceSignal does not have fixed priority, then:
                if !source_signal.has_fixed_priority() {
                    // 1. If sourceSignal's dependent is true, then set sourceSignal to sourceSignal's source signal.
                    if source_signal.dependent.get() {
                        let next = source_signal
                            .source_signal
                            .borrow()
                            .expect("a dependent signal without fixed priority has a source signal");
                        source_signal = next;
                    }

                    // 2. Assert: sourceSignal is not dependent.
                    assert!(!source_signal.dependent.get());

                    // 3. Set resultSignal's source signal to a weak reference to sourceSignal.
                    *result_signal.source_signal.borrow_mut(vm) = Some(source_signal);

                    // 4. Append resultSignal to sourceSignal's dependent signals.
                    source_signal.dependent_signals.borrow_mut(vm).push(result_signal);
                }
            }
        }

        // 5. Return resultSignal.
        result_signal
    }

    // https://wicg.github.io/scheduling-apis/#tasksignal-has-fixed-priority
    fn has_fixed_priority(&self) -> bool {
        // A TaskSignal has fixed priority if it is a dependent signal with a null source signal.
        self.dependent.get() && self.source_signal.borrow().is_none()
    }

    // https://wicg.github.io/scheduling-apis/#tasksignal-add-a-priority-change-algorithm
    pub(crate) fn add_priority_change_algorithm(&self, vm: &Vm, algorithm: AbortAlgorithm) -> u64 {
        // To add a priority change algorithm algorithm to a TaskSignal object signal, append algorithm to signal's
        // priority change algorithms.
        let id = self.next_priority_change_algorithm_id.get().wrapping_add(1);
        self.next_priority_change_algorithm_id.set(id);
        self.priority_change_algorithms.borrow_mut(vm).push((id, algorithm));
        id
    }

    /// Removes the priority change algorithm, once what it changes the priority of is gone.
    pub(crate) fn remove_priority_change_algorithm(&self, vm: &Vm, id: u64) {
        let mut algorithms = self.priority_change_algorithms.borrow_mut(vm);
        if let Ok(index) = algorithms.binary_search_by_key(&id, |(algorithm_id, _)| *algorithm_id) {
            algorithms.remove(index);
        }
    }

    // https://wicg.github.io/scheduling-apis/#tasksignal-signal-priority-change
    pub(crate) fn signal_priority_change(&self, vm: &Vm, realm: Gc<Realm>, priority: TaskPriority) -> WebIdlResult<()> {
        // 1. If signal's priority changing is true, then throw a "NotAllowedError" DOMException.
        if self.priority_changing.get() {
            return Err(Exception::Dom(
                "NotAllowedError",
                Utf16String::from_ascii(b"The priority of the signal is changing"),
            ));
        }

        // 2. If signal's priority equals priority then return.
        if self.priority.get() == priority {
            return Ok(());
        }

        // 3. Set signal's priority changing to true.
        self.priority_changing.set(true);

        // 4. Let previousPriority be signal's priority.
        let previous_priority = self.priority.get();

        // 5. Set signal's priority to priority.
        self.priority.set(priority);

        // 6. For each algorithm of signal's priority change algorithms, run algorithm.
        // NB: An algorithm can remove algorithms, including itself, so this looks up the next one after each runs.
        let mut previous = None;
        loop {
            let next = {
                let algorithms = self.priority_change_algorithms.borrow();
                let index = algorithms.partition_point(|(id, _)| previous.is_some_and(|previous| *id <= previous));
                algorithms.get(index).cloned()
            };
            let Some((id, algorithm)) = next else {
                break;
            };
            algorithm.run(vm);
            previous = Some(id);
        }

        // 7. Fire an event named prioritychange at signal using TaskPriorityChangeEvent, with its previousPriority
        //    attribute initialized to previousPriority.
        let event = TaskPriorityChangeEvent::create(
            vm,
            realm,
            &Utf16String::from_ascii(b"prioritychange"),
            TaskPriorityChangeEventInit {
                parent: EventInit {
                    bubbles: false,
                    cancelable: false,
                    composed: false,
                },
                previous_priority,
            },
        );
        self.signal.event_target().dispatch_event(event.event());

        // 8. For each dependentSignal of signal's dependent signals, signal priority change on dependentSignal with
        //    priority.
        // NB: The list can grow while the events of the signals in it are dispatched.
        let mut index = 0;
        let mut result = Ok(());
        while result.is_ok() {
            let Some(dependent_signal) = self.dependent_signals.borrow().get(index).copied() else {
                break;
            };
            result = dependent_signal.signal_priority_change(vm, realm, priority);
            index += 1;
        }

        // 9. Set signal's priority changing to false.
        self.priority_changing.set(false);
        result
    }
}

/// The TaskSignal of the cell of a signal that LibWeb's C++ code holds as an AbortSignal, if it is one.
///
/// # Safety
///
/// `cell` must be the live cell of an AbortSignal or of a TaskSignal.
unsafe fn task_signal_of_cell(cell: *mut c_void) -> Option<Ref<TaskSignal>> {
    // SAFETY: Guaranteed by the caller.
    unsafe { cell_if_abi::<TaskSignal>(cell) }
}

/// Writes the priority of the signal, 0 to 2 from the highest priority to the lowest, if it is a TaskSignal.
///
/// # Safety
///
/// `signal` must be the live cell of an AbortSignal or of a TaskSignal.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn web_rust_task_signal_priority(signal: *mut c_void, priority: &mut u8) -> bool {
    // SAFETY: Guaranteed by the caller.
    let Some(signal) = (unsafe { task_signal_of_cell(signal) }) else {
        return false;
    };
    *priority = signal.priority.get().to_abi();
    true
}

/// Adds a C++ priority change algorithm to the signal, if it is a TaskSignal, and returns its identifier.
///
/// # Safety
///
/// `vm`, `signal`, and `algorithm` must be live, `signal` the cell of an AbortSignal or of a TaskSignal, and
/// `algorithm` a GC::Function<void()>.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn web_rust_task_signal_add_priority_change_algorithm(
    vm: &Vm,
    signal: *mut c_void,
    algorithm: *mut c_void,
    id: &mut u64,
) -> bool {
    // SAFETY: Guaranteed by the caller.
    let Some(signal) = (unsafe { task_signal_of_cell(signal) }) else {
        return false;
    };
    // SAFETY: The caller passes a live GC::Function<void()>.
    *id = signal.add_priority_change_algorithm(vm, AbortAlgorithm::Cpp(unsafe { CppCell::from_raw(algorithm) }));
    true
}

/// Removes the priority change algorithm with the identifier from the signal, if it is a TaskSignal.
///
/// # Safety
///
/// `vm` and `signal` must be live, `signal` the cell of an AbortSignal or of a TaskSignal.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn web_rust_task_signal_remove_priority_change_algorithm(vm: &Vm, signal: *mut c_void, id: u64) {
    // SAFETY: Guaranteed by the caller.
    if let Some(signal) = unsafe { task_signal_of_cell(signal) } {
        signal.remove_priority_change_algorithm(vm, id);
    }
}
