/*
 * Copyright (c) 2024, Tim Ledbetter <tim.ledbetter@ladybird.org>
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <LibGC/Heap.h>
#include <LibJS/Runtime/AbstractOperations.h>
#include <LibJS/Runtime/Array.h>
#include <LibJS/Runtime/Error.h>
#include <LibJS/Runtime/Object.h>
#include <LibJS/Runtime/JSONObject.h>
#include <LibJS/Runtime/ValueInlines.h>
#include <LibWeb/Bindings/RustInterface.h>
#include <LibWeb/Bindings/WrapperWorld.h>
#include <LibWeb/HTML/Scripting/Environments.h>
#include <LibWeb/HTML/WorkerGlobalScope.h>
#include <LibWeb/Push/PushManager.h>
#include <LibWeb/ServiceWorker/Job.h>
#include <LibWeb/ServiceWorker/NavigationPreloadManager.h>
#include <LibWeb/WebIDL/DOMException.h>
#include <LibWeb/WebIDL/Promise.h>
#include <LibWeb/ServiceWorker/ServiceWorker.h>
#include <LibWeb/ServiceWorker/EventNames.h>
#include <LibWeb/ServiceWorker/ServiceWorkerGlobalScope.h>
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
    visitor.visit(m_push_manager);
    visitor.visit(m_navigation_preload);
}

// https://w3c.github.io/push-api/#dom-serviceworkerregistration-pushmanager
GC::Ref<Push::PushManager> ServiceWorkerRegistration::push_manager()
{
    if (!m_push_manager)
        m_push_manager = Push::PushManager::create(*m_registration);
    return *m_push_manager;
}

// https://w3c.github.io/ServiceWorker/#dom-serviceworkerregistration-navigationpreload
GC::Ref<NavigationPreloadManager> ServiceWorkerRegistration::navigation_preload()
{
    // The navigationPreload getter steps are to return the service worker registration's NavigationPreloadManager
    // object.
    if (!m_navigation_preload)
        m_navigation_preload = NavigationPreloadManager::create(*m_registration);
    return *m_navigation_preload;
}

GC::Ref<ServiceWorkerRegistration> ServiceWorkerRegistration::create(Registration const& registration)
{
    return GC::Heap::the().allocate<ServiceWorkerRegistration>(registration);
}

// https://w3c.github.io/ServiceWorker/#dom-serviceworkerregistration-update
// https://notifications.spec.whatwg.org/#dom-serviceworkerregistration-shownotification
GC::Ref<WebIDL::Promise> ServiceWorkerRegistration::show_notification(JS::VM& vm, Utf16String const& title, Optional<JS::Value>& options)
{
    auto& realm = HTML::current_settings_object().realm();
    auto& global = realm.global_object();

    // NB: The worker's own registration stands for the one of the client's agent, which holds the active worker, and the
    //     notification is shown through the client that runs the worker.
    if (auto* worker_global = Bindings::impl_from<ServiceWorkerGlobalScope>(&global))
        return show_notification_from_service_worker(vm, *worker_global, title, options);

    // 3. If this's active worker is null, then return a promise rejected with a TypeError.
    if (!m_registration->active_worker())
        return WebIDL::create_rejected_promise(realm, JS::TypeError::create(realm, "The registration has no active worker"_utf16));

    // NB: The notification shows as the page's own does, by the Notification interface of this global, which converts
    //     the options and fetches the icon. A service worker's global has no page to show it in yet.
    auto constructor = global.get(JS::PropertyKey { "Notification"_utf16_fly_string });
    if (constructor.is_error() || !constructor.value().is_function())
        return WebIDL::create_rejected_promise(realm, JS::TypeError::create(realm, "Notifications are not available here"_utf16));

    // 4. If this's relevant settings object's origin's notifications permission state is not "granted", then return a
    //    promise rejected with a TypeError.
    auto permission = constructor.value().as_function().get(JS::PropertyKey { "permission"_utf16_fly_string });
    if (permission.is_error() || !permission.value().is_string() || permission.value().as_string().utf16_string_view() != u"granted"sv)
        return WebIDL::create_rejected_promise(realm, JS::TypeError::create(realm, "Notifications are not permitted"_utf16));

    auto& notification_constructor = const_cast<JS::FunctionObject&>(constructor.value().as_function());
    auto notification = JS::construct(vm, notification_constructor, JS::PrimitiveString::create(vm, title), options.value_or(JS::js_undefined()));
    if (notification.is_error())
        return WebIDL::create_rejected_promise_from_exception(realm, notification.release_error());
    return WebIDL::create_resolved_promise(realm, JS::js_undefined());
}

static JS::ThrowCompletionOr<Utf16String> string_member(JS::VM& vm, JS::Object& options, Utf16FlyString const& name)
{
    auto value = TRY(options.get(JS::PropertyKey { name }));
    if (value.is_undefined())
        return Utf16String {};
    return TRY(value.to_utf16_string(vm));
}

static JS::ThrowCompletionOr<bool> boolean_member(JS::Object& options, Utf16FlyString const& name)
{
    return TRY(options.get(JS::PropertyKey { name })).to_boolean();
}

GC::Ref<WebIDL::Promise> ServiceWorkerRegistration::show_notification_from_service_worker(JS::VM& vm, ServiceWorkerGlobalScope& worker_global, Utf16String const& title, Optional<JS::Value>& options)
{
    auto& realm = HTML::current_settings_object().realm();
    ServiceWorkerNotificationRequest request;
    request.title = title;
    auto value = options.value_or(JS::js_undefined());
    if (!value.is_nullish()) {
        if (!value.is_object())
            return WebIDL::create_rejected_promise(realm, JS::TypeError::create(realm, "The options are not an object"_utf16));
        auto& object = value.as_object();
        auto read = [&]() -> JS::ThrowCompletionOr<void> {
            request.body = TRY(string_member(vm, object, "body"_utf16_fly_string));
            request.tag = TRY(string_member(vm, object, "tag"_utf16_fly_string));
            request.lang = TRY(string_member(vm, object, "lang"_utf16_fly_string));
            request.dir = TRY(string_member(vm, object, "dir"_utf16_fly_string));
            request.silent = TRY(boolean_member(object, "silent"_utf16_fly_string));
            request.require_interaction = TRY(boolean_member(object, "requireInteraction"_utf16_fly_string));
            request.renotify = TRY(boolean_member(object, "renotify"_utf16_fly_string));
            // NB: The data goes to the worker again with a click on the notification, as JSON across the threads.
            auto data = TRY(object.get(JS::PropertyKey { "data"_utf16_fly_string }));
            if (!data.is_undefined())
                request.data_json = TRY(JS::JSONObject::stringify_impl(vm, data, JS::js_undefined(), JS::js_undefined()));
            // NB: The icon is resolved here, against the worker's own URL, as the client's base URL differs.
            auto icon = TRY(string_member(vm, object, "icon"_utf16_fly_string));
            if (!icon.is_empty())
                request.icon = HTML::relevant_settings_object(worker_global).parse_url(icon.utf16_view());
            return {};
        };
        if (auto result = read(); result.is_error())
            return WebIDL::create_rejected_promise_from_exception(realm, result.release_error());
    }
    // NB: The client checks the permission again as it shows the notification, and so does the browser.
    if (!worker_global.show_notification(move(request)))
        return WebIDL::create_rejected_promise(realm, JS::TypeError::create(realm, "Notifications are not available here"_utf16));
    return WebIDL::create_resolved_promise(realm, JS::js_undefined());
}

// https://notifications.spec.whatwg.org/#dom-serviceworkerregistration-getnotifications
// NB: The browser keeps no list of a registration's shown notifications yet, so there are none to give.
GC::Ref<WebIDL::Promise> ServiceWorkerRegistration::get_notifications(JS::VM&, Optional<JS::Value>&)
{
    auto& realm = HTML::current_settings_object().realm();
    return WebIDL::create_resolved_promise(realm, JS::Array::create(realm, 0).release_value());
}

// NB: A service worker's own registration is kept by the thread of the client that runs the worker, where its jobs run.
static GC::Ref<WebIDL::Promise> run_on_owner(JS::Realm& realm, ServiceWorkerGlobalScope& scope, ServiceWorkerClientsCommand::Operation operation, GC::Ref<ServiceWorkerRegistration> registration_object)
{
    auto promise = WebIDL::create_promise(realm);
    auto steps = GC::create_function(realm.heap(), GC::captures(GC::Ref { realm }, promise, registration_object, operation), [](auto& realm, auto& promise, auto& registration_object, auto& operation, ServiceWorkerClientsAnswer answer) {
        if (answer.error_name.has_value()) {
            if (*answer.error_name == "TypeError"sv)
                WebIDL::reject_promise(realm, promise, JS::TypeError::create(realm, answer.error_message));
            else
                WebIDL::reject_promise(realm, promise, WebIDL::DOMException::create(Utf16FlyString::from_utf16(answer.error_name->utf16_view()), answer.error_message));
            return;
        }
        if (operation == ServiceWorkerClientsCommand::Operation::Unregister)
            WebIDL::resolve_promise(realm, promise, JS::Value(answer.result));
        else
            WebIDL::resolve_promise(realm, promise, Bindings::wrap(Bindings::host_defined_wrapper_world(realm), realm, registration_object));
    });
    if (!scope.request_clients_command({ .operation = operation, .include_uncontrolled = false, .client_id = {}, .message_data = {}, .url = {} }, steps))
        WebIDL::reject_promise(realm, promise, WebIDL::InvalidStateError::create(realm, "The service worker has no client to run the job"_utf16));
    return promise;
}

GC::Ref<WebIDL::Promise> ServiceWorkerRegistration::update()
{
    // NB: The registration object belongs to the settings object of the script that calls it.
    auto& client = HTML::current_settings_object();
    auto& realm = client.realm();
    if (auto* scope = Bindings::service_worker_global_scope_from_global_object(realm.global_object()))
        return run_on_owner(realm, *scope, ServiceWorkerClientsCommand::Operation::Update, *this);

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
    if (auto* scope = Bindings::service_worker_global_scope_from_global_object(realm.global_object()))
        return run_on_owner(realm, *scope, ServiceWorkerClientsCommand::Operation::Unregister, *this);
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
