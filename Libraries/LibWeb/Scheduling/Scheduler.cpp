/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <LibGC/Heap.h>
#include <LibJS/HostClassBuilder.h>
#include <LibJS/Runtime/VM.h>
#include <LibWeb/DOM/EventTarget.h>
#include <LibWeb/HTML/EventLoop/EventLoop.h>
#include <LibWeb/HTML/Scripting/Environments.h>
#include <LibWeb/HTML/Scripting/TemporaryExecutionContext.h>
#include <LibWeb/HTML/WindowOrWorkerGlobalScope.h>
#include <LibWeb/Scheduling/Scheduler.h>
#include <LibWeb/WebIDL/AbstractOperations.h>
#include <LibWeb/WebIDL/Promise.h>

namespace Web::Scheduling {

extern "C" {
bool web_rust_task_signal_priority(DOM::AbortSignal const*, u8* priority);
bool web_rust_task_signal_add_priority_change_algorithm(JSVM*, DOM::AbortSignal*, GC::Function<void()>*, u64* id);
void web_rust_task_signal_remove_priority_change_algorithm(JSVM*, DOM::AbortSignal*, u64 id);
}

// The priority of the signal if it is a TaskSignal, as Bindings/Rust/src/scheduling/task_signal.rs passes it.
static Optional<TaskPriority> priority_of_task_signal(DOM::AbortSignal const& signal)
{
    u8 priority = 0;
    if (!web_rust_task_signal_priority(&signal, &priority))
        return {};
    switch (priority) {
    case 0:
        return TaskPriority::UserBlocking;
    case 1:
        return TaskPriority::UserVisible;
    default:
        return TaskPriority::Background;
    }
}

GC_DEFINE_ALLOCATOR(SchedulerTask);
GC_DEFINE_ALLOCATOR(Scheduler);

void SchedulerTask::visit_edges(Visitor& visitor)
{
    Base::visit_edges(visitor);
    visitor.visit(m_callback);
    visitor.visit(m_promise);
    visitor.visit(m_signal);
}

GC::Ref<Scheduler> Scheduler::create(DOM::EventTarget& global)
{
    return GC::Heap::the().allocate<Scheduler>(global);
}

Scheduler::Scheduler(DOM::EventTarget& global)
    : m_global(global)
{
}

Scheduler::~Scheduler() = default;

void Scheduler::visit_edges(GC::Cell::Visitor& visitor)
{
    Base::visit_edges(visitor);
    visitor.visit(m_global);
    for (auto const& queue : m_queues)
        visitor.visit(queue);
}

GC::Ptr<Bindings::Wrappable> Scheduler::relevant_global_impl() const
{
    return m_global;
}

size_t Scheduler::queue_index(TaskPriority priority, IsContinuation is_continuation)
{
    size_t rank = 0;
    switch (priority) {
    case TaskPriority::UserBlocking:
        rank = 0;
        break;
    case TaskPriority::UserVisible:
        rank = 1;
        break;
    case TaskPriority::Background:
        rank = 2;
        break;
    }
    return rank * 2 + (is_continuation == IsContinuation::Yes ? 0 : 1);
}

// https://wicg.github.io/scheduling-apis/#dom-scheduler-posttask
GC::Ref<WebIDL::Promise> Scheduler::post_task(GC::Ref<WebIDL::CallbackType> callback, Bindings::SchedulerPostTaskOptions const& options)
{
    auto& realm = HTML::relevant_realm(HTML::relevant_window_or_worker_global_scope(*m_global));

    // 1. Let result be a new promise.
    auto result = WebIDL::create_promise(realm);

    // 2. If options["signal"] exists and is aborted, then reject result with its abort reason and return result.
    auto signal = options.signal;
    if (signal && signal->aborted()) {
        WebIDL::reject_promise(realm, result, signal->reason());
        return result;
    }

    // 3. If options["priority"] exists, the task has that priority for good. Otherwise, if options["signal"] is a
    //    TaskSignal, the task has the signal's priority and follows its changes. Otherwise it is "user-visible".
    Optional<TaskPriority> priority_of_signal;
    if (!options.priority.has_value() && signal)
        priority_of_signal = priority_of_task_signal(*signal);
    auto priority = options.priority.value_or(priority_of_signal.value_or(TaskPriority::UserVisible));

    auto task = heap().allocate<SchedulerTask>(callback, result, signal);
    task->priority = priority;
    if (priority_of_signal.has_value()) {
        u64 id = 0;
        auto algorithm = GC::create_function(heap(), GC::captures(*this, task), [](Scheduler& self, GC::Ref<SchedulerTask> task) {
            if (auto priority = priority_of_task_signal(*task->signal()); priority.has_value())
                self.change_priority(*task, *priority);
        });
        if (web_rust_task_signal_add_priority_change_algorithm(JS::HostABI::vm_to_abi(JS::VM::the()), signal.ptr(), algorithm.ptr(), &id))
            task->priority_change_algorithm_id = id;
    }

    // 4. If options["signal"] exists, then add the following abort steps to it: remove the task from its queue or stop
    //    its delay, and reject result with the signal's abort reason.
    if (signal) {
        task->abort_algorithm_id = signal->add_abort_algorithm(GC::create_function(heap(), GC::captures(*this, task), [](Scheduler& self, GC::Ref<SchedulerTask> task) {
            if (task->is_settled)
                return;
            self.settle(*task);
            if (task->delay_timer_key.has_value()) {
                HTML::relevant_window_or_worker_global_scope(*self.m_global).cancel_timeout_steps(*task->delay_timer_key);
                task->delay_timer_key.clear();
            }
            self.remove(*task);
            auto& realm = HTML::relevant_realm(*task->promise()->promise());
            HTML::TemporaryExecutionContext context(realm);
            WebIDL::reject_promise(realm, task->promise(), task->signal()->reason());
        }));
    }

    // 5. If options["delay"] is greater than 0, then queue the task once that many milliseconds have passed.
    auto delay = options.delay;
    if (delay > 0) {
        task->delay_timer_key = HTML::relevant_window_or_worker_global_scope(*m_global).run_steps_after_a_timeout(delay, GC::create_function(heap(), GC::captures(*this, task), [](Scheduler& self, GC::Ref<SchedulerTask> task) {
            task->delay_timer_key.clear();
            if (!task->is_settled)
                self.schedule(task, task->priority, IsContinuation::No);
        }));
        return result;
    }

    // 6. Otherwise, queue the task now.
    schedule(task, priority, IsContinuation::No);
    return result;
}

// https://wicg.github.io/scheduling-apis/#dom-scheduler-yield
GC::Ref<WebIDL::Promise> Scheduler::yield()
{
    auto& realm = HTML::relevant_realm(HTML::relevant_window_or_worker_global_scope(*m_global));
    auto result = WebIDL::create_promise(realm);

    // NB: The continuation goes before the posted tasks of its priority, so the code that yielded goes on before new
    //     work of the same priority, but after input and rendering had their turn.
    auto task = heap().allocate<SchedulerTask>(nullptr, result, nullptr);
    schedule(task, TaskPriority::UserVisible, IsContinuation::Yes);
    return result;
}

// https://wicg.github.io/scheduling-apis/#schedule-a-task
void Scheduler::schedule(GC::Ref<SchedulerTask> task, TaskPriority priority, IsContinuation is_continuation)
{
    task->enqueue_order = m_next_enqueue_order++;
    task->priority = priority;
    m_queues[queue_index(priority, is_continuation)].append(task);

    // NB: Each queued task queues one task of the event loop, which runs whichever task of the highest priority waits
    //     then.
    HTML::queue_global_task(HTML::Task::Source::PostedTask, HTML::relevant_global_object(HTML::relevant_window_or_worker_global_scope(*m_global)), GC::create_function(heap(), GC::captures(*this), [](Scheduler& self) {
        self.run_the_next_task();
    }));
}

// https://wicg.github.io/scheduling-apis/#sec-scheduler-alg-scheduling-tasks-and-continuations
// NB: The task moves to the queue of its new priority, before the tasks there that were queued after it, which keeps
//     the order of enqueue order that dynamic priority task queues would give.
void Scheduler::change_priority(SchedulerTask& task, TaskPriority priority)
{
    if (task.is_settled || task.priority == priority)
        return;
    auto old_priority = task.priority;
    task.priority = priority;
    // NB: A task that waits for its delay is queued with its priority once the delay is over.
    if (task.delay_timer_key.has_value())
        return;
    auto& old_queue = m_queues[queue_index(old_priority, IsContinuation::No)];
    auto index = old_queue.find_first_index_if([&](auto const& queued) { return queued.ptr() == &task; });
    if (!index.has_value())
        return;
    GC::Ref<SchedulerTask> moved = old_queue.take(*index);
    auto& new_queue = m_queues[queue_index(priority, IsContinuation::No)];
    auto position = new_queue.find_first_index_if([&](auto const& queued) { return queued->enqueue_order > moved->enqueue_order; });
    new_queue.insert(position.value_or(new_queue.size()), moved);
}

// Marks the task as run or aborted, which no longer follows its signal.
void Scheduler::settle(SchedulerTask& task)
{
    task.is_settled = true;
    if (task.signal() && task.abort_algorithm_id.has_value())
        task.signal()->remove_abort_algorithm(*task.abort_algorithm_id);
    if (task.signal() && task.priority_change_algorithm_id.has_value())
        web_rust_task_signal_remove_priority_change_algorithm(JS::HostABI::vm_to_abi(JS::VM::the()), task.signal().ptr(), *task.priority_change_algorithm_id);
    task.abort_algorithm_id.clear();
    task.priority_change_algorithm_id.clear();
}

void Scheduler::remove(SchedulerTask& task)
{
    for (auto& queue : m_queues) {
        queue.remove_first_matching([&](auto const& queued) { return queued.ptr() == &task; });
    }
}

// https://wicg.github.io/scheduling-apis/#scheduler-task-queue-run
void Scheduler::run_the_next_task()
{
    GC::Ptr<SchedulerTask> task;
    for (auto& queue : m_queues) {
        if (!queue.is_empty()) {
            task = queue.take_first();
            break;
        }
    }
    if (!task)
        return;

    settle(*task);

    auto& realm = HTML::relevant_realm(*task->promise()->promise());

    // NB: The continuation of yield() only resolves its promise.
    if (!task->callback()) {
        HTML::TemporaryExecutionContext context(realm);
        WebIDL::resolve_promise(realm, task->promise(), JS::js_undefined());
        return;
    }

    // 1. Let callbackResult be the result of invoking the callback with « » and "rethrow".
    auto callback_result = WebIDL::invoke_callback(*task->callback(), {}, WebIDL::ExceptionBehavior::Rethrow, {});

    // 2. If that threw, reject the promise with the exception; otherwise resolve it with the result.
    HTML::TemporaryExecutionContext context(realm);
    if (callback_result.is_abrupt())
        WebIDL::reject_promise(realm, task->promise(), callback_result.release_error().value());
    else
        WebIDL::resolve_promise(realm, task->promise(), callback_result.release_value());
}

}
