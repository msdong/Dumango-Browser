/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/Array.h>
#include <AK/Optional.h>
#include <AK/Vector.h>
#include <LibGC/CellAllocator.h>
#include <LibWeb/Bindings/Scheduler.h>
#include <LibWeb/Bindings/Wrappable.h>
#include <LibWeb/DOM/AbortSignal.h>
#include <LibWeb/Forward.h>
#include <LibWeb/WebIDL/CallbackType.h>

namespace Web::Scheduling {

using TaskPriority = Bindings::TaskPriority;

// https://wicg.github.io/scheduling-apis/#scheduler-task
// A task posted with postTask(), or the continuation of yield(), while it waits in its scheduler task queue.
class SchedulerTask final : public GC::Cell {
    GC_CELL(SchedulerTask, GC::Cell);
    GC_DECLARE_ALLOCATOR(SchedulerTask);

public:
    SchedulerTask(GC::Ptr<WebIDL::CallbackType> callback, GC::Ref<WebIDL::Promise> promise, GC::Ptr<DOM::AbortSignal> signal)
        : m_callback(callback)
        , m_promise(promise)
        , m_signal(signal)
    {
    }

    GC::Ptr<WebIDL::CallbackType> callback() const { return m_callback; }
    GC::Ref<WebIDL::Promise> promise() const { return m_promise; }
    GC::Ptr<DOM::AbortSignal> signal() const { return m_signal; }

    Optional<DOM::AbortSignal::AbortAlgorithmID> abort_algorithm_id;
    Optional<i32> delay_timer_key;
    bool is_settled { false };

    // https://wicg.github.io/scheduling-apis/#scheduler-task-enqueue-order
    u64 enqueue_order { 0 };
    // The priority whose queue the task waits in, or will once its delay is over. It follows the priority of the
    // TaskSignal it was posted with, if no priority was given.
    TaskPriority priority { TaskPriority::UserVisible };
    Optional<u64> priority_change_algorithm_id;

private:
    virtual void visit_edges(Visitor&) override;

    GC::Ptr<WebIDL::CallbackType> m_callback;
    GC::Ref<WebIDL::Promise> m_promise;
    GC::Ptr<DOM::AbortSignal> m_signal;
};

// https://wicg.github.io/scheduling-apis/#sec-scheduler
// Runs the tasks of a page or worker by priority: user-blocking before user-visible before background, and the
// continuation of a yield() before the posted tasks of its priority, each in the order it was queued.
class Scheduler final : public Bindings::GCAllocatedWrappable {
    WEB_WRAPPABLE(Scheduler, Bindings::GCAllocatedWrappable);
    GC_DECLARE_ALLOCATOR(Scheduler);

public:
    [[nodiscard]] static GC::Ref<Scheduler> create(DOM::EventTarget& global);
    virtual ~Scheduler() override;

    GC::Ref<WebIDL::Promise> post_task(GC::Ref<WebIDL::CallbackType> callback, Bindings::SchedulerPostTaskOptions const& options);
    GC::Ref<WebIDL::Promise> yield();

private:
    explicit Scheduler(DOM::EventTarget& global);

    virtual void visit_edges(GC::Cell::Visitor&) override;
    virtual GC::Ptr<Bindings::Wrappable> relevant_global_impl() const override;

    enum class IsContinuation : u8 {
        No,
        Yes,
    };
    static size_t queue_index(TaskPriority, IsContinuation);
    void schedule(GC::Ref<SchedulerTask>, TaskPriority, IsContinuation);
    void run_the_next_task();
    void remove(SchedulerTask&);
    void change_priority(SchedulerTask&, TaskPriority);
    void settle(SchedulerTask&);

    GC::Ref<DOM::EventTarget> m_global;

    // https://wicg.github.io/scheduling-apis/#scheduler-task-queue
    // The queues from the highest priority to the lowest: user-blocking continuations, user-blocking tasks,
    // user-visible continuations, user-visible tasks, background continuations, background tasks.
    Array<Vector<GC::Ref<SchedulerTask>>, 6> m_queues;
    u64 m_next_enqueue_order { 1 };
};

}
