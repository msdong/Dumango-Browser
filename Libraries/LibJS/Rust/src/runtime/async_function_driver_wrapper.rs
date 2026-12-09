/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

use core::cell::Cell;
use core::ops::Deref;
use core::ptr::NonNull;

use libjs_runtime_macros::Trace;

use crate::gc::class::{GcCell, define_cell};
use crate::gc::heap_function::HeapFunction;
use crate::gc::heap_function::create_heap_function;
use crate::interpreter::execution_context::SettlingContext;
use crate::interpreter::vm::Vm;
use crate::layout::cell::Gc;
use crate::layout::execution_context::ExecutionContext;
use crate::layout::object::Object;
use crate::layout::value::Value;
use crate::runtime::completion::{Completion, CompletionType, ThrowCompletionOr};
use crate::runtime::generator_object::{GeneratingFunction, GeneratorObject, GeneratorState, IterationResult};
use crate::runtime::promise::{Promise, PromiseState, promise_resolve_with_new_promise};
use crate::runtime::promise_jobs::PromiseJob;
use crate::runtime::promise_reaction::{PromiseReaction, PromiseReactionType};
use crate::runtime::realm::Realm;
use crate::runtime::special_property_cache::{self, SpecialPropertyKey};
use crate::runtime::value::same_value;

#[repr(C)]
#[derive(Trace)]
pub struct AsyncFunctionDriverWrapper {
    base: Promise,
    generator_object: Cell<Gc<GeneratorObject>>,
    top_level_promise: Cell<Gc<Promise>>,
    /// The context that runs the steps that settle what the async function awaits.
    /// OPTIMIZATION: It lives in the wrapper, which resuming the async function reads anyway.
    suspended_execution_context: SettlingContext,
    /// The job that resumes the async function after an await, which every await enqueues again.
    resume_job: Cell<Option<Gc<HeapFunction>>>,
    /// The fulfill and reject reactions with which the async function awaits a promise that is still pending.
    await_fulfill_reaction: Cell<Option<Gc<PromiseReaction>>>,
    await_reject_reaction: Cell<Option<Gc<PromiseReaction>>>,
    /// What the resume job resumes the async function with, while it is enqueued.
    resume_value: Cell<Value>,
    resume_is_fulfilled: Cell<bool>,
    is_initial_execution: Cell<bool>,
}

define_cell!(AsyncFunctionDriverWrapper, Object, extends: [Promise, Object]);

impl Deref for AsyncFunctionDriverWrapper {
    type Target = Promise;

    fn deref(&self) -> &Promise {
        &self.base
    }
}

/// Whether awaiting `promise` can skip PromiseResolve and the reaction, since it is an already-settled intrinsic Promise
/// whose constructor is the intrinsic %Promise%.
fn is_settled_intrinsic_promise(vm: &Vm, realm: Gc<Realm>, promise: &Promise) -> bool {
    if promise.state() == PromiseState::Pending {
        return false;
    }
    // NB: The special property cache knows what Get gives for the shape without running code.
    if let Some(constructor) = special_property_cache::known(promise, SpecialPropertyKey::Constructor) {
        return constructor == Value::from_object(realm.intrinsics().promise_constructor(vm));
    }
    let promise_prototype = realm.intrinsics().promise_prototype(vm);
    promise.shape().property_count() == 0
        && promise.shape().prototype() == Some(promise_prototype)
        && promise_prototype.get_without_side_effects(vm, &vm.names.constructor)
            == Value::from_object(realm.intrinsics().promise_constructor(vm))
}

impl AsyncFunctionDriverWrapper {
    // 15.8.4 Runtime Semantics: EvaluateAsyncFunctionBody, https://tc39.es/ecma262/#sec-runtime-semantics-evaluateasyncfunctionbody
    // 27.7.5.1 AsyncFunctionStart ( promiseCapability, asyncFunctionBody ), https://tc39.es/ecma262/#sec-async-functions-abstract-operations-async-function-start
    /// Starts an async function whose bytecode just ran in its call's execution context `context`, from
    /// FunctionDeclarationInstantiation until it first awaited, returned or threw (`result`), and returns its promise.
    ///
    /// OPTIMIZATION: The spec runs the body in a copy of the call's execution context (asyncContext). The bytecode runs
    ///               it in the call's own context until it first awaits, and the async function gets its copy and a
    ///               driver only then, since nothing resumes the call's context. A function that never awaits needs
    ///               neither.
    pub fn start(
        vm: &Vm,
        realm: Gc<Realm>,
        generating_function: GeneratingFunction,
        context: &ExecutionContext,
        result: Result<Value, Value>,
    ) -> Gc<Promise> {
        // 1. Let promiseCapability be ! NewPromiseCapability(%Promise%).
        let top_level_promise = Promise::create(vm, realm);

        let value = match result {
            // 3. If completion is an abrupt completion, then
            //     a. Perform ! Call(promiseCapability.[[Reject]], undefined, « completion.[[Value]] »).
            // NB: The same goes for a throw completion of the body (AsyncBlockStart).
            Err(exception) => {
                top_level_promise.reject(vm, exception);
                return top_level_promise;
            }
            Ok(value) if value.is_empty() => Value::UNDEFINED,
            Ok(value) => value,
        };

        // NB: The body returned without awaiting.
        if context.yield_continuation.get() == ExecutionContext::NO_YIELD_CONTINUATION {
            // NB: Nothing else resolves the promise, so it needs no resolving functions.
            top_level_promise.resolve(vm, value);
            return top_level_promise;
        }

        // NB: The body awaits `value`, suspended like a generator at a yield.
        let generator_object = GeneratorObject::create(vm, realm, generating_function, context.copy());
        generator_object.set_generator_state(GeneratorState::SuspendedYield);
        // Note: The top_level_promise is also kept alive by this Wrapper
        let wrapper = realm.create_object(vm, |defer_gc| AsyncFunctionDriverWrapper {
            base: Promise::new(
                defer_gc,
                vm,
                realm,
                Self::CLASS,
                realm.intrinsics().promise_prototype(vm),
            ),
            generator_object: Cell::new(generator_object),
            top_level_promise: Cell::new(top_level_promise),
            suspended_execution_context: SettlingContext::new(),
            resume_job: Cell::new(None),
            await_fulfill_reaction: Cell::new(None),
            await_reject_reaction: Cell::new(None),
            resume_value: Cell::new(Value::UNDEFINED),
            resume_is_fulfilled: Cell::new(false),
            is_initial_execution: Cell::new(true),
        });
        Self::run(wrapper, vm, Ok(IterationResult::new(value, false)));

        top_level_promise
    }

    fn suspended_execution_context(&self) -> NonNull<ExecutionContext> {
        assert!(
            self.suspended_execution_context.is_copy(),
            "the async function has suspended"
        );
        self.suspended_execution_context.as_non_null()
    }

    // 27.7.5.3 Await ( value ), https://tc39.es/ecma262/#await
    fn r#await(this: Gc<AsyncFunctionDriverWrapper>, vm: &Vm, value: Value) -> ThrowCompletionOr<()> {
        let realm = vm.current_realm().expect("there is a current realm");

        // 1. Let asyncContext be the running execution context.
        // NB: The generator object keeps the context the async function resumes in. This one only runs the steps that
        //     settle what it awaits, as the running context of the function's realm and script, so it holds none of
        //     the values of the function's frame.
        if !this.suspended_execution_context.is_copy() {
            vm.running_execution_context_if_any()
                .expect("an async function awaits in an execution context")
                .copy_without_values_to(&this.suspended_execution_context);
        }

        // OPTIMIZATION: Fast path for non-thenable values.
        //
        // Per spec, PromiseResolve wraps a primitive in a new resolved promise, and PerformPromiseThen attaches
        // reactions to it that enqueue a job. A primitive is never thenable, so enqueue the job that resumes the
        // async function right away.
        if !value.is_object() {
            Self::schedule_resume(this, vm, value, true);
            return Ok(());
        }

        // 2. Let promise be ? PromiseResolve(%Promise%, value).
        let promise_constructor = realm.intrinsics().promise_constructor(vm);
        let promise_object = match value.as_object().downcast::<Promise>() {
            // NB: Step 1 of PromiseResolve, which gives a Promise itself if its constructor is %Promise%.
            Some(promise) => {
                let value_constructor = special_property_cache::get(vm, &promise, SpecialPropertyKey::Constructor)?;
                if same_value(value_constructor, Value::from_object(promise_constructor)) {
                    promise.upcast()
                } else {
                    promise_resolve_with_new_promise(vm, promise_constructor.upcast(), value)?
                }
            }
            None => promise_resolve_with_new_promise(vm, promise_constructor.upcast(), value)?,
        };
        let promise = promise_object
            .downcast::<Promise>()
            .expect("PromiseResolve of %Promise% returns a Promise");

        // OPTIMIZATION: A settled promise enqueues the reaction job right away, and that job resumes the async function.
        //               Enqueue the resume job directly, after what PerformPromiseThen does for a rejected promise
        //               nothing handled yet.
        if promise.state() != PromiseState::Pending {
            promise.mark_handled(vm);
            Self::schedule_resume(this, vm, promise.result(), promise.state() == PromiseState::Fulfilled);
            return Ok(());
        }

        // 3. Let fulfilledClosure be a new Abstract Closure with parameters (v) that captures asyncContext and performs the
        //    following steps when called:
        //     a. Let prevContext be the running execution context.
        //     b. Suspend prevContext.
        //     c. Push asyncContext onto the execution context stack; asyncContext is now the running execution context.
        //     d. Resume the suspended evaluation of asyncContext using NormalCompletion(v) as the result of the operation
        //        that suspended it.
        //     e. Assert: When we reach this step, asyncContext has already been removed from the execution context stack
        //        and prevContext is the currently running execution context.
        //     f. Return undefined.
        // 4. Let onFulfilled be CreateBuiltinFunction(fulfilledClosure, 1, "", « »).
        // 5. Let rejectedClosure be a new Abstract Closure with parameters (reason) that captures asyncContext and performs
        //    the following steps when called:
        //     (the same steps, resuming with ThrowCompletion(reason))
        // 6. Let onRejected be CreateBuiltinFunction(rejectedClosure, 1, "", « »).
        // 7. Perform PerformPromiseThen(promise, onFulfilled, onRejected).
        // OPTIMIZATION: Nothing but the reaction jobs can reach onFulfilled and onRejected, which only resume the async
        //               function. Its reactions of Await stand in for both: their job is the resume job, which does what
        //               the closures do.
        let (fulfill_reaction, reject_reaction) = this.await_reactions(vm);
        promise.perform_then_with_await_reactions(vm, fulfill_reaction, reject_reaction);

        // NOTE: None of these are necessary. 8-12 are handled by step d of the above closures.
        // 8. Remove asyncContext from the execution context stack and restore the execution context that is at the top of the
        //    execution context stack as the running execution context.
        // 9. Let callerContext be the running execution context.
        // 10. Resume callerContext passing empty. If asyncContext is ever resumed again, let completion be the Completion Record with which it is resumed.
        // 11. Assert: If control reaches here, then asyncContext is the running execution context again.
        // 12. Return completion.
        Ok(())
    }

    /// The reactions of Await of the async function, made the first time it awaits a pending promise.
    fn await_reactions(&self, vm: &Vm) -> (Gc<PromiseReaction>, Gc<PromiseReaction>) {
        if let (Some(fulfill_reaction), Some(reject_reaction)) =
            (self.await_fulfill_reaction.get(), self.await_reject_reaction.get())
        {
            return (fulfill_reaction, reject_reaction);
        }
        let this = Gc::from_ref(self).upcast();
        let fulfill_reaction = PromiseReaction::create_await(vm, PromiseReactionType::Fulfill, this);
        let reject_reaction = PromiseReaction::create_await(vm, PromiseReactionType::Reject, this);
        self.await_fulfill_reaction.set(Some(fulfill_reaction));
        self.await_reject_reaction.set(Some(reject_reaction));
        (fulfill_reaction, reject_reaction)
    }

    /// The job of a reaction of Await of the async function `this` to its promise settling with `value`, which
    /// resumes it with a normal completion if `is_fulfilled` and with a throw completion otherwise.
    ///
    /// OPTIMIZATION: The async function has at most one such job enqueued, since it awaits again only after it ran. So
    ///               every await enqueues the same job, which takes what it resumes with from the async function.
    pub(crate) fn resume_job(
        this: Gc<AsyncFunctionDriverWrapper>,
        vm: &Vm,
        value: Value,
        is_fulfilled: bool,
    ) -> PromiseJob {
        this.resume_value.set(value);
        this.resume_is_fulfilled.set(is_fulfilled);
        let job = match this.resume_job.get() {
            Some(job) => job,
            None => {
                let job = create_heap_function(vm, this, |vm, &this: &Gc<AsyncFunctionDriverWrapper>| {
                    let value = this.resume_value.replace(Value::UNDEFINED);
                    let is_fulfilled = this.resume_is_fulfilled.get();

                    // a. Let prevContext be the running execution context.
                    let prev_context = vm.running_execution_context();

                    // b. Suspend prevContext.
                    // c. Push asyncContext onto the execution context stack; asyncContext is now the running execution context.
                    vm.push_resumed_execution_context_checking_stack_space(this.suspended_execution_context())?;

                    // d. Resume the suspended evaluation of asyncContext using NormalCompletion(v) or ThrowCompletion(reason)
                    //    as the result of the operation that suspended it.
                    Self::continue_async_execution(this, vm, value, is_fulfilled);
                    vm.pop_execution_context();

                    // e. Assert: When we reach this step, asyncContext has already been removed from the execution context stack and
                    //    prevContext is the currently running execution context.
                    assert!(vm.running_execution_context() == prev_context);

                    // f. Return undefined.
                    Ok(Value::UNDEFINED)
                });
                this.resume_job.set(Some(job));
                job
            }
        };
        // NB: The realm of the closures is that of the async function.
        PromiseJob {
            job,
            realm: Some(this.shape().realm()),
        }
    }

    fn schedule_resume(this: Gc<AsyncFunctionDriverWrapper>, vm: &Vm, value: Value, is_fulfilled: bool) {
        let job = Self::resume_job(this, vm, value, is_fulfilled);
        vm.host_enqueue_promise_job()(vm, job.job, job.realm);
    }

    fn continue_async_execution(this: Gc<AsyncFunctionDriverWrapper>, vm: &Vm, value: Value, is_successful: bool) {
        let generator_object = this.generator_object.get();
        let generator_result = if is_successful {
            generator_object.resume(vm, value, None)
        } else {
            crate::embedding::completion::log_exception_if_enabled(vm, value);
            generator_object.resume_abrupt(vm, Completion::new(CompletionType::Throw, value), None)
        };
        Self::run(this, vm, generator_result);
    }

    /// Continues the async function from what its generator last returned (`generator_result`): settles its promise if
    /// it completed, and awaits the value it awaits otherwise, resuming it right away where it can.
    fn run(this: Gc<AsyncFunctionDriverWrapper>, vm: &Vm, mut generator_result: ThrowCompletionOr<IterationResult>) {
        let generator_object = this.generator_object.get();
        let result: ThrowCompletionOr<()> = loop {
            let result: IterationResult = match generator_result {
                Err(throw) => break Err(throw),
                Ok(result) => result,
            };
            let promise_value = result.value;
            if result.done {
                // AsyncBlockStart resolves return completions via promiseCapability.[[Resolve]], which adopts returned
                // thenables without turning `return value;` into `return await value;`.
                // NB: Nothing else resolves the promise, so it needs no resolving functions.
                this.top_level_promise.get().resolve(vm, promise_value);
                break Ok(());
            }

            // We hit `await value`
            //
            // OPTIMIZATION: Synchronous await fast path.
            // If we're not in the initial execution (i.e. we were resumed from a microtask)
            // and the microtask queue is empty, we can resolve the await synchronously
            // without suspending. This is safe because no other microtask can observe the
            // difference in execution order.
            if !this.is_initial_execution.get() && vm.host_promise_job_queue_is_empty()(vm) {
                let realm = vm.current_realm().expect("there is a current realm");
                if !promise_value.is_object() {
                    // Primitive values are never thenable.
                    generator_result = generator_object.resume(vm, promise_value, None);
                    continue;
                }
                if let Some(promise) = promise_value.as_object().downcast::<Promise>()
                    && is_settled_intrinsic_promise(vm, realm, &promise)
                {
                    let is_fulfilled = promise.state() == PromiseState::Fulfilled;
                    promise.mark_handled(vm);
                    generator_result = if is_fulfilled {
                        generator_object.resume(vm, promise.result(), None)
                    } else {
                        crate::embedding::completion::log_exception_if_enabled(vm, promise.result());
                        generator_object.resume_abrupt(
                            vm,
                            Completion::new(CompletionType::Throw, promise.result()),
                            None,
                        )
                    };
                    continue;
                }
            }

            if let Err(throw) = Self::r#await(this, vm, promise_value) {
                generator_result = generator_object.resume_abrupt(vm, throw.into(), None);
                continue;
            }
            this.is_initial_execution.set(false);
            break Ok(());
        };

        if let Err(throw) = result {
            this.top_level_promise.get().reject(vm, throw.value());
        }
    }
}
