/*
 * Copyright (c) 2024, Andrew Kaster <andrew@ladybird.org>
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <LibGC/Heap.h>
#include <LibWeb/HTML/EventNames.h>
#include <LibWeb/HTML/MessagePort.h>
#include <LibWeb/HTML/Scripting/Environments.h>
#include <LibWeb/HTML/StructuredSerialize.h>
#include <LibWeb/HTML/WorkerAgentParent.h>
#include <LibWeb/HTML/Window.h>
#include <LibWeb/ServiceWorker/Job.h>
#include <LibWeb/ServiceWorker/ServiceWorkerRecord.h>
#include <LibWeb/ServiceWorker/ServiceWorker.h>

namespace Web::ServiceWorker {

GC_DEFINE_ALLOCATOR(ServiceWorker);

ServiceWorker::ServiceWorker(ServiceWorkerRecord* service_worker_record)
    : DOM::EventTarget()
    , m_service_worker_record(service_worker_record)
{
}

ServiceWorker::~ServiceWorker() = default;

void ServiceWorker::visit_edges(Cell::Visitor& visitor)
{
    Base::visit_edges(visitor);
    visitor.visit(m_environment);
}

GC::Ref<ServiceWorker> ServiceWorker::create(ServiceWorkerRecord* service_worker_record)
{
    return GC::Heap::the().allocate<ServiceWorker>(service_worker_record);
}

// https://w3c.github.io/ServiceWorker/#dom-serviceworker-scripturl
Utf16String ServiceWorker::script_url() const
{
    if (!m_service_worker_record)
        return {};

    auto serialized_url = m_service_worker_record->script_url.serialize();
    return Utf16String::from_ascii_without_validation(serialized_url.bytes());
}

// https://w3c.github.io/ServiceWorker/#dom-serviceworker-postmessage-options
WebIDL::ExceptionOr<void> ServiceWorker::post_message(JS::Realm& realm, JS::Value message, Bindings::StructuredSerializeOptions const& options)
{
    return post_message(realm, message, options.transfer);
}

// https://w3c.github.io/ServiceWorker/#dom-serviceworker-postmessage-message-transfer
WebIDL::ExceptionOr<void> ServiceWorker::post_message(JS::Realm& realm, JS::Value message, GC::RootVector<GC::Ref<JS::Object>> const& transfer)
{
    // 1. Let serviceWorker be the service worker represented by this.
    // 2. Let incumbentSettings be the incumbent settings object.
    auto& incumbent_settings = HTML::incumbent_settings_object();

    // 3. Let incumbentGlobal be incumbentSettings's global object.
    auto& incumbent_global = incumbent_settings.global_object();

    // 4. Let serializeWithTransferResult be StructuredSerializeWithTransfer(message, transfer). Rethrow any exceptions.
    auto serialize_with_transfer_result = TRY(HTML::structured_serialize_with_transfer(realm, message, transfer));

    // NB: A worker that is gone gets no message.
    if (!m_service_worker_record || m_service_worker_record->state == ServiceWorkerState::Redundant)
        return {};

    // FIXME: 5. If the result of running the Should Skip Event algorithm with "message" and serviceWorker is true, then return.

    // 6. Run these substeps in parallel:
    //    1. If the result of running the Run Service Worker algorithm with serviceWorker is failure, then return.
    if (!run_service_worker(*m_service_worker_record, HTML::principal_realm_settings_object(realm)) || !m_service_worker_record->agent)
        return {};

    //    2. Queue a task on the DOM manipulation task source to run the following steps:
    // NB: The worker's thread runs these steps as it fires the event, with what is known of the sender here.
    ServiceWorkerMessage service_worker_message;

    // AD-HOC: The sender is the environment this ServiceWorker object belongs to, its relevant settings object, as in
    //         Chromium, Gecko and WebKit, which the web-platform-tests check with a frame that posts through the object
    //         of another frame. The incumbent settings object stands in for an object of no environment.
    auto& sender_settings = m_environment ? *m_environment : incumbent_settings;
    auto& sender_global = m_environment ? m_environment->global_object() : incumbent_global;

    //       1. Let source be determined by switching on the type of incumbentGlobal:
    //          ServiceWorkerGlobalScope: the service worker object that represents incumbentGlobal's service worker.
    //          Window: a new WindowClient object that represents incumbentGlobal's relevant settings object.
    //          Otherwise: a new Client object that represents incumbentGlobal's associated worker.
    // FIXME: A message from a worker has a null source, as service workers and workers cannot post to a service worker yet.
    if (HTML::window_from_global_object(sender_global))
        service_worker_message.source = client_info(sender_settings);

    //       2. Let origin be the serialization of incumbentSettings's origin.
    service_worker_message.origin = sender_settings.origin().serialize();

    // NB: The worker runs in another agent cluster, which a SharedArrayBuffer cannot be deserialized in; the worker gets
    //     a messageerror event for it.
    service_worker_message.holds_shared_memory = serialize_with_transfer_result.serialized.same_agent_side_table;
    serialize_with_transfer_result.serialized.same_agent_side_table = nullptr;
    service_worker_message.serialize_with_transfer_result = move(serialize_with_transfer_result);

    m_service_worker_record->agent->dispatch_service_worker_event(HTML::EventNames::message, [](bool) { }, ServiceWorkerEventData { .push_data = {}, .clicked_notification = {}, .message = move(service_worker_message) });
    return {};
}

#undef __ENUMERATE
#define __ENUMERATE(attribute_name, event_name)                           \
    void ServiceWorker::set_##attribute_name(WebIDL::CallbackType* value) \
    {                                                                     \
        set_event_handler_attribute(event_name, value);                   \
    }                                                                     \
    WebIDL::CallbackType* ServiceWorker::attribute_name()                 \
    {                                                                     \
        return event_handler_attribute(event_name);                       \
    }
ENUMERATE_SERVICE_WORKER_EVENT_HANDLERS(__ENUMERATE)
#undef __ENUMERATE

}
