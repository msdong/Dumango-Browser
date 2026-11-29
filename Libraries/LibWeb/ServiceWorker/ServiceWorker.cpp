/*
 * Copyright (c) 2024, Andrew Kaster <andrew@ladybird.org>
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <LibGC/Heap.h>
#include <LibWeb/HTML/EventNames.h>
#include <LibWeb/HTML/MessagePort.h>
#include <LibWeb/HTML/Scripting/Environments.h>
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
// NB: The message goes through the port the worker was started with, which delivers it at the worker's global scope.
WebIDL::ExceptionOr<void> ServiceWorker::post_message(JS::Realm& realm, JS::Value message, GC::RootVector<GC::Ref<JS::Object>> const& transfer)
{
    // 1. If serviceWorker's state is "redundant", then return.
    if (!m_service_worker_record || m_service_worker_record->state == ServiceWorkerState::Redundant)
        return {};

    // 2. If the result of running the Should Skip Event algorithm with "message" and serviceWorker is true, then return.
    // 3. Run these substeps in parallel:
    //    1. If the result of running the Run Service Worker algorithm with serviceWorker is failure, then return.
    if (!run_service_worker(*m_service_worker_record, HTML::principal_realm_settings_object(realm)) || !m_service_worker_record->outside_port)
        return {};

    //    2.-7. Queue a task on the DOM manipulation task source to dispatch an ExtendableMessageEvent at the worker.
    return m_service_worker_record->outside_port->post_message(realm, message, transfer);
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
