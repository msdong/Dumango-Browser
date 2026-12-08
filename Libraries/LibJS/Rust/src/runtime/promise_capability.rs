/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

use core::cell::Cell;

use libjs_runtime_macros::Trace;

use crate::gc::class::{GcCell, define_cell};
use crate::interpreter::vm::Vm;
use crate::layout::cell::{CellHeader, Gc};
use crate::layout::member::{Member, NullableMember};
use crate::layout::object::Object;
use crate::layout::value::Value;
use crate::runtime::abstract_operations::{call_function_object, construct, ordinary_create_from_constructor_of};
use crate::runtime::completion::ThrowCompletionOr;
use crate::runtime::error::ErrorKind;
use crate::runtime::error_types::ErrorType;
use crate::runtime::function_object::FunctionObject;
use crate::runtime::native_function::NativeFunction;
use crate::runtime::promise::Promise;
use crate::runtime::realm::Realm;
use crate::runtime::special_property_cache::{self, SpecialPropertyKey};

// 27.2.1.1 PromiseCapability Records, https://tc39.es/ecma262/#sec-promisecapability-records
#[repr(C)]
#[derive(Trace)]
pub struct PromiseCapability {
    header: CellHeader,
    promise: Member<Object>,
    resolve: NullableMember<FunctionObject>,
    reject: NullableMember<FunctionObject>,
    /// The realm of the resolving functions, for a capability that has not created them.
    realm: NullableMember<Realm>,
    /// RESOLVES_LOCKED_PROMISE and ALREADY_RESOLVED, for a capability that has not created the resolving functions.
    #[gc(untraced)]
    flags: Cell<u32>,
}

/// `promise` is already resolved: PerformPromiseResolveThenable creates the resolving functions in place of which the
/// capability settles it, for a promise that the first resolving functions locked in.
const RESOLVES_LOCKED_PROMISE: u32 = 1 << 0;
/// The capability, which has no resolving functions, has resolved or rejected its promise, which makes the
/// alreadyResolved record its resolving functions would share true.
const ALREADY_RESOLVED: u32 = 1 << 1;

const _: () = assert!(size_of::<PromiseCapability>() == 32);

define_cell!(PromiseCapability, Other);

impl PromiseCapability {
    pub fn create(
        vm: &Vm,
        promise: Gc<Object>,
        resolve: Gc<FunctionObject>,
        reject: Gc<FunctionObject>,
    ) -> Gc<PromiseCapability> {
        vm.heap().allocate(|_| PromiseCapability {
            header: CellHeader::for_class(Self::CLASS),
            promise: Member::new(promise),
            resolve: NullableMember::new(Some(resolve)),
            reject: NullableMember::new(Some(reject)),
            realm: NullableMember::new(None),
            flags: Cell::new(0),
        })
    }

    /// OPTIMIZATION: A capability whose [[Resolve]] and [[Reject]] no script can reach does not need them to be functions,
    ///               which take more time to create than the rest of a reaction together. Whoever uses this capability
    ///               settles `promise` directly, once, from within `realm`, or creates the functions there.
    pub fn create_for_promise_without_resolving_functions(
        vm: &Vm,
        realm: Gc<Realm>,
        promise: Gc<Promise>,
    ) -> Gc<PromiseCapability> {
        vm.heap().allocate(|_| PromiseCapability {
            header: CellHeader::for_class(Self::CLASS),
            promise: Member::new(promise.upcast()),
            resolve: NullableMember::new(None),
            reject: NullableMember::new(None),
            realm: NullableMember::new(Some(realm)),
            flags: Cell::new(0),
        })
    }

    /// OPTIMIZATION: Like create_for_promise_without_resolving_functions(), for the resolving functions that
    ///               PerformPromiseResolveThenable creates for `promise`, which an earlier resolve function already
    ///               resolved (locked in) without settling it. Nothing but this capability settles `promise` any more.
    pub fn create_for_locked_promise_without_resolving_functions(
        vm: &Vm,
        realm: Gc<Realm>,
        promise: Gc<Promise>,
    ) -> Gc<PromiseCapability> {
        vm.heap().allocate(|_| PromiseCapability {
            header: CellHeader::for_class(Self::CLASS),
            promise: Member::new(promise.upcast()),
            resolve: NullableMember::new(None),
            reject: NullableMember::new(None),
            realm: NullableMember::new(Some(realm)),
            flags: Cell::new(RESOLVES_LOCKED_PROMISE),
        })
    }

    /// Whether this capability, which has no resolving functions, settles a promise that is already locked in.
    pub fn resolves_locked_promise(&self) -> bool {
        self.flags.get() & RESOLVES_LOCKED_PROMISE != 0
    }

    /// Call(capability.[[Resolve]], undefined, « resolution »), also for a capability without resolving functions.
    pub fn call_resolve(&self, vm: &Vm, resolution: Value) -> ThrowCompletionOr<Value> {
        if let Some(resolve) = self.resolve.get() {
            return call_function_object(vm, resolve, Value::UNDEFINED, &[resolution]);
        }
        self.settle_without_resolving_functions(vm, resolution, false)
    }

    /// Call(capability.[[Reject]], undefined, « reason »), also for a capability without resolving functions.
    pub fn call_reject(&self, vm: &Vm, reason: Value) -> ThrowCompletionOr<Value> {
        if let Some(reject) = self.reject.get() {
            return call_function_object(vm, reject, Value::UNDEFINED, &[reason]);
        }
        self.settle_without_resolving_functions(vm, reason, true)
    }

    /// What calling the resolving function would do, for a capability that has not created them.
    ///
    /// OPTIMIZATION: Settling the promise directly does the same where the steps can neither run code nor tell the host
    ///               about a rejection without a handler, which looks at the running execution context, that of the
    ///               resolving function. Elsewhere, create the functions in their realm, which nothing could reach
    ///               before, and call them.
    fn settle_without_resolving_functions(&self, vm: &Vm, value: Value, reject: bool) -> ThrowCompletionOr<Value> {
        let realm = self
            .realm
            .get()
            .expect("a capability without resolving functions knows their realm");
        let promise = self
            .promise()
            .downcast::<Promise>()
            .expect("a capability without resolving functions has a Promise");

        if reject {
            // NB: An exception that rejects a promise is no longer thrown, even when the promise is already resolved.
            vm.forget_throw_site_of(value);
        }

        // Promise Resolve Functions and Promise Reject Functions:
        // 4. Let alreadyResolved be F.[[AlreadyResolved]].
        // 5. If alreadyResolved.[[Value]] is true, return undefined.
        let flags = self.flags.get();
        if flags & ALREADY_RESOLVED != 0 {
            return Ok(Value::UNDEFINED);
        }

        let settles_directly = vm.current_realm() == Some(realm)
            && (promise.is_handled()
                || (!reject
                    && (!value.is_object()
                        || special_property_cache::known(&value.as_object(), SpecialPropertyKey::Then).is_some())));
        if !settles_directly {
            let resolving_functions = promise.create_resolving_functions_in_realm(vm, realm);
            // NB: The new functions share an alreadyResolved record of their own, which takes over from this one.
            self.flags.set(flags | ALREADY_RESOLVED);
            let function = if reject {
                resolving_functions.reject
            } else {
                resolving_functions.resolve
            };
            return call_function_object(vm, function, Value::UNDEFINED, &[value]);
        }

        // 6. Set alreadyResolved.[[Value]] to true.
        self.flags.set(flags | ALREADY_RESOLVED);

        if reject {
            // 7. Perform RejectPromise(promise, reason).
            promise.reject(vm, value);
        } else {
            // 7.-16. Perform PerformPromiseResolution(promise, resolution, sync).
            promise.resolve_from_capability(vm, value);
        }

        // 8. Return undefined.
        Ok(Value::UNDEFINED)
    }

    /// The realm to settle the promise from, for a capability that has no resolving functions.
    pub fn realm_without_resolving_functions(&self) -> Option<Gc<Realm>> {
        self.realm.get()
    }

    pub fn promise(&self) -> Gc<Object> {
        self.promise.get()
    }

    pub fn resolve(&self) -> Gc<FunctionObject> {
        self.resolve.get().expect("this capability has resolving functions")
    }

    pub fn reject(&self) -> Gc<FunctionObject> {
        self.reject.get().expect("this capability has resolving functions")
    }
}

// 27.2.1.1.1 IfAbruptRejectPromise ( value, capability ), https://tc39.es/ecma262/#sec-ifabruptrejectpromise
/// TRY_OR_REJECT(vm, capability, expression), for a function that returns ThrowCompletionOr<Value>.
macro_rules! try_or_reject {
    ($vm:expr, $capability:expr, $expression:expr) => {
        match $expression {
            Ok(value) => value,
            // 1. If value is an abrupt completion, then
            Err(throw) => {
                let throw: $crate::runtime::completion::Throw = throw;
                // a. Perform ? Call(capability.[[Reject]], undefined, « value.[[Value]] »).
                $capability.call_reject($vm, throw.value())?;

                // b. Return capability.[[Promise]].
                return Ok($crate::layout::value::Value::from_object($capability.promise()));
            }
        }
        // 2. Else if value is a Completion Record, set value to value.[[Value]].
    };
}

// 27.2.1.1.1 IfAbruptRejectPromise ( value, capability ), https://tc39.es/ecma262/#sec-ifabruptrejectpromise
/// TRY_OR_MUST_REJECT(vm, capability, expression), for a function that returns the capability's promise, and whose
/// capability's reject function cannot throw.
macro_rules! try_or_must_reject {
    ($vm:expr, $capability:expr, $expression:expr) => {
        match $expression {
            Ok(value) => value,
            // 1. If value is an abrupt completion, then
            Err(throw) => {
                let throw: $crate::runtime::completion::Throw = throw;
                // a. Perform ? Call(capability.[[Reject]], undefined, « value.[[Value]] »).
                $crate::runtime::completion::Must::must($capability.call_reject($vm, throw.value()));

                // b. Return capability.[[Promise]].
                return $capability.promise();
            }
        }
        // 2. Else if value is a Completion Record, set value to value.[[Value]].
    };
}

pub(crate) use {try_or_must_reject, try_or_reject};

/// The Record { [[Resolve]], [[Reject]] } the executor of NewPromiseCapability fills in.
#[repr(C)]
#[derive(Trace)]
struct ResolvingFunctions {
    header: CellHeader,
    resolve: Cell<Value>,
    reject: Cell<Value>,
}

define_cell!(ResolvingFunctions, Other);

// 27.2.1.5 NewPromiseCapability ( C ), https://tc39.es/ecma262/#sec-newpromisecapability
pub fn new_promise_capability(vm: &Vm, constructor: Value) -> ThrowCompletionOr<Gc<PromiseCapability>> {
    let realm = vm.current_realm().expect("there is a current realm");

    // 1. If IsConstructor(C) is false, throw a TypeError exception.
    if !constructor.is_constructor() {
        return vm.throw_completion(ErrorKind::TypeError, ErrorType::NotAConstructor, &[&constructor]);
    }

    // 2. NOTE: C is assumed to be a constructor function that supports the parameter conventions of the Promise constructor (see 27.2.3.1).

    // OPTIMIZATION: Constructing the intrinsic Promise only creates a Promise and its resolving functions before invoking
    //               the executor below. Create the resulting capability directly to avoid the temporary executor closure.
    if constructor.as_function() == realm.intrinsics().promise_constructor(vm).upcast() {
        let promise = ordinary_create_from_constructor_of(
            vm,
            realm,
            constructor.as_function(),
            |intrinsics, vm| intrinsics.promise_prototype(vm),
            |defer_gc, prototype| Promise::new(defer_gc, vm, realm, Promise::CLASS, prototype),
        )?;
        let resolving_functions = promise.create_resolving_functions(vm);
        return Ok(PromiseCapability::create(
            vm,
            promise.upcast(),
            resolving_functions.resolve,
            resolving_functions.reject,
        ));
    }

    // 3. Let resolvingFunctions be the Record { [[Resolve]]: undefined, [[Reject]]: undefined }.
    let resolving_functions = vm.heap().allocate(|_| ResolvingFunctions {
        header: CellHeader::for_class(ResolvingFunctions::CLASS),
        resolve: Cell::new(Value::UNDEFINED),
        reject: Cell::new(Value::UNDEFINED),
    });

    // 4. Let executorClosure be a new Abstract Closure with parameters (resolve, reject) that captures resolvingFunctions and performs the following steps when called:
    // 5. Let executor be CreateBuiltinFunction(executorClosure, 2, "", « »).
    let executor = NativeFunction::create_anonymous(
        vm,
        resolving_functions,
        |vm, resolving_functions| {
            let resolve = vm.argument(0);
            let reject = vm.argument(1);

            // No idea what other engines say here.
            // a. If promiseCapability.[[Resolve]] is not undefined, throw a TypeError exception.
            if !resolving_functions.resolve.get().is_undefined() {
                return vm.throw_completion(
                    ErrorKind::TypeError,
                    ErrorType::GetCapabilitiesExecutorCalledMultipleTimes,
                    &[],
                );
            }

            // b. If promiseCapability.[[Reject]] is not undefined, throw a TypeError exception.
            if !resolving_functions.reject.get().is_undefined() {
                return vm.throw_completion(
                    ErrorKind::TypeError,
                    ErrorType::GetCapabilitiesExecutorCalledMultipleTimes,
                    &[],
                );
            }

            // c. Set promiseCapability.[[Resolve]] to resolve.
            resolving_functions.resolve.set(resolve);

            // d. Set promiseCapability.[[Reject]] to reject.
            resolving_functions.reject.set(reject);

            // e. Return undefined.
            Ok(Value::UNDEFINED)
        },
        2,
    );

    // 6. Let promise be ? Construct(C, « executor »).
    let promise = construct(vm, constructor.as_function(), &[Value::from_object(executor)], None)?;

    //  7. If IsCallable(resolvingFunctions.[[Resolve]]) is false, throw a TypeError exception.
    let resolve = resolving_functions.resolve.get();
    if !resolve.is_function() {
        return vm.throw_completion(
            ErrorKind::TypeError,
            ErrorType::NotAFunction,
            &[&"Promise capability resolve value"],
        );
    }

    // 8. If IsCallable(resolvingFunctions.[[Reject]]) is false, throw a TypeError exception.
    let reject = resolving_functions.reject.get();
    if !reject.is_function() {
        return vm.throw_completion(
            ErrorKind::TypeError,
            ErrorType::NotAFunction,
            &[&"Promise capability reject value"],
        );
    }

    // 9. Return the PromiseCapability Record { [[Promise]]: promise, [[Resolve]]: resolvingFunctions.[[Resolve]], [[Reject]]: resolvingFunctions.[[Reject]] }.
    Ok(PromiseCapability::create(
        vm,
        promise,
        resolve.as_function(),
        reject.as_function(),
    ))
}
