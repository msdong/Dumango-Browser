/*
 * Copyright (c) 2024, Tim Ledbetter <tim.ledbetter@ladybird.org>
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <LibGC/Heap.h>
#include <LibWeb/HTML/Scripting/Environments.h>
#include <LibWeb/ServiceWorker/Job.h>
#include <LibWeb/WebIDL/DOMException.h>
#include <LibWeb/WebIDL/Promise.h>
#include <LibWeb/ServiceWorker/ServiceWorker.h>
#include <LibWeb/ServiceWorker/EventNames.h>
#include <LibWeb/ServiceWorker/ServiceWorkerRegistration.h>

namespace Web::ServiceWorker {

GC_DEFINE_ALLOCATOR(ServiceWorkerRegistration);

ServiceWorkerRegistration::ServiceWorkerRegistration(Registration const& registration)
    : DOM::EventTarget()
    , m_registration(registration)
{
}

void ServiceWorkerRegistration::visit_edges(Cell::Visitor& visitor)
{
    Base::visit_edges(visitor);
    visitor.visit(m_installing);
    visitor.visit(m_waiting);
    visitor.visit(m_active);
}

GC::Ref<ServiceWorkerRegistration> ServiceWorkerRegistration::create(Registration const& registration)
{
    return GC::Heap::the().allocate<ServiceWorkerRegistration>(registration);
}

// https://w3c.github.io/ServiceWorker/#dom-serviceworkerregistration-update
GC::Ref<WebIDL::Promise> ServiceWorkerRegistration::update()
{
    // NB: The registration object belongs to the settings object of the script that calls it.
    auto& client = HTML::current_settings_object();
    auto& realm = client.realm();

    // 1. Let registration be the service worker registration.
    // 2. Let newestWorker be the result of running Get Newest Worker algorithm passing registration as its argument.
    auto* newest_worker = m_registration->newest_worker();

    // 3. If newestWorker is null, return a promise rejected with an "InvalidStateError" DOMException and abort these steps.
    if (!newest_worker)
        return WebIDL::create_rejected_promise(realm, WebIDL::InvalidStateError::create(realm, "Service Worker registration has no worker to update"_utf16));

    // FIXME: 4. If this's relevant global object globalObject is a ServiceWorkerGlobalScope object, and globalObject's
    //    associated service worker's state is "installing", return a promise rejected with an "InvalidStateError" DOMException.

    // 5. Let promise be a promise.
    auto promise = WebIDL::create_promise(realm);

    // 6. Let job be the result of running Create Job with update, registration's storage key, registration's scope url,
    //    newestWorker's script url, promise, and this's relevant settings object.
    auto job = Job::create(Job::Type::Update, m_registration->storage_key(), m_registration->scope_url(), newest_worker->script_url, promise, client);

    // 7. Set job's worker type to newestWorker's type.
    job->worker_type = newest_worker->worker_type;

    // 8. Invoke Schedule Job with job.
    schedule_job(realm.vm(), job);

    // 9. Return promise.
    return promise;
}

// https://w3c.github.io/ServiceWorker/#dom-serviceworkerregistration-unregister
GC::Ref<WebIDL::Promise> ServiceWorkerRegistration::unregister()
{
    // 1. Let registration be the service worker registration.
    // 2. Let promise be a new promise.
    auto& client = HTML::current_settings_object();
    auto& realm = client.realm();
    auto promise = WebIDL::create_promise(realm);

    // 3. Let job be the result of running Create Job with unregister, registration's storage key, registration's scope
    //    url, null, promise, and this's relevant settings object.
    // NB: A job always has a script url. The scope url stands in for null.
    auto job = Job::create(Job::Type::Unregister, m_registration->storage_key(), m_registration->scope_url(), m_registration->scope_url(), promise, client);

    // 4. Invoke Schedule Job with job.
    schedule_job(realm.vm(), job);

    // 5. Return promise.
    return promise;
}

// https://w3c.github.io/ServiceWorker/#dom-serviceworkerregistration-onupdatefound
void ServiceWorkerRegistration::set_onupdatefound(WebIDL::CallbackType* value)
{
    set_event_handler_attribute(EventNames::updatefound, value);
}

WebIDL::CallbackType* ServiceWorkerRegistration::onupdatefound()
{
    return event_handler_attribute(EventNames::updatefound);
}

}
