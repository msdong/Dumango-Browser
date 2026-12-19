/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <LibCore/EventLoop.h>
#include <LibWeb/HTML/Scripting/ScriptAbortHandle.h>
#include <LibWeb/HTML/WorkerAgentParent.h>
#include <WebContent/Worker/ConnectionFromClient.h>
#include <WebContent/Worker/DedicatedWorkerThreadLink.h>
#include <WebContent/Worker/WorkerThread.h>

namespace WebWorker {

NonnullRefPtr<DedicatedWorkerThreadLink> DedicatedWorkerThreadLink::create(Web::HTML::WorkerAgentOwnerToken owner_token)
{
    return adopt_ref(*new DedicatedWorkerThreadLink(owner_token));
}

DedicatedWorkerThreadLink::DedicatedWorkerThreadLink(Web::HTML::WorkerAgentOwnerToken owner_token)
    : m_owner_token(owner_token)
    , m_owner_event_loop(Core::EventLoop::current_weak())
{
}

DedicatedWorkerThreadLink::~DedicatedWorkerThreadLink() = default;

void DedicatedWorkerThreadLink::attach_worker_connection(ConnectionFromClient& connection)
{
    m_worker_connection = &connection;

    MutexLocker locker(m_mutex);
    m_worker_event_loop = Core::EventLoop::current_weak();
    m_worker_script_abort_handle = connection.script_abort_handle();
    for (auto& task : m_tasks_posted_before_worker_attached)
        Core::deferred_invoke(run_on_attached_worker_connection(move(task)));
    m_tasks_posted_before_worker_attached.clear();
}

void DedicatedWorkerThreadLink::detach_worker_connection()
{
    m_worker_connection = nullptr;
}

Function<void()> DedicatedWorkerThreadLink::run_on_attached_worker_connection(WorkerConnectionTask task)
{
    return [link = NonnullRefPtr { *this }, task = move(task)] {
        if (link->m_worker_connection)
            task(*link->m_worker_connection);
    };
}

void DedicatedWorkerThreadLink::post_to_worker(WorkerConnectionTask task)
{
    MutexLocker locker(m_mutex);
    if (!m_worker_event_loop) {
        m_tasks_posted_before_worker_attached.append(move(task));
        return;
    }
    if (auto event_loop = m_worker_event_loop->take(); event_loop.is_alive())
        event_loop->deferred_invoke(run_on_attached_worker_connection(move(task)));
}

void DedicatedWorkerThreadLink::post_to_owner(Function<void()> function)
{
    if (auto event_loop = m_owner_event_loop->take(); event_loop.is_alive())
        event_loop->deferred_invoke(move(function));
}

void DedicatedWorkerThreadLink::terminate()
{
    if (forget_waiting_dedicated_worker(*this))
        return;

    RefPtr<Web::HTML::ScriptAbortHandle> worker_script_abort_handle;
    {
        MutexLocker locker(m_mutex);
        worker_script_abort_handle = m_worker_script_abort_handle;
    }
    if (worker_script_abort_handle)
        worker_script_abort_handle->abort_script();

    post_to_worker([](ConnectionFromClient& connection) {
        connection.close_worker();
    });
}

void DedicatedWorkerThreadLink::dispatch_service_worker_event(Utf16FlyString type, Function<void(bool succeeded)> on_done, Optional<Web::ServiceWorker::ServiceWorkerEventData> event_data)
{
    post_to_worker([link = NonnullRefPtr { *this }, type = move(type), on_done = move(on_done), event_data = move(event_data)](ConnectionFromClient& connection) mutable {
        connection.dispatch_service_worker_event(move(type), [link, on_done = move(on_done)](bool succeeded) mutable {
            link->post_to_owner([on_done = move(on_done), succeeded] mutable { on_done(succeeded); });
        },
            move(event_data));
    });
}

void DedicatedWorkerThreadLink::report_open_window_to_owner(URL::URL url)
{
    post_to_owner([owner_token = m_owner_token, url = move(url)] mutable {
        Web::HTML::WorkerAgentParent::did_request_service_worker_open_window(owner_token, move(url));
    });
}

void DedicatedWorkerThreadLink::report_notification_to_owner(Web::ServiceWorker::ServiceWorkerNotificationRequest request)
{
    post_to_owner([owner_token = m_owner_token, request = move(request)] mutable {
        Web::HTML::WorkerAgentParent::did_request_service_worker_notification(owner_token, move(request));
    });
}

void DedicatedWorkerThreadLink::dispatch_service_worker_fetch(Web::ServiceWorker::ServiceWorkerFetchRequest request, Function<void(Web::ServiceWorker::ServiceWorkerFetchOutcome)> on_done)
{
    post_to_worker([link = NonnullRefPtr { *this }, request = move(request), on_done = move(on_done)](ConnectionFromClient& connection) mutable {
        connection.dispatch_service_worker_fetch(move(request), [link, on_done = move(on_done)](Web::ServiceWorker::ServiceWorkerFetchOutcome outcome) mutable {
            link->post_to_owner([on_done = move(on_done), outcome = move(outcome)] mutable { on_done(move(outcome)); });
        });
    });
}

void DedicatedWorkerThreadLink::deliver_navigation_preload_response(u64 navigation_preload_id, Web::ServiceWorker::ServiceWorkerFetchResponse response)
{
    post_to_worker([navigation_preload_id, response = move(response)](ConnectionFromClient& connection) mutable {
        connection.deliver_navigation_preload_response(navigation_preload_id, move(response));
    });
}

void DedicatedWorkerThreadLink::answer_navigation_preload(u64 request_id, Web::ServiceWorker::ServiceWorkerNavigationPreloadAnswer answer)
{
    post_to_worker([request_id, answer = move(answer)](ConnectionFromClient& connection) mutable {
        connection.answer_navigation_preload(request_id, move(answer));
    });
}

void DedicatedWorkerThreadLink::report_navigation_preload_command_to_owner(u64 request_id, Web::ServiceWorker::ServiceWorkerNavigationPreloadCommand command)
{
    post_to_owner([owner_token = m_owner_token, request_id, command = move(command)] mutable {
        Web::HTML::WorkerAgentParent::did_request_service_worker_navigation_preload(owner_token, request_id, move(command));
    });
}

void DedicatedWorkerThreadLink::answer_clients_command(u64 request_id, Web::ServiceWorker::ServiceWorkerClientsAnswer answer)
{
    post_to_worker([request_id, answer = move(answer)](ConnectionFromClient& connection) mutable {
        connection.answer_clients_command(request_id, move(answer));
    });
}

void DedicatedWorkerThreadLink::replace_service_worker_port(Web::HTML::TransferDataEncoder port, Utf16String client_id, String client_url)
{
    post_to_worker([port = move(port), client_id = move(client_id), client_url = move(client_url)](ConnectionFromClient& connection) mutable {
        connection.replace_service_worker_port(move(port), move(client_id), move(client_url));
    });
}

void DedicatedWorkerThreadLink::report_clients_command_to_owner(u64 request_id, Web::ServiceWorker::ServiceWorkerClientsCommand command)
{
    post_to_owner([owner_token = m_owner_token, request_id, command = move(command)] mutable {
        Web::HTML::WorkerAgentParent::did_request_service_worker_clients_command(owner_token, request_id, move(command));
    });
}

void DedicatedWorkerThreadLink::report_script_load_failure_to_owner()
{
    post_to_owner([owner_token = m_owner_token] {
        Web::HTML::WorkerAgentParent::did_fail_loading_worker_script(owner_token);
    });
}

void DedicatedWorkerThreadLink::report_service_worker_script_ran_to_owner(bool completed_normally)
{
    post_to_owner([owner_token = m_owner_token, completed_normally] {
        Web::HTML::WorkerAgentParent::did_run_service_worker_script(owner_token, completed_normally);
    });
}

void DedicatedWorkerThreadLink::report_imported_script_to_owner(Web::ServiceWorker::ServiceWorkerScriptResource resource)
{
    post_to_owner([owner_token = m_owner_token, resource = Web::ServiceWorker::isolated_copy(resource)] mutable {
        Web::HTML::WorkerAgentParent::did_import_service_worker_script(owner_token, move(resource));
    });
}

void DedicatedWorkerThreadLink::report_exception_to_owner(Utf16String message, Utf16String filename, u32 lineno, u32 colno)
{
    post_to_owner([owner_token = m_owner_token, message = move(message), filename = move(filename), lineno, colno] mutable {
        Web::HTML::WorkerAgentParent::did_report_worker_exception(owner_token, move(message), move(filename), lineno, colno);
    });
}

void DedicatedWorkerThreadLink::report_content_security_policy_violation_to_owner(u64 policy_index, String effective_directive, URL::URL const& resource)
{
    auto resource_without_thread_unsafe_blob_url_entry = resource;
    resource_without_thread_unsafe_blob_url_entry.set_blob_url_entry({});
    post_to_owner([owner_token = m_owner_token, policy_index, effective_directive = move(effective_directive), resource = move(resource_without_thread_unsafe_blob_url_entry)] mutable {
        Web::HTML::WorkerAgentParent::did_report_content_security_policy_violation(owner_token, policy_index, move(effective_directive), move(resource));
    });
}

void DedicatedWorkerThreadLink::report_close_to_owner()
{
    post_to_owner([owner_token = m_owner_token] {
        Web::HTML::WorkerAgentParent::did_close_worker(owner_token);
    });
}

void DedicatedWorkerThreadLink::report_death_to_owner()
{
    post_to_owner([owner_token = m_owner_token] {
        Web::HTML::WorkerAgentParent::did_worker_agent_die(owner_token);
    });
}

void DedicatedWorkerThreadLink::rtc_transform_init(u64 transform_id, Web::HTML::SerializedTransferRecord options_record)
{
    post_to_worker([transform_id, options_record = move(options_record)](ConnectionFromClient& connection) mutable {
        connection.rtc_transform_init(transform_id, move(options_record));
    });
}

void DedicatedWorkerThreadLink::rtc_transform_teardown(u64 transform_id)
{
    post_to_worker([transform_id](ConnectionFromClient& connection) {
        connection.rtc_transform_teardown(transform_id);
    });
}

void DedicatedWorkerThreadLink::rtc_transform_encoded_audio_frame(u64 transform_id, ByteBuffer payload, u32 ssrc, u8 payload_type, u32 rtp_timestamp, u16 sequence_number)
{
    post_to_worker([transform_id, payload = move(payload), ssrc, payload_type, rtp_timestamp, sequence_number](ConnectionFromClient& connection) mutable {
        connection.rtc_transform_encoded_audio_frame(transform_id, move(payload), ssrc, payload_type, rtp_timestamp, sequence_number);
    });
}

}
