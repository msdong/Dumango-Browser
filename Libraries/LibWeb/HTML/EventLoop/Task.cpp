/*
 * Copyright (c) 2021-2024, Andreas Kling <andreas@ladybird.org>
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/Diagnostics.h>
#include <AK/IDAllocator.h>
#include <LibGC/Heap.h>
#include <LibWeb/DOM/Document.h>
#include <LibJS/Runtime/VM.h>
#include <LibWeb/HTML/EventLoop/Task.h>
#include <LibWeb/HTML/Scripting/Environments.h>
#include <LibWeb/HTML/Scripting/ExceptionReporter.h>
#include <LibWeb/SVG/SVGDecodedImageData.h>

namespace Web::HTML {

GC_DEFINE_ALLOCATOR(Task);

static IDAllocator& unique_task_source_allocator()
{
    // NB: Free what this thread kept when it exits.
#ifdef AK_COMPILER_CLANG
    AK_IGNORE_DIAGNOSTIC("-Wexit-time-destructors", static thread_local IDAllocator allocator { static_cast<int>(Task::Source::UniqueTaskSourceStart) })
#else
    static thread_local IDAllocator allocator { static_cast<int>(Task::Source::UniqueTaskSourceStart) };
#endif
    return allocator;
}

[[nodiscard]] static TaskID allocate_task_id()
{
    static thread_local u64 next_task_id = 1;
    return next_task_id++;
}

GC::Ref<Task> Task::create(Source source, GC::Ptr<DOM::Document const> document, GC::Ref<GC::Function<void()>> steps, Priority priority, GC::Ptr<GC::Function<void()>> discard_steps)
{
    return GC::Heap::the().allocate<Task>(source, document, move(steps), priority, discard_steps);
}

Task::Task(Source source, GC::Ptr<DOM::Document const> document, GC::Ref<GC::Function<void()>> steps, Priority priority, GC::Ptr<GC::Function<void()>> discard_steps)
    : m_id(allocate_task_id())
    , m_source(source)
    , m_priority(priority)
    , m_steps(steps)
    , m_discard_steps(discard_steps)
    , m_document(document)
{
}

Task::~Task() = default;

void Task::reuse_as_microtask(Badge<EventLoop>, GC::Ptr<DOM::Document const> document, GC::Ref<GC::Function<void()>> steps)
{
    VERIFY(!m_task_queue_node.is_in_list());
    m_id = allocate_task_id();
    m_source = Source::Microtask;
    m_priority = Priority::Normal;
    m_timer_nesting_level = 0;
    m_steps = steps;
    m_discard_steps = nullptr;
    m_document = document;
}

// Lets go of everything the task referenced, as it waits to be reused.
void Task::release_after_running(Badge<EventLoop>, GC::Ref<GC::Function<void()>> no_steps)
{
    m_steps = no_steps;
    m_discard_steps = nullptr;
    m_document = nullptr;
    m_promise_job_steps.clear();
}

void Task::set_promise_job_steps(Badge<EventLoop>, PromiseJobSteps steps)
{
    m_promise_job_steps = move(steps);
}

void Task::visit_edges(Visitor& visitor)
{
    Base::visit_edges(visitor);
    visitor.visit(m_steps);
    visitor.visit(m_discard_steps);
    visitor.visit(m_document);
    if (m_promise_job_steps.has_value()) {
        m_promise_job_steps->job.visit_edges(visitor);
        visitor.visit(m_promise_job_steps->job_settings);
        m_promise_job_steps->script_or_module.visit(
            [](Empty) {},
            [&](auto const& script_or_module) { visitor.visit(script_or_module); });
    }
}

// The steps of the microtask that HostEnqueuePromiseJob ( job, realm ) queues,
// https://html.spec.whatwg.org/multipage/webappapis.html#hostenqueuepromisejob
static void run_promise_job(Task::PromiseJobSteps const& steps)
{
    auto& vm = JS::VM::the();
    auto job_settings = steps.job_settings;

    // The dummy execution context has to be kept up here to keep it alive for the duration of the function.
    OwnPtr<JS::ExecutionContext> dummy_execution_context;

    if (job_settings) {
        // 1. If job settings is not null, then prepare to run script with job settings.
        prepare_to_run_script(*job_settings);

        // IMPLEMENTATION DEFINED: Additionally to preparing to run a script, we also prepare to run a callback here. This matches WebIDL's
        //                         invoke_callback() / call_user_object_operation() functions, and prevents a crash in host_make_job_callback()
        //                         when getting the incumbent settings object.
        prepare_to_run_callback(*job_settings);

        // IMPLEMENTATION DEFINED: The JS spec says we must take implementation defined steps to make the currently active script or module at the time of HostEnqueuePromiseJob being invoked
        //                         also be the active script or module of the job at the time of its invocation. Since the only active execution
        //                         context currently is the realm execution context of job settings, it is attached there.
        job_settings->realm_execution_context().set_script_or_module(steps.script_or_module);
    } else {
        // FIXME: We need to setup a dummy execution context in case a JS::NativeFunction is called when processing the job.
        //        This is because JS::NativeFunction::call excepts something to be on the execution context stack to be able to get the caller context to initialize the environment.
        //        Do note that the JS spec gives _no_ guarantee that the execution context stack has something on it if HostEnqueuePromiseJob was called with a null realm: https://tc39.es/ecma262/#job-preparedtoevaluatecode
        dummy_execution_context = JS::ExecutionContext::create(0, ReadonlySpan<JS::Value> {}, 0);
        dummy_execution_context->set_script_or_module(steps.script_or_module);
        vm.push_execution_context(*dummy_execution_context);
    }

    // 2. Let result be job().
    auto result = steps.job.run();

    // 3. If job settings is not null, then clean up after running script with job settings.
    if (job_settings) {
        // IMPLEMENTATION DEFINED: Disassociate the realm execution context from the script or module.
        job_settings->realm_execution_context().set_script_or_module(Empty {});

        // IMPLEMENTATION DEFINED: See comment above, we need to clean up the non-standard prepare_to_run_callback() call.
        clean_up_after_running_callback(*job_settings);

        clean_up_after_running_script(*job_settings);
    } else {
        // Pop off the dummy execution context. See the above FIXME block about why this is done.
        vm.pop_execution_context();
    }

    // 4. If result is an abrupt completion, then report the exception given by result.[[Value]].
    // NB: A job without settings has no global to report to.
    if (result.is_error() && job_settings)
        report_exception(result, job_settings->realm());
}

void Task::execute()
{
    auto scope_guard = SVG::ScopedSVGImageDocument::create_if_needed(m_document, SVG::ScopedSVGImageDocument::FrameRequests::RouteToCurrentImage);

    if (m_promise_job_steps.has_value()) {
        run_promise_job(*m_promise_job_steps);
        m_promise_job_steps.clear();
        return;
    }
    m_steps->function()();
}

void Task::discard()
{
    if (auto discard_steps = m_discard_steps) {
        m_discard_steps = nullptr;
        discard_steps->function()();
    }
}

// https://html.spec.whatwg.org/multipage/webappapis.html#concept-task-runnable
bool Task::is_runnable() const
{
    // A task is runnable if its document is either null or fully active.
    // AD-HOC: Decoded SVG documents are not generally active but are made active while executing their tasks.
    return !m_document || m_document->is_fully_active() || (m_document->is_decoded_svg() && !m_document->has_been_destroyed());
}

bool Task::is_permanently_unrunnable() const
{
    return m_document && m_document->has_been_destroyed();
}

DOM::Document const* Task::document() const
{
    return m_document.ptr();
}

UniqueTaskSource::UniqueTaskSource()
    : source(static_cast<Task::Source>(unique_task_source_allocator().allocate()))
{
}

UniqueTaskSource::~UniqueTaskSource()
{
    unique_task_source_allocator().deallocate(static_cast<int>(source));
}

NonnullRefPtr<ParallelQueue> ParallelQueue::create()
{
    return adopt_ref(*new (nothrow) ParallelQueue);
}

TaskID ParallelQueue::enqueue(GC::Ref<GC::Function<void()>> algorithm)
{
    auto& event_loop = HTML::current_event_loop();
    auto task = HTML::Task::create(m_task_source.source, nullptr, algorithm);
    event_loop.task_queue().add(task);
    return task->id();
}

}
