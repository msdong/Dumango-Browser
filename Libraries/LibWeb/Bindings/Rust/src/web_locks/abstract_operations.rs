/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

use core::ffi::c_void;
use std::cell::RefCell;
use std::collections::HashMap;
use std::hash::{BuildHasherDefault, DefaultHasher};

use ak::Utf16String;
use libjs_rust::api::{EmbedderCell, Gc, GcWeak, Realm, Trace, Visitor, Vm};

use crate::bindings::callback::PromiseCallbackFunction;
use crate::bindings::environment_settings_object::CppEnvironmentSettingsObject;
use crate::bindings::interface::{Ref, Wrapped, cell_from_abi};
use crate::bindings::promise::{pending_steps, run_pending_steps};
use crate::web_locks::lock_manager::LockManager;

unsafe extern "C" {
    fn web_locks_environment_lock_manager(environment: *mut c_void) -> *mut c_void;
    fn web_locks_send_request(realm: *mut c_void, id: u64, name: usize, exclusive: bool, if_available: bool, steal: bool);
    fn web_locks_send_release(realm: *mut c_void, id: u64);
    fn web_locks_send_abort(realm: *mut c_void, id: u64);
    fn web_locks_query(
        realm: *mut c_void,
        ctx: *mut c_void,
        on_lock: unsafe extern "C" fn(*mut c_void, bool, usize, bool, ak::Span<'_, u8>),
    );
    fn web_locks_queue_task(
        realm: *mut c_void,
        cell: *mut c_void,
        steps: unsafe extern "C" fn(*mut c_void, *mut c_void),
    );
    fn web_locks_queue_callback_task(
        callback: *mut c_void,
        cell: *mut c_void,
        steps: unsafe extern "C" fn(*mut c_void, *mut c_void),
    );
}

/// Requests and locks of one lock manager by the number the UI process knows them by.
pub(crate) struct LockIdMap<T>(pub(crate) HashMap<u64, T, BuildHasherDefault<DefaultHasher>>);

impl<T> Default for LockIdMap<T> {
    fn default() -> Self {
        Self(HashMap::default())
    }
}

// SAFETY: Only the map's values contain cells.
unsafe impl<T: Trace> Trace for LockIdMap<T> {
    fn trace(&self, visitor: &mut Visitor) {
        for value in self.0.values() {
            value.trace(visitor);
        }
    }
}

// NB: The UI process keeps the lock request queues and held locks of every storage bucket, since the windows and workers
//     sharing one run in different processes and threads. It names each request of this thread's agent by a number,
//     through which its answer finds the lock manager that asked.
struct LockRoutes {
    next_request_id: u64,
    managers: HashMap<u64, GcWeak<EmbedderCell<Wrapped<LockManager>>>, BuildHasherDefault<DefaultHasher>>,
}

thread_local! {
    static LOCK_ROUTES: RefCell<LockRoutes> = RefCell::new(LockRoutes {
        next_request_id: 1,
        managers: HashMap::default(),
    });
}

pub(crate) fn route_new_request(vm: &Vm, manager: Ref<LockManager>) -> u64 {
    LOCK_ROUTES.with_borrow_mut(|routes| {
        let id = routes.next_request_id;
        routes.next_request_id += 1;
        routes.managers.insert(id, GcWeak::new(vm.heap(), manager));
        id
    })
}

pub(crate) fn forget_route(id: u64) {
    LOCK_ROUTES.with_borrow_mut(|routes| {
        routes.managers.remove(&id);
    });
}

fn manager_of_route(id: u64) -> Option<Ref<LockManager>> {
    LOCK_ROUTES.with_borrow(|routes| routes.managers.get(&id).and_then(GcWeak::get))
}

/// Forgets the requests of the thread's agent, whose references into its heap have to go before the heap does.
pub(crate) fn forget_lock_routes_of_agent() {
    LOCK_ROUTES.with_borrow_mut(|routes| routes.managers.clear());
}

pub(crate) fn send_request(realm: Gc<Realm>, id: u64, name: &Utf16String, exclusive: bool, if_available: bool, steal: bool) {
    // SAFETY: The realm is live, and the name is lent for the call.
    unsafe { web_locks_send_request(realm.as_ptr().cast(), id, name.raw_identity(), exclusive, if_available, steal) };
}

pub(crate) fn send_release(realm: Gc<Realm>, id: u64) {
    forget_route(id);
    // SAFETY: The realm is live.
    unsafe { web_locks_send_release(realm.as_ptr().cast(), id) };
}

pub(crate) fn send_abort(realm: Gc<Realm>, id: u64) {
    forget_route(id);
    // SAFETY: The realm is live.
    unsafe { web_locks_send_abort(realm.as_ptr().cast(), id) };
}

pub(crate) struct QueriedLock {
    pub(crate) held: bool,
    pub(crate) name: Utf16String,
    pub(crate) exclusive: bool,
    pub(crate) client_id: Utf16String,
}

pub(crate) fn query_lock_state(realm: Gc<Realm>) -> Vec<QueriedLock> {
    unsafe extern "C" fn on_lock(ctx: *mut c_void, held: bool, name: usize, exclusive: bool, client_id: ak::Span<'_, u8>) {
        // SAFETY: ctx is the list below, LibWeb transfers the name, and lends the client id for the call.
        unsafe {
            (*ctx.cast::<Vec<QueriedLock>>()).push(QueriedLock {
                held,
                name: Utf16String::from_raw_owned(name),
                exclusive,
                client_id: Utf16String::from_utf8(&String::from_utf8_lossy(client_id.as_slice())),
            });
        }
    }

    let mut locks = Vec::new();
    // SAFETY: The realm is live, and the list outlives the call.
    unsafe { web_locks_query(realm.as_ptr().cast(), (&raw mut locks).cast(), on_lock) };
    locks
}

/// What the UI process tells an agent about one of its requests.
///
/// # Safety
///
/// `vm` must be the live VM of the thread.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn web_rust_web_locks_deliver(vm: *mut c_void, event: u8, id: u64) -> bool {
    // SAFETY: The caller passes the live VM.
    let vm = unsafe { &*vm.cast::<Vm>() };
    let Some(manager) = manager_of_route(id) else {
        return false;
    };
    // NB: The answers run on the lock task queue, in the order the UI process gave them.
    let steps: fn(&Vm, (Ref<LockManager>, u64)) = match event {
        0 => |vm, (manager, id)| LockManager::request_was_granted(manager, vm, id),
        1 => |vm, (manager, id)| LockManager::request_was_not_available(manager, vm, id),
        2 => |vm, (manager, id)| LockManager::lock_was_stolen(manager, vm, id),
        _ => |vm, (manager, id)| LockManager::request_failed(manager, vm, id),
    };
    queue_web_locks_task(vm, manager.realm, (manager, id), steps);
    true
}

/// Forgets every request and lock of a lock manager whose document unloads, and says whether it had any.
///
/// # Safety
///
/// `vm` must be the live VM of the thread, and `manager` a live lock manager.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn web_rust_web_locks_forget_all(vm: *mut c_void, manager: *mut c_void) -> bool {
    // SAFETY: The caller passes the live VM and a live lock manager.
    let (vm, manager) = unsafe { (&*vm.cast::<Vm>(), cell_from_abi::<LockManager>(manager)) };
    manager.forget_all(vm)
}

// https://w3c.github.io/web-locks/#obtain-a-lock-manager
pub(crate) fn obtain_lock_manager(environment: &CppEnvironmentSettingsObject) -> Ref<LockManager> {
    // 1. Let map be the result of obtaining a local storage bottle map given environment and "web-locks".
    // 2. If map is failure, then return failure.
    // 3. Let bottle be map’s associated storage bottle.
    // 4. Return bottle’s associated lock manager.

    // FIXME: Spec issue: Storing and obtaining a lock manager in the environment's storage is currently not well
    //        defined. So we store a single instance per environment for now. See:
    //        https://w3c.github.io/web-locks/#issue-73644ca1
    // SAFETY: The environment is live, and its settings object keeps its manager alive.
    unsafe { cell_from_abi(web_locks_environment_lock_manager(environment.as_ptr())) }
}

pub(crate) fn queue_web_locks_task<C: Trace + Clone + 'static>(
    vm: &Vm,
    realm: Gc<Realm>,
    captures: C,
    steps: fn(&Vm, C),
) {
    let cell = pending_steps(vm, captures, steps);
    // SAFETY: LibWeb retains the realm and the traced captures until the task runs.
    unsafe { web_locks_queue_task(realm.as_ptr().cast(), cell, run_pending_steps) };
}

pub(crate) fn queue_web_locks_callback_task<C: Trace + Clone + 'static>(
    vm: &Vm,
    callback: &PromiseCallbackFunction,
    captures: C,
    steps: fn(&Vm, C),
) {
    let cell = pending_steps(vm, captures, steps);
    // SAFETY: LibWeb retains the callback and the traced captures until the task runs.
    unsafe { web_locks_queue_callback_task(callback.as_ptr(), cell, run_pending_steps) };
}
