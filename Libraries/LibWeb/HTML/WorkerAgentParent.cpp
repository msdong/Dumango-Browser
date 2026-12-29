/*
 * Copyright (c) 2023, Andrew Kaster <akaster@serenityos.org>
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/Atomic.h>
#include <AK/Diagnostics.h>
#include <AK/HashMap.h>
#include <LibGC/Heap.h>
#include <LibJS/Runtime/AbstractOperations.h>
#include <LibJS/Runtime/PrimitiveString.h>
#include <LibWeb/Bindings/PrincipalHostDefined.h>
#include <LibWeb/Bindings/WrapperWorld.h>
#include <LibWeb/ContentSecurityPolicy/BlockingAlgorithms.h>
#include <LibWeb/ContentSecurityPolicy/Directives/Names.h>
#include <LibWeb/DOM/Document.h>
#include <LibWeb/DOM/Event.h>
#include <LibWeb/DOM/EventTarget.h>
#include <LibWeb/HTML/ErrorEvent.h>
#include <LibWeb/HTML/EventLoop/EventLoop.h>
#include <LibWeb/HTML/EventNames.h>
#include <LibWeb/HTML/MessagePort.h>
#include <LibWeb/HTML/PolicyContainers.h>
#include <LibWeb/HTML/Scripting/Environments.h>
#include <LibWeb/HTML/Scripting/ExceptionReporter.h>
#include <LibWeb/HTML/Scripting/TemporaryExecutionContext.h>
#include <LibWeb/HTML/Window.h>
#include <LibWeb/HTML/Worker.h>
#include <LibWeb/HTML/WorkerAgentParent.h>
#include <LibWeb/HTML/WorkerGlobalScope.h>
#include <LibWeb/HighResolutionTime/TimeOrigin.h>
#include <LibWeb/Page/Page.h>
#include <LibWeb/Platform/EventLoopPlugin.h>
#include <LibWeb/Platform/Timer.h>
#include <LibWeb/ServiceWorker/EventNames.h>
#include <LibWeb/ServiceWorker/FetchEventData.h>
#include <LibWeb/ServiceWorker/Job.h>
#include <LibWeb/ServiceWorker/NavigationPreloadManager.h>
#include <LibWeb/ServiceWorker/Registration.h>
#include <LibJS/Runtime/NativeFunction.h>

namespace Web::HTML {

GC_DEFINE_ALLOCATOR(WorkerAgentParent);

static HashMap<WorkerAgentOwnerToken, GC::Ref<WorkerAgentParent>>& worker_agent_parents()
{
    using Parents = HashMap<WorkerAgentOwnerToken, GC::Ref<WorkerAgentParent>>;
    // NB: Free what this thread kept when it exits.
#ifdef AK_COMPILER_CLANG
    AK_IGNORE_DIAGNOSTIC("-Wexit-time-destructors", static thread_local Parents map)
#else
    static thread_local Parents map;
#endif
    return map;
}

static void report_worker_exception(WindowOrWorkerGlobalScopeMixin& window_or_worker, ErrorEvent& error)
{
    auto& realm = relevant_realm(window_or_worker);
    auto wrapped_error = Bindings::wrap(Bindings::host_defined_wrapper_world(realm), realm, GC::Ref { error });
    ErrorInformation error_info {
        .message = error.message(),
        .filename = error.filename(),
        .error = wrapped_error,
        .lineno = error.lineno(),
        .colno = error.colno(),
    };
    report_an_exception(relevant_global_object(window_or_worker), wrapped_error, move(error_info), OmitError::Yes);
}

GC::Ref<WorkerAgentParent> WorkerAgentParent::create(URL::URL url, WorkerOptions const& options, bool extended_lifetime,
    GC::Ptr<MessagePort> outside_port, GC::Ref<EnvironmentSettingsObject> outside_settings,
    GC::Ref<DOM::EventTarget> worker_event_target, AgentType agent_type,
    Optional<ServiceWorker::ServiceWorkerScriptResource> service_worker_script,
    Optional<ServiceWorker::ServiceWorkerImportedScripts> service_worker_imported_scripts)
{
    auto agent = GC::Heap::the().allocate<WorkerAgentParent>(move(url), options, extended_lifetime, outside_port, outside_settings, worker_event_target, agent_type);
    // NB: A service worker runs the script its Update algorithm fetched, and the scripts it imported then, which its
    //     thread takes as it starts.
    if (agent_type == AgentType::ServiceWorker && service_worker_script.has_value())
        ServiceWorker::hand_over_service_worker_script_resource(agent->m_owner_token, service_worker_script.release_value());
    if (agent_type == AgentType::ServiceWorker && service_worker_imported_scripts.has_value())
        ServiceWorker::hand_over_service_worker_imported_scripts(agent->m_owner_token, service_worker_imported_scripts.release_value());
    agent->start();
    return agent;
}

WorkerAgentParent::WorkerAgentParent(URL::URL url, WorkerOptions const& options, bool extended_lifetime, GC::Ptr<MessagePort> outside_port,
    GC::Ref<EnvironmentSettingsObject> outside_settings, GC::Ref<DOM::EventTarget> worker_event_target,
    AgentType agent_type)
    : m_worker_options(options)
    , m_extended_lifetime(extended_lifetime)
    , m_agent_type(agent_type)
    , m_url(move(url))
    , m_owner_token(next_owner_token())
    , m_outside_port(outside_port)
    , m_outside_settings(outside_settings)
    , m_worker_event_target(worker_event_target)
{
}

void WorkerAgentParent::start()
{
    auto& realm = m_outside_settings->realm();
    m_outside_settings->add_owned_worker_agent(*this);

    m_message_port = MessagePort::create(realm);
    m_message_port->entangle_with(*m_outside_port);

    // NB: A dedicated worker always runs in the process of its owner, and the browser process picks that of a shared one.
    auto [data_holder, parked_end_token] = MUST(m_message_port->transfer_to_worker(realm,
        m_agent_type == AgentType::SharedWorker ? MessagePort::WorkerMayBeInOtherProcess::Yes : MessagePort::WorkerMayBeInOtherProcess::No));
    m_parked_end_token = parked_end_token;

    // FIXME: Specification says this supposed to happen in step 11 of onComplete handler defined in https://html.spec.whatwg.org/multipage/workers.html#run-a-worker
    //        but that would require introducing a new IPC message type to communicate this from the worker to its owner,
    //        so let's do it here for now.
    m_outside_port->enable();

    auto serialized_outside_settings = m_outside_settings->serialize();

    // A worker has no display connection of its own, so capture the spawning page's
    // rendering rate to let the worker pace its rendering updates to match.
    auto maximum_frames_per_second = [&]() -> double {
        auto& global = m_outside_settings->global_object();
        if (auto* window = window_from_global_object(global))
            return window->page().client().maximum_frames_per_second();
        if (auto* worker_global_scope = Bindings::worker_global_scope_from_global_object(global))
            return worker_global_scope->page()->client().maximum_frames_per_second();
        return 60.0;
    }();

    // 8. Let callerIsSecureContext be true if outside settings is a secure context; otherwise, false.
    // 9. Let outsideStorageKey be the result of running obtain a storage key for non-storage purposes
    //    given outsideSettings.
    // NB: The browser process obtains outsideStorageKey from outsideSettings, as it holds that environment too.
    WorkerAgentStartRequest request {
        .url = m_url,
        .agent_type = m_agent_type,
        .type = m_worker_options.type,
        .credentials = m_worker_options.credentials,
        .name = m_worker_options.name.to_utf8(),
        .extended_lifetime = m_extended_lifetime,
        .outside_port = move(data_holder),
        .outside_settings = serialized_outside_settings,
        .caller_is_secure_context = is_secure_context(*m_outside_settings),
        .maximum_frames_per_second = maximum_frames_per_second,
        .owner_token = m_owner_token,
    };

    worker_agent_parents().set(m_owner_token, *this);
    auto& page_client = Bindings::principal_host_defined_page(realm).client();

    // NB: A service worker runs like a dedicated worker of the document that registered it.
    if (m_agent_type == AgentType::DedicatedWorker || m_agent_type == AgentType::ServiceWorker) {
        m_dedicated_worker_thread_link = page_client.start_dedicated_worker(move(request));
        if (!m_dedicated_worker_thread_link) {
            dispatch_error_event();
            forget_agent();
        }
        return;
    }

    // NB: This blocking IPC call may launch another process.
    //    If spinning the event loop for this can cause other javascript to execute, we're in trouble.
    auto started_agent = page_client.start_worker_agent(move(request));
    m_agent_id = started_agent.agent_id;
    if (m_agent_id == 0) {
        dispatch_error_event();
        forget_agent();
        return;
    }

    // NB: This is before any script can use the port, so that it finds out right now whether its peer is in this process.
    if (!started_agent.is_hosted_in_this_process)
        give_up_on_parked_end();
}

void WorkerAgentParent::give_up_on_parked_end()
{
    MessagePort::give_up_on_parked_end(exchange(m_parked_end_token, 0));
}

void WorkerAgentParent::did_fail_loading_worker_script(WorkerAgentOwnerToken owner_token)
{
    auto parent = worker_agent_parents().find(owner_token);
    if (parent == worker_agent_parents().end())
        return;
    auto agent_parent = parent->value;
    agent_parent->dispatch_error_event();
    agent_parent->forget_agent();
}

void WorkerAgentParent::did_run_service_worker_script(WorkerAgentOwnerToken owner_token, bool completed_normally)
{
    auto parent = worker_agent_parents().find(owner_token);
    if (parent == worker_agent_parents().end())
        return;
    auto agent_parent = parent->value;
    agent_parent->settle_service_worker_script_status(completed_normally);
}

void WorkerAgentParent::did_import_service_worker_script(WorkerAgentOwnerToken owner_token, ServiceWorker::ServiceWorkerScriptResource resource)
{
    auto parent = worker_agent_parents().find(owner_token);
    if (parent == worker_agent_parents().end())
        return;
    ServiceWorker::record_imported_script(*parent->value, move(resource));
}

void WorkerAgentParent::when_service_worker_script_ran(Function<void(bool completed_normally)> on_ran)
{
    if (m_service_worker_script_status.has_value()) {
        on_ran(*m_service_worker_script_status);
        return;
    }
    if (!m_dedicated_worker_thread_link) {
        on_ran(false);
        return;
    }
    m_service_worker_script_waiters.append(move(on_ran));
}

void WorkerAgentParent::settle_service_worker_script_status(bool completed_normally)
{
    if (m_service_worker_script_status.has_value())
        return;
    m_service_worker_script_status = completed_normally;
    for (auto& waiter : exchange(m_service_worker_script_waiters, {}))
        waiter(completed_normally);
}

void WorkerAgentParent::did_report_worker_exception(WorkerAgentOwnerToken owner_token, Utf16String message, Utf16String filename, u32 lineno, u32 colno)
{
    auto parent = worker_agent_parents().find(owner_token);
    if (parent == worker_agent_parents().end())
        return;
    parent->value->dispatch_worker_exception(move(message), move(filename), lineno, colno);
}

void WorkerAgentParent::did_report_content_security_policy_violation(WorkerAgentOwnerToken owner_token, u64 policy_index, String effective_directive, URL::URL resource)
{
    auto parent = worker_agent_parents().find(owner_token);
    if (parent == worker_agent_parents().end())
        return;
    parent->value->report_content_security_policy_violation(policy_index, move(effective_directive), move(resource));
}

void WorkerAgentParent::did_close_worker(WorkerAgentOwnerToken owner_token)
{
    auto parent = worker_agent_parents().find(owner_token);
    if (parent == worker_agent_parents().end())
        return;
    parent->value->forget_agent();
}

void WorkerAgentParent::did_request_service_worker_notification(WorkerAgentOwnerToken owner_token, ServiceWorker::ServiceWorkerNotificationRequest request)
{
    auto parent = worker_agent_parents().find(owner_token);
    if (parent == worker_agent_parents().end())
        return;
    // NB: The client's window shows the notification as one of its own, which checks the permission of its origin, as
    //     the browser does again; a worker started by another kind of client has none to show it.
    auto& global = parent->value->m_outside_settings->global_object();
    auto* window = window_from_global_object(global);
    if (!window)
        return;
    auto& realm = parent->value->m_outside_settings->realm();
    auto& vm = realm.vm();
    TemporaryExecutionContext context { realm, TemporaryExecutionContext::CallbacksEnabled::Yes };
    auto constructor = global.get(JS::PropertyKey { "Notification"_utf16_fly_string });
    if (constructor.is_error() || !constructor.value().is_function())
        return;
    auto options = JS::Object::create(realm, realm.intrinsics().object_prototype());
    auto set = [&](StringView name, JS::Value value) {
        MUST(options->create_data_property_or_throw(JS::PropertyKey { Utf16FlyString::from_utf8_without_validation(name.bytes()) }, value));
    };
    set("body"sv, JS::PrimitiveString::create(vm, move(request.body)));
    if (!request.tag.is_empty())
        set("tag"sv, JS::PrimitiveString::create(vm, move(request.tag)));
    if (!request.lang.is_empty())
        set("lang"sv, JS::PrimitiveString::create(vm, move(request.lang)));
    if (request.dir == u"ltr"sv || request.dir == u"rtl"sv)
        set("dir"sv, JS::PrimitiveString::create(vm, move(request.dir)));
    if (request.icon.has_value())
        set("icon"sv, JS::PrimitiveString::create(vm, Utf16String::from_utf8(request.icon->serialize())));
    set("silent"sv, JS::Value(request.silent));
    set("requireInteraction"sv, JS::Value(request.require_interaction));
    set("renotify"sv, JS::Value(request.renotify && !request.tag.is_empty()));
    auto& notification_constructor = const_cast<JS::FunctionObject&>(constructor.value().as_function());
    parent->value->m_last_notification_for_testing = request;
    auto title = request.title;
    auto notification = JS::construct(vm, notification_constructor, JS::PrimitiveString::create(vm, move(title)), options);
    if (notification.is_error())
        return;

    // https://notifications.spec.whatwg.org/#activating-a-notification: a click on a service worker's notification is
    // the worker's to handle, with a notificationclick event, rather than the window's.
    auto listener = JS::NativeFunction::create(
        realm, GC::create_function(GC::Heap::the(), GC::captures(owner_token, move(request)), [](auto& owner_token, auto& request, JS::VM& vm) -> JS::ThrowCompletionOr<JS::Value> {
            auto event = vm.argument(0);
            if (event.is_object()) {
                auto prevent_default = TRY(event.as_object().get(JS::PropertyKey { "preventDefault"_utf16_fly_string }));
                if (prevent_default.is_function())
                    TRY(JS::call(vm, prevent_default.as_function(), event));
            }
            auto parent = worker_agent_parents().find(owner_token);
            if (parent != worker_agent_parents().end())
                parent->value->notification_clicked(request);
            return JS::js_undefined();
        }),
        1, Utf16FlyString {}, &realm);
    auto add_event_listener = notification.value()->get(JS::PropertyKey { "addEventListener"_utf16_fly_string });
    if (!add_event_listener.is_error() && add_event_listener.value().is_function())
        (void)JS::call(vm, const_cast<JS::FunctionObject&>(add_event_listener.value().as_function()), JS::Value { notification.value() }, JS::Value { JS::PrimitiveString::create(vm, "click"_utf16) }, JS::Value { listener });
}

void WorkerAgentParent::click_last_service_worker_notification_for_testing(Window const& window)
{
    for (auto& [token, parent] : worker_agent_parents()) {
        if (window_from_global_object(parent->m_outside_settings->global_object()) != &window || !parent->m_last_notification_for_testing.has_value())
            continue;
        parent->notification_clicked(*parent->m_last_notification_for_testing);
        return;
    }
}

void WorkerAgentParent::notification_clicked(ServiceWorker::ServiceWorkerNotificationRequest request)
{
    // NB: A worker that opens no window gets the default of a click: its client is brought into focus, or its website
    //     opened, by the browser.
    m_opened_window_for_notification_click = false;
    auto fall_back = [parent = GC::Weak<WorkerAgentParent> { *this }](bool) {
        if (!parent || parent->m_opened_window_for_notification_click)
            return;
        if (auto* window = window_from_global_object(parent->m_outside_settings->global_object()))
            window->page().client().page_did_request_notification_click_fallback();
    };
    dispatch_service_worker_event(ServiceWorker::EventNames::notificationclick, move(fall_back), ServiceWorker::ServiceWorkerEventData { .push_data = {}, .clicked_notification = move(request), .message = {} });
}

void WorkerAgentParent::did_request_service_worker_open_window(WorkerAgentOwnerToken owner_token, URL::URL url)
{
    auto parent = worker_agent_parents().find(owner_token);
    if (parent == worker_agent_parents().end())
        return;
    parent->value->m_opened_window_for_notification_click = true;
    // NB: The browser opens it only for a page whose notification was just clicked.
    if (auto* window = window_from_global_object(parent->value->m_outside_settings->global_object()))
        window->page().client().page_did_request_open_window_from_service_worker(url);
}

void WorkerAgentParent::did_worker_agent_die(WorkerAgentOwnerToken owner_token)
{
    auto parent = worker_agent_parents().find(owner_token);
    if (parent == worker_agent_parents().end())
        return;
    auto agent_parent = parent->value;
    agent_parent->dispatch_error_event();
    agent_parent->forget_agent();
}

void WorkerAgentParent::terminate()
{
    // NB: A registration this worker unregistered is cleared as the worker ends.
    ServiceWorker::clear_registration_unregistered_by(*this);

    // NB: What the worker still had to answer is answered now: a fetch goes to the network, and an event fails, so that
    //     nothing waits for a worker that is gone, as when a new worker of the site takes over from this one.
    //     A worker that had not run its script yet failed to start.
    if (!m_service_worker_script_status.has_value())
        m_service_worker_script_status = false;
    if (!m_pending_service_worker_events.is_empty() || !m_pending_service_worker_fetches.is_empty() || !m_service_worker_script_waiters.is_empty()) {
        struct Unanswered {
            GC_HOLDS_NO_CELL_EDGES;
            HashMap<u64, Function<void(bool)>> events;
            HashMap<u64, Function<void(ServiceWorker::ServiceWorkerFetchOutcome)>> fetches;
            Vector<Function<void(bool)>> script_waiters;
        };
        Unanswered unanswered { exchange(m_pending_service_worker_events, {}), exchange(m_pending_service_worker_fetches, {}), exchange(m_service_worker_script_waiters, {}) };
        Platform::EventLoopPlugin::the().deferred_invoke(GC::create_function(GC::Heap::the(), GC::captures(move(unanswered)), [](auto& unanswered) {
            for (auto& waiter : unanswered.script_waiters)
                waiter(false);
            for (auto& entry : unanswered.events)
                entry.value(false);
            for (auto& entry : unanswered.fetches)
                entry.value({});
        }));
    }

    if (auto dedicated_worker_thread_link = m_dedicated_worker_thread_link) {
        forget_agent();
        dedicated_worker_thread_link->terminate();
        return;
    }

    if (m_agent_id == 0)
        return;

    auto agent_id = m_agent_id;
    forget_agent();
    Bindings::principal_host_defined_page(m_outside_settings->realm()).client().close_worker_agent(agent_id, m_owner_token);
}

// NB: Nothing else holds on to an agent whose client went away, so these do while their grace period runs. Each thread
//     keeps its own list, as the roots belong to that thread's heap: a worker thread that registered a service worker
//     must not leave its roots in a list of the main thread, nor touch that list from its own thread.
static Vector<GC::Root<WorkerAgentParent>>& agents_in_grace_period()
{
    using Agents = Vector<GC::Root<WorkerAgentParent>>;
#ifdef AK_COMPILER_CLANG
    AK_IGNORE_DIAGNOSTIC("-Wexit-time-destructors", static thread_local Agents agents)
#else
    static thread_local Agents agents;
#endif
    return agents;
}

void WorkerAgentParent::terminate_all_agents_in_grace_period()
{
    // NB: Ending one may queue more work, but no new agent enters the list while this thread shuts down.
    while (!agents_in_grace_period().is_empty()) {
        auto ending = exchange(agents_in_grace_period(), {});
        for (auto& agent : ending) {
            if (auto timer = agent->m_grace_period_timer) {
                timer->stop();
                agent->m_grace_period_timer = nullptr;
            }
            agent->terminate();
        }
    }
}

void WorkerAgentParent::terminate_agents_in_grace_period_of(URL::Origin const& origin)
{
    Vector<GC::Root<WorkerAgentParent>> ending;
    agents_in_grace_period().remove_all_matching([&](auto& agent) {
        if (!agent->m_outside_settings->origin().is_same_origin(origin))
            return false;
        ending.append(agent);
        return true;
    });
    for (auto& agent : ending) {
        if (auto timer = agent->m_grace_period_timer) {
            timer->stop();
            agent->m_grace_period_timer = nullptr;
        }
        agent->terminate();
    }
}

void WorkerAgentParent::terminate_after_grace_period()
{
    // NB: Long enough for a worker to write what it fetched, as Cache Storage keeps changes after half a second.
    static constexpr auto grace_period = AK::Duration::from_seconds(10);
    if (!is_running() || m_grace_period_timer)
        return;
    m_outside_settings->remove_owned_worker_agent(*this);
    agents_in_grace_period().append(GC::Root { *this });
    m_grace_period_timer = Platform::Timer::create_single_shot(GC::Heap::the(), grace_period, GC::create_function(GC::Heap::the(), GC::captures(GC::Ref { *this }), [](auto& self) {
        self->m_grace_period_timer = nullptr;
        self->terminate();
        agents_in_grace_period().remove_all_matching([&](auto& agent) { return agent.ptr() == self.ptr(); });
    }));
    m_grace_period_timer->start();
}

bool WorkerAgentParent::adopt_service_worker(EnvironmentSettingsObject& client, DOM::EventTarget& worker_event_target, MessagePort& outside_port)
{
    // NB: Only a worker that ran its script has its port set up, and only one in the process of the page of the client.
    if (m_agent_type != AgentType::ServiceWorker || !m_dedicated_worker_thread_link || m_service_worker_script_status != true)
        return false;
    if (&Bindings::principal_host_defined_page(m_outside_settings->realm()) != &Bindings::principal_host_defined_page(client.realm()))
        return false;

    auto& realm = client.realm();
    auto message_port = MessagePort::create(realm);
    message_port->entangle_with(outside_port);
    auto transferred = message_port->transfer_to_worker(realm, MessagePort::WorkerMayBeInOtherProcess::No);
    if (transferred.is_error())
        return false;

    if (auto timer = exchange(m_grace_period_timer, nullptr))
        timer->stop();
    agents_in_grace_period().remove_all_matching([&](auto& agent) { return agent.ptr() == this; });
    m_outside_settings->remove_owned_worker_agent(*this);
    give_up_on_parked_end();
    if (m_outside_port)
        m_outside_port->close();

    m_outside_settings = client;
    client.add_owned_worker_agent(*this);
    m_worker_event_target = worker_event_target;
    m_outside_port = outside_port;
    m_message_port = message_port;
    auto [data_holder, parked_end_token] = transferred.release_value();
    m_parked_end_token = parked_end_token;
    outside_port.enable();
    m_dedicated_worker_thread_link->replace_service_worker_port(move(data_holder), Utf16String::from_utf8(client.id.to_string()), client.creation_url.serialize());
    return true;
}

void WorkerAgentParent::forget_agent()
{
    ServiceWorker::clear_registration_unregistered_by(*this);
    m_agent_id = 0;
    m_dedicated_worker_thread_link = nullptr;
    (void)ServiceWorker::take_service_worker_script_resource(m_owner_token);
    (void)ServiceWorker::take_service_worker_imported_scripts(m_owner_token);
    give_up_on_parked_end();
    worker_agent_parents().remove(m_owner_token);
    m_outside_settings->remove_owned_worker_agent(*this);
}

void WorkerAgentParent::dispatch_service_worker_event(Utf16FlyString type, Function<void(bool succeeded)> on_done, Optional<ServiceWorker::ServiceWorkerEventData> event_data)
{
    if (!m_dedicated_worker_thread_link) {
        on_done(false);
        return;
    }
    // NB: An event the worker never answers, as it died, fails when the worker does.
    auto id = m_next_service_worker_event_id++;
    m_pending_service_worker_events.set(id, move(on_done));
    watch_service_worker_task(id);
    // NB: The worker's thread frees this callback if it never answers, so it must not hold a pointer into this heap, not
    //     even a weak one, whose reference count only this thread may change.
    m_dedicated_worker_thread_link->dispatch_service_worker_event(move(type), [owner_token = m_owner_token, id](bool succeeded) {
        auto parent = worker_agent_parents().find(owner_token);
        if (parent == worker_agent_parents().end())
            return;
        if (auto on_done = parent->value->m_pending_service_worker_events.take(id); on_done.has_value())
            (*on_done)(succeeded);
    },
        move(event_data));
}

void WorkerAgentParent::dispatch_service_worker_fetch(ServiceWorker::ServiceWorkerFetchRequest request, Function<void(ServiceWorker::ServiceWorkerFetchOutcome)> on_done)
{
    if (!m_dedicated_worker_thread_link) {
        on_done({});
        return;
    }
    // NB: A fetch the worker never answers, as it died, goes to the network when the worker does.
    auto id = m_next_service_worker_event_id++;
    m_pending_service_worker_fetches.set(id, move(on_done));
    watch_service_worker_task(id);
    // NB: As above, this callback holds nothing of this heap.
    m_dedicated_worker_thread_link->dispatch_service_worker_fetch(move(request), [owner_token = m_owner_token, id](ServiceWorker::ServiceWorkerFetchOutcome outcome) {
        auto parent = worker_agent_parents().find(owner_token);
        if (parent == worker_agent_parents().end())
            return;
        if (auto on_done = parent->value->m_pending_service_worker_fetches.take(id); on_done.has_value())
            (*on_done)(move(outcome));
    });
}

// A fetch the worker has not answered after two minutes, or an event after five, as Chrome and Firefox allow about as
// long, means the worker hangs, such as in an endless loop or on a promise that never settles.
static constexpr auto service_worker_fetch_timeout = AK::Duration::from_seconds(120);
static constexpr auto service_worker_event_timeout = AK::Duration::from_seconds(300);
static constexpr auto service_worker_watchdog_interval = AK::Duration::from_seconds(10);

void WorkerAgentParent::watch_service_worker_task(u64 id)
{
    m_service_worker_task_start_times.set(id, MonotonicTime::now_coarse());
    if (!m_service_worker_watchdog) {
        m_service_worker_watchdog = Platform::Timer::create_single_shot(GC::Heap::the(), service_worker_watchdog_interval, GC::create_function(GC::Heap::the(), GC::captures(GC::Ref { *this }), [](auto& self) {
            self->check_hanging_service_worker();
        }));
    }
    if (!m_service_worker_watchdog->is_active())
        m_service_worker_watchdog->start();
}

void WorkerAgentParent::check_hanging_service_worker()
{
    auto now = MonotonicTime::now_coarse();
    bool hangs = false;
    m_service_worker_task_start_times.remove_all_matching([&](u64 id, MonotonicTime started) {
        auto is_fetch = m_pending_service_worker_fetches.contains(id);
        if (!is_fetch && !m_pending_service_worker_events.contains(id))
            return true;
        if (now - started > (is_fetch ? service_worker_fetch_timeout : service_worker_event_timeout))
            hangs = true;
        return false;
    });
    if (hangs && m_dedicated_worker_thread_link) {
        dbgln("Service worker {} did not answer in time and is ended", m_url);
        m_service_worker_task_start_times.clear();
        terminate();
        return;
    }
    if (!m_service_worker_task_start_times.is_empty())
        m_service_worker_watchdog->start();
}

void WorkerAgentParent::deliver_navigation_preload_response(u64 navigation_preload_id, ServiceWorker::ServiceWorkerFetchResponse response)
{
    if (m_dedicated_worker_thread_link)
        m_dedicated_worker_thread_link->deliver_navigation_preload_response(navigation_preload_id, move(response));
}

void WorkerAgentParent::did_request_service_worker_navigation_preload(WorkerAgentOwnerToken owner_token, u64 request_id, ServiceWorker::ServiceWorkerNavigationPreloadCommand command)
{
    auto parent = worker_agent_parents().find(owner_token);
    if (parent == worker_agent_parents().end())
        return;
    auto& agent_parent = *parent->value;
    if (!agent_parent.m_dedicated_worker_thread_link)
        return;
    // NB: The worker reaches only the registration it runs for, which this thread holds.
    ServiceWorker::ServiceWorkerNavigationPreloadAnswer answer;
    if (auto* registration = ServiceWorker::Registration::for_agent(agent_parent))
        answer = ServiceWorker::NavigationPreloadManager::run_command(*registration, command);
    agent_parent.m_dedicated_worker_thread_link->answer_navigation_preload(request_id, move(answer));
}

void WorkerAgentParent::did_request_service_worker_clients_command(WorkerAgentOwnerToken owner_token, u64 request_id, ServiceWorker::ServiceWorkerClientsCommand command)
{
    auto parent = worker_agent_parents().find(owner_token);
    if (parent == worker_agent_parents().end())
        return;
    auto& agent_parent = *parent->value;
    if (!agent_parent.m_dedicated_worker_thread_link)
        return;
    auto answer_later = [&] {
        return GC::create_function(GC::Heap::the(), GC::captures(owner_token, request_id), [](auto owner_token, auto request_id, ServiceWorker::ServiceWorkerClientsAnswer answer) {
            auto parent = worker_agent_parents().find(owner_token);
            if (parent == worker_agent_parents().end() || !parent->value->m_dedicated_worker_thread_link)
                return;
            parent->value->m_dedicated_worker_thread_link->answer_clients_command(request_id, move(answer));
        });
    };
    if (command.operation == ServiceWorker::ServiceWorkerClientsCommand::Operation::Update || command.operation == ServiceWorker::ServiceWorkerClientsCommand::Operation::Unregister) {
        ServiceWorker::run_registration_command(agent_parent, command, answer_later());
        return;
    }
    if (command.operation == ServiceWorker::ServiceWorkerClientsCommand::Operation::Navigate) {
        ServiceWorker::run_navigate_command(agent_parent, command, answer_later());
        return;
    }
    auto answer = ServiceWorker::run_clients_command(agent_parent, command);
    agent_parent.m_dedicated_worker_thread_link->answer_clients_command(request_id, move(answer));
}

void WorkerAgentParent::dispatch_error_event()
{
    if (auto on_failure = move(m_on_failure))
        on_failure();
    settle_service_worker_script_status(false);
    for (auto& entry : exchange(m_pending_service_worker_events, {}))
        entry.value(false);
    for (auto& entry : exchange(m_pending_service_worker_fetches, {}))
        entry.value({});

    // See: https://html.spec.whatwg.org/multipage/workers.html#worker-processing-model, onComplete handler for fetching script.
    // 1. Queue a global task on the DOM manipulation task source given worker's relevant global object to fire an event named error at worker.
    auto outside_global_object = GC::Ref { m_outside_settings->global_object() };
    auto event_target = GC::Ref { *m_worker_event_target };
    queue_global_task(Task::Source::DOMManipulation, *outside_global_object,
        GC::create_function(GC::Heap::the(), GC::captures(event_target, outside_global_object), [](auto& event_target, auto& outside_global_object) {
            event_target->dispatch_event(DOM::Event::create(
                EventNames::error,
                HighResolutionTime::current_high_resolution_time(*outside_global_object)));
        }));
}

void WorkerAgentParent::dispatch_worker_exception(Utf16String message, Utf16String filename, u32 lineno, u32 colno)
{
    // https://html.spec.whatwg.org/multipage/webappapis.html#report-an-exception
    // 7.2: If global implements DedicatedWorkerGlobalScope, queue a global task on the DOM manipulation task source with the global's associated Worker's relevant global object to run these steps:
    queue_global_task(Task::Source::DOMManipulation, m_outside_settings->global_object(), GC::create_function(GC::Heap::the(), GC::captures(*this, move(message), move(filename), lineno, colno), [](WorkerAgentParent& self, Utf16String& message, Utf16String& filename, u32 lineno, u32 colno) {
        auto& realm = self.m_outside_settings->realm();

        // 2. Set notHandled to the result of firing an event named error at workerObject, using ErrorEvent, with the
        //    cancelable attribute initialized to true, and additional attributes initialized according to errorInfo.
        ErrorEventInit event_init {};
        event_init.cancelable = true;
        event_init.message = message;
        event_init.filename = filename;
        event_init.lineno = lineno;
        event_init.colno = colno;
        event_init.error = JS::js_null();
        auto error = ErrorEvent::create(EventNames::error, event_init, HighResolutionTime::current_high_resolution_time(realm.global_object()));
        bool not_handled = self.m_worker_event_target->dispatch_event(error);

        // 3. If notHandled is true, then report exception for workerObject's relevant global object with omitError set to true.
        if (not_handled) {
            auto* window_or_worker = window_or_worker_global_scope_from_global_object(self.m_outside_settings->global_object());
            VERIFY(window_or_worker);
            report_worker_exception(*window_or_worker, error);
        }
    }));
}

// NB: The worker fetches its script with outside settings as the request's client, from a snapshot of it on the
//     worker's thread. The violations of its policies are reported here, where outside settings' global object is.
void WorkerAgentParent::report_content_security_policy_violation(u64 policy_index, String effective_directive, URL::URL resource)
{
    // NB: A worker's script requests can violate only worker-src, and a module worker's json and text imports
    //     connect-src.
    auto directive = Utf16FlyString::from_utf8(effective_directive);
    if (directive != ContentSecurityPolicy::Directives::Names::WorkerSrc && directive != ContentSecurityPolicy::Directives::Names::ConnectSrc)
        return;
    ContentSecurityPolicy::report_a_violation_found_in_another_process(*m_outside_settings, policy_index, directive, move(resource));
}

WorkerAgentOwnerToken WorkerAgentParent::next_owner_token()
{
    // NB: The client of the owner tells workers apart by their tokens, so these stay unique across the agents of a process.
    static Atomic<WorkerAgentOwnerToken, AK::MemoryOrder::memory_order_relaxed> s_next_owner_token = 0;
    return s_next_owner_token.fetch_add(1) + 1;
}

void WorkerAgentParent::finalize()
{
    Base::finalize();

    worker_agent_parents().remove(m_owner_token);

    if (!heap().is_collecting_everything())
        VERIFY(m_agent_id == 0 && !m_dedicated_worker_thread_link);
}

void WorkerAgentParent::visit_edges(Cell::Visitor& visitor)
{
    Base::visit_edges(visitor);
    visitor.visit(m_message_port);
    visitor.visit(m_outside_port);
    visitor.visit(m_outside_settings);
    visitor.visit(m_grace_period_timer);
    visitor.visit(m_service_worker_watchdog);
    visitor.visit(m_worker_event_target);
}

void WorkerAgentParent::rtc_transform_init(u64 transform_id, SerializedTransferRecord options_record)
{
    if (!m_dedicated_worker_thread_link)
        return;
    options_record.serialized.same_agent_side_table = nullptr;
    m_dedicated_worker_thread_link->rtc_transform_init(transform_id, move(options_record));
}

void WorkerAgentParent::rtc_transform_teardown(u64 transform_id)
{
    m_transform_frame_callbacks.remove(transform_id);
    if (!m_dedicated_worker_thread_link)
        return;
    m_dedicated_worker_thread_link->rtc_transform_teardown(transform_id);
}

void WorkerAgentParent::rtc_transform_encoded_audio_frame(u64 transform_id, ByteBuffer payload, u32 ssrc, u8 payload_type, u32 rtp_timestamp, u16 sequence_number)
{
    if (!m_dedicated_worker_thread_link)
        return;
    m_dedicated_worker_thread_link->rtc_transform_encoded_audio_frame(transform_id, move(payload), ssrc, payload_type, rtp_timestamp, sequence_number);
}

void WorkerAgentParent::register_transform_frame_callback(u64 transform_id, TransformFrameWrittenCallback callback)
{
    m_transform_frame_callbacks.set(transform_id, move(callback));
}

void WorkerAgentParent::did_write_rtc_transform_encoded_audio_frame(WorkerAgentOwnerToken owner_token, u64 transform_id, ByteBuffer payload, u32 ssrc, u8 payload_type, u32 rtp_timestamp, u16 sequence_number)
{
    auto parent = worker_agent_parents().find(owner_token);
    if (parent == worker_agent_parents().end())
        return;
    if (auto it = parent->value->m_transform_frame_callbacks.find(transform_id); it != parent->value->m_transform_frame_callbacks.end())
        it->value(move(payload), ssrc, payload_type, rtp_timestamp, sequence_number);
}

}
