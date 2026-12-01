/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <LibGC/Heap.h>
#include <LibHTTP/Header.h>
#include <LibJS/Runtime/Object.h>
#include <LibJS/Runtime/PrimitiveString.h>
#include <LibJS/Runtime/Realm.h>
#include <LibWeb/HTML/Scripting/Environments.h>
#include <LibWeb/ServiceWorker/NavigationPreloadManager.h>
#include <LibWeb/ServiceWorker/ServiceWorkerGlobalScope.h>
#include <LibWeb/WebIDL/DOMException.h>

namespace Web::ServiceWorker {

GC_DEFINE_ALLOCATOR(NavigationPreloadManager);

GC::Ref<NavigationPreloadManager> NavigationPreloadManager::create(Registration const& registration)
{
    return GC::Heap::the().allocate<NavigationPreloadManager>(registration);
}

NavigationPreloadManager::NavigationPreloadManager(Registration const& registration)
    : m_registration(const_cast<Registration&>(registration))
{
}

// https://w3c.github.io/ServiceWorker/#dom-navigationpreloadmanager-enable
GC::Ref<WebIDL::Promise> NavigationPreloadManager::enable()
{
    return run({ .operation = ServiceWorkerNavigationPreloadCommand::Operation::Enable, .header_value = {} });
}

// https://w3c.github.io/ServiceWorker/#dom-navigationpreloadmanager-disable
GC::Ref<WebIDL::Promise> NavigationPreloadManager::disable()
{
    return run({ .operation = ServiceWorkerNavigationPreloadCommand::Operation::Disable, .header_value = {} });
}

// https://w3c.github.io/ServiceWorker/#dom-navigationpreloadmanager-setheadervalue
GC::Ref<WebIDL::Promise> NavigationPreloadManager::set_header_value(String const& value)
{
    // NB: The value goes out as a request header, so one that is not a valid header value, such as one with a line
    //     break, is rejected with a TypeError, as other browsers do, rather than reaching the network.
    if (!HTTP::is_header_value(value.bytes_as_string_view())) {
        auto& realm = HTML::current_settings_object().realm();
        return WebIDL::create_rejected_promise(realm, JS::TypeError::create(realm, "The navigation preload header value is not a valid header value"_utf16));
    }
    return run({ .operation = ServiceWorkerNavigationPreloadCommand::Operation::SetHeaderValue, .header_value = value.to_byte_string() });
}

// https://w3c.github.io/ServiceWorker/#dom-navigationpreloadmanager-getstate
GC::Ref<WebIDL::Promise> NavigationPreloadManager::get_state()
{
    return run({ .operation = ServiceWorkerNavigationPreloadCommand::Operation::GetState, .header_value = {} });
}

GC::Ref<WebIDL::Promise> NavigationPreloadManager::run(ServiceWorkerNavigationPreloadCommand command)
{
    // 1. Let promise be a new promise.
    auto& realm = HTML::current_settings_object().realm();
    auto promise = WebIDL::create_promise(realm);

    // NB: The registration whose state the navigations use lives with the client that runs the worker. A worker asks
    //     that client, and gets the answer later.
    if (auto* worker_global = Bindings::impl_from<ServiceWorkerGlobalScope>(&realm.global_object())) {
        if (!worker_global->request_navigation_preload(command, promise)) {
            WebIDL::reject_promise(realm, promise, WebIDL::InvalidStateError::create("The service worker has no client to reach its registration through"_utf16));
        }
        return promise;
    }

    // 2. Run the following steps in parallel: ...
    settle(realm, promise, command.operation, run_command(*m_registration, command));

    // 3. Return promise.
    return promise;
}

ServiceWorkerNavigationPreloadAnswer NavigationPreloadManager::run_command(Registration& registration, ServiceWorkerNavigationPreloadCommand const& command)
{
    using Operation = ServiceWorkerNavigationPreloadCommand::Operation;

    // https://w3c.github.io/ServiceWorker/#dom-navigationpreloadmanager-getstate
    if (command.operation == Operation::GetState) {
        // 1. Let state be a new NavigationPreloadState dictionary.
        // 2. If registration's navigation preload enabled flag is set, set state["enabled"] to true.
        // 3. Set state["headerValue"] to registration's navigation preload header value.
        return { .succeeded = true, .enabled = registration.navigation_preload_enabled(), .header_value = registration.navigation_preload_header_value() };
    }

    // 1. Let registration be this's associated service worker registration.
    // 2. If registration's active worker is null, reject promise with an "InvalidStateError" DOMException, and abort
    //    these steps.
    if (!registration.active_worker())
        return { .succeeded = false, .enabled = registration.navigation_preload_enabled(), .header_value = registration.navigation_preload_header_value() };

    // 3. Set registration's navigation preload enabled flag / navigation preload header value.
    switch (command.operation) {
    case Operation::Enable:
        registration.set_navigation_preload_enabled(true);
        break;
    case Operation::Disable:
        registration.set_navigation_preload_enabled(false);
        break;
    case Operation::SetHeaderValue:
        if (!HTTP::is_header_value(command.header_value))
            return { .succeeded = false, .enabled = registration.navigation_preload_enabled(), .header_value = registration.navigation_preload_header_value() };
        registration.set_navigation_preload_header_value(command.header_value);
        break;
    case Operation::GetState:
        VERIFY_NOT_REACHED();
    }

    // NB: The profile keeps the state with the registration, so that it holds after a restart.
    Registration::persist(registration);

    // 4. Resolve promise with undefined.
    return { .succeeded = true, .enabled = registration.navigation_preload_enabled(), .header_value = registration.navigation_preload_header_value() };
}

void NavigationPreloadManager::settle(JS::Realm& realm, WebIDL::Promise& promise, ServiceWorkerNavigationPreloadCommand::Operation operation, ServiceWorkerNavigationPreloadAnswer const& answer)
{
    if (!answer.succeeded) {
        WebIDL::reject_promise(realm, promise, WebIDL::InvalidStateError::create("The service worker registration has no active worker"_utf16));
        return;
    }
    if (operation != ServiceWorkerNavigationPreloadCommand::Operation::GetState) {
        WebIDL::resolve_promise(realm, promise, JS::js_undefined());
        return;
    }

    // https://w3c.github.io/ServiceWorker/#dictdef-navigationpreloadstate
    auto& vm = realm.vm();
    auto state = JS::Object::create(realm, realm.intrinsics().object_prototype());
    MUST(state->create_data_property_or_throw(JS::PropertyKey { "enabled"_utf16_fly_string }, JS::Value(answer.enabled)));
    // NB: The value holds the bytes setHeaderValue() got, as the string they were.
    auto header_value = Utf16String::from_utf8_with_replacement_character(answer.header_value.view());
    MUST(state->create_data_property_or_throw(JS::PropertyKey { "headerValue"_utf16_fly_string }, JS::PrimitiveString::create(vm, move(header_value))));
    WebIDL::resolve_promise(realm, promise, state);
}

}
