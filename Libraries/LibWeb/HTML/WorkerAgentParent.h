/*
 * Copyright (c) 2023, Andrew Kaster <akaster@serenityos.org>
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/HashMap.h>
#include <AK/Utf16String.h>
#include <LibURL/URL.h>
#include <LibWeb/Bindings/Worker.h>
#include <LibWeb/Forward.h>
#include <LibWeb/HTML/DedicatedWorkerThreadLink.h>
#include <LibWebCommon/HTML/WorkerAgentTypes.h>

namespace Web::HTML {

using WorkerOptions = Bindings::WorkerOptions;

// FIXME: Figure out a better naming convention for this type of parent/child process pattern.
class WorkerAgentParent : public JS::Cell {
    GC_CELL(WorkerAgentParent, JS::Cell);
    GC_DECLARE_ALLOCATOR(WorkerAgentParent);

public:
    static GC::Ref<WorkerAgentParent> create(URL::URL, WorkerOptions const&, bool extended_lifetime,
        GC::Ptr<MessagePort> outside_port, GC::Ref<EnvironmentSettingsObject> outside_settings,
        GC::Ref<DOM::EventTarget> worker_event_target, AgentType,
        Optional<ServiceWorker::ServiceWorkerScriptResource> service_worker_script = {},
        Optional<ServiceWorker::ServiceWorkerImportedScripts> service_worker_imported_scripts = {});

    static WEB_API void did_fail_loading_worker_script(WorkerAgentOwnerToken);
    static WEB_API void did_report_worker_exception(WorkerAgentOwnerToken, Utf16String message, Utf16String filename, u32 lineno, u32 colno);
    static WEB_API void did_report_content_security_policy_violation(WorkerAgentOwnerToken, u64 policy_index, String effective_directive, URL::URL resource);
    static WEB_API void did_close_worker(WorkerAgentOwnerToken);
    static WEB_API void did_worker_agent_die(WorkerAgentOwnerToken);
    // Shows a notification of the service worker this parent runs, as its client shows one of its own.
    static WEB_API void did_request_service_worker_notification(WorkerAgentOwnerToken, ServiceWorker::ServiceWorkerNotificationRequest);
    // Opens a window for the service worker while it handles a click on one of its notifications.
    static WEB_API void did_request_service_worker_open_window(WorkerAgentOwnerToken, URL::URL);
    // Runs a command of the service worker's NavigationPreloadManager on the registration the worker runs for.
    static WEB_API void did_request_service_worker_navigation_preload(WorkerAgentOwnerToken, u64 request_id, ServiceWorker::ServiceWorkerNavigationPreloadCommand);
    // https://w3c.github.io/ServiceWorker/#run-service-worker-algorithm (steps 8.7 and 10-12): the service worker's
    // script was evaluated, and whether that evaluation completed normally.
    // Runs a command of the service worker's Clients object for the clients of this thread.
    static WEB_API void did_request_service_worker_clients_command(WorkerAgentOwnerToken, u64 request_id, ServiceWorker::ServiceWorkerClientsCommand);
    static WEB_API void did_run_service_worker_script(WorkerAgentOwnerToken, bool completed_normally);
    // The service worker imported a script while it was installed, which its script resource map keeps.
    static WEB_API void did_import_service_worker_script(WorkerAgentOwnerToken, ServiceWorker::ServiceWorkerScriptResource);
    // Acts as a click on the notification a service worker run by the window showed last.
    static WEB_API void click_last_service_worker_notification_for_testing(Window const&);
    static WEB_API void did_write_rtc_transform_encoded_audio_frame(WorkerAgentOwnerToken, u64 transform_id, ByteBuffer payload, u32 ssrc, u8 payload_type, u32 rtp_timestamp, u16 sequence_number);

    void terminate();
    // A service worker whose client goes away may still be at work for it, such as writing a response it fetched to its
    // cache. It ends after a while instead of at once.
    void terminate_after_grace_period();
    // Ends the agents of the origin whose grace period runs, as the data of their site was deleted.
    static void terminate_agents_in_grace_period_of(URL::Origin const&);
    // Ends every agent of this thread whose grace period runs, before the thread's heap goes away.
    static WEB_API void terminate_all_agents_in_grace_period();
    AgentType agent_type() const { return m_agent_type; }
    EnvironmentSettingsObject& outside_settings() const { return m_outside_settings; }

    // A service worker's lifecycle events, and what happens when it fails to start or dies.
    void dispatch_service_worker_event(Utf16FlyString type, Function<void(bool succeeded)> on_done, Optional<ServiceWorker::ServiceWorkerEventData> event_data = {});
    void set_on_failure(Function<void()> on_failure) { m_on_failure = move(on_failure); }
    // Runs on_ran once the service worker's script was evaluated: with true if that completed normally, and with false if
    // it threw, or the script could not be fetched or parsed, or the worker ended before it ran its script.
    void when_service_worker_script_ran(Function<void(bool completed_normally)> on_ran);
    bool is_running() const { return m_dedicated_worker_thread_link; }
    void dispatch_service_worker_fetch(ServiceWorker::ServiceWorkerFetchRequest, Function<void(ServiceWorker::ServiceWorkerFetchOutcome)> on_done);
    void deliver_navigation_preload_response(u64 navigation_preload_id, ServiceWorker::ServiceWorkerFetchResponse);
    // A service worker whose client went away is taken over by the next client of the same page that needs it, with
    // the ServiceWorker object of that client and a new port to it, instead of being started again.
    bool adopt_service_worker(EnvironmentSettingsObject& client, DOM::EventTarget& worker_event_target, MessagePort& outside_port);

protected:
    virtual void visit_edges(Cell::Visitor&) override;
    virtual void finalize() override;

public:
    void rtc_transform_init(u64 transform_id, SerializedTransferRecord options_record);
    void rtc_transform_teardown(u64 transform_id);
    void rtc_transform_encoded_audio_frame(u64 transform_id, ByteBuffer payload, u32 ssrc, u8 payload_type, u32 rtp_timestamp, u16 sequence_number);

    using TransformFrameWrittenCallback = AK::Function<void(ByteBuffer payload, u32 ssrc, u8 payload_type, u32 rtp_timestamp, u16 sequence_number)>;
    void register_transform_frame_callback(u64 transform_id, TransformFrameWrittenCallback callback);

private:
    WorkerAgentParent(URL::URL, WorkerOptions const&, bool extended_lifetime, GC::Ptr<MessagePort> outside_port,
        GC::Ref<EnvironmentSettingsObject> outside_settings, GC::Ref<DOM::EventTarget> worker_event_target,
        AgentType);

    void start();
    void forget_agent();
    void give_up_on_parked_end();
    void dispatch_error_event();
    void dispatch_worker_exception(Utf16String message, Utf16String filename, u32 lineno, u32 colno);
    void report_content_security_policy_violation(u64 policy_index, String effective_directive, URL::URL resource);

    static WorkerAgentOwnerToken next_owner_token();

    WorkerOptions m_worker_options;
    bool m_extended_lifetime { false };
    AgentType m_agent_type { AgentType::DedicatedWorker };
    URL::URL m_url;
    WorkerAgentId m_agent_id { 0 };
    RefPtr<DedicatedWorkerThreadLink> m_dedicated_worker_thread_link;
    WorkerAgentOwnerToken m_owner_token { 0 };
    u64 m_parked_end_token { 0 };

    GC::Ptr<MessagePort> m_message_port;
    GC::Ptr<MessagePort> m_outside_port;
    GC::Ref<EnvironmentSettingsObject> m_outside_settings;
    GC::Ref<DOM::EventTarget> m_worker_event_target;

    HashMap<u64, TransformFrameWrittenCallback> m_transform_frame_callbacks;
    Function<void()> m_on_failure;
    HashMap<u64, Function<void(bool)>> m_pending_service_worker_events;
    void settle_service_worker_script_status(bool completed_normally);
    Optional<bool> m_service_worker_script_status;
    Vector<Function<void(bool)>> m_service_worker_script_waiters;
    void notification_clicked(ServiceWorker::ServiceWorkerNotificationRequest);
    bool m_opened_window_for_notification_click { false };
    Optional<ServiceWorker::ServiceWorkerNotificationRequest> m_last_notification_for_testing;
    HashMap<u64, Function<void(ServiceWorker::ServiceWorkerFetchOutcome)>> m_pending_service_worker_fetches;
    u64 m_next_service_worker_event_id { 1 };
    GC::Ptr<Platform::Timer> m_grace_period_timer;

    // NB: When each event and fetch still unanswered went to the worker, for the watchdog that ends a worker which
    //     hangs, so that its clients do not wait for it forever.
    void watch_service_worker_task(u64 id);
    void check_hanging_service_worker();
    HashMap<u64, MonotonicTime> m_service_worker_task_start_times;
    GC::Ptr<Platform::Timer> m_service_worker_watchdog;
};

}
