/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <LibGC/Heap.h>
#include <LibJS/Runtime/PrimitiveString.h>
#include <LibWeb/Bindings/Wrappable.h>
#include <LibWeb/HTML/Scripting/Environments.h>
#include <LibWeb/ServiceWorker/ServiceWorkerGlobalScope.h>
#include <LibWeb/ServiceWorker/WindowClient.h>
#include <LibWeb/WebIDL/DOMException.h>
#include <LibWeb/WebIDL/Promise.h>

namespace Web::ServiceWorker {

GC_DEFINE_ALLOCATOR(WindowClient);

GC::Ref<WindowClient> WindowClient::create(ServiceWorkerGlobalScope& global_scope, ServiceWorkerClientInfo info)
{
    return GC::Heap::the().allocate<WindowClient>(global_scope, move(info));
}

WindowClient::WindowClient(ServiceWorkerGlobalScope& global_scope, ServiceWorkerClientInfo info)
    : Client(global_scope, move(info))
{
}

void WindowClient::visit_edges(GC::Cell::Visitor& visitor)
{
    Base::visit_edges(visitor);
    visitor.visit(m_retained_ancestor_origins_arrays);
}

// https://w3c.github.io/ServiceWorker/#dom-windowclient-ancestororigins
JS::Value WindowClient::ancestor_origins(JS::Realm& realm)
{
    // The ancestorOrigins getter steps are to return this's associated ancestor origins array: a frozen array, created
    // once.
    auto& wrapper_world = Bindings::host_defined_wrapper_world(realm);
    if (auto array = m_ancestor_origins_arrays.get(wrapper_world))
        return array.ptr();

    auto& vm = realm.vm();
    auto array = MUST(JS::Array::create(realm, 0));
    auto const& origins = info().ancestor_origins;
    for (size_t index = 0; index < origins.size(); ++index)
        MUST(array->create_data_property_or_throw(index, JS::PrimitiveString::create(vm, Utf16String::from_utf8(origins[index]))));
    MUST(array->set_integrity_level(JS::Object::IntegrityLevel::Frozen));
    m_ancestor_origins_arrays.set(wrapper_world, array);
    m_retained_ancestor_origins_arrays.append(array);
    return array;
}

static void settle_with_window_client(JS::Realm& realm, ServiceWorkerGlobalScope& global_scope, WebIDL::Promise& promise, ServiceWorkerClientInfo info)
{
    auto client = WindowClient::create(global_scope, move(info));
    WebIDL::resolve_promise(realm, promise, Bindings::wrap(Bindings::host_defined_wrapper_world(realm), realm, client));
}

static void reject_with_answer_error(JS::Realm& realm, WebIDL::Promise& promise, ServiceWorkerClientsAnswer const& answer, Utf16String fallback_message)
{
    if (answer.error_name.has_value() && *answer.error_name != "TypeError"sv) {
        WebIDL::reject_promise(realm, promise, WebIDL::DOMException::create(Utf16FlyString::from_utf16(answer.error_name->utf16_view()), Utf16String::from_utf16(answer.error_message.utf16_view())));
        return;
    }
    auto message = answer.error_message.is_empty() ? move(fallback_message) : Utf16String::from_utf16(answer.error_message.utf16_view());
    WebIDL::reject_promise(realm, promise, JS::TypeError::create(realm, move(message)));
}

// https://w3c.github.io/ServiceWorker/#client-focus
GC::Ref<WebIDL::Promise> WindowClient::focus()
{
    auto& realm = HTML::relevant_realm(global_scope());

    // 3. Let promise be a new promise.
    auto promise = WebIDL::create_promise(realm);

    // 1. If this algorithm is not triggered by user activation, return a promise rejected with an
    //    "InvalidAccessError" DOMException.
    // NB: A service worker gets user activation from a click on one of the notifications of its origin.
    if (!global_scope().is_handling_notification_click()) {
        WebIDL::reject_promise(realm, promise, WebIDL::InvalidAccessError::create(realm, "focus() needs a notification click"_utf16));
        return promise;
    }

    // 4. Queue a task to run the following steps on the context object's associated service worker client's
    //    responsible event loop using the user interaction task source: run the focusing steps with the client's
    //    browsing context, and queue a task on serviceWorkerEventLoop to resolve promise with a new window client, or to
    //    reject it with a TypeError if the client has no focus then.
    auto steps = GC::create_function(realm.heap(), GC::captures(GC::Ref { realm }, GC::Ref { global_scope() }, promise), [](auto& realm, auto& global_scope, auto& promise, ServiceWorkerClientsAnswer answer) {
        if (!answer.succeeded || answer.clients.is_empty() || !answer.clients.first().focused) {
            reject_with_answer_error(realm, promise, answer, "The client could not be focused"_utf16);
            return;
        }
        settle_with_window_client(realm, global_scope, promise, move(answer.clients.first()));
    });
    auto client_id = id();
    if (!global_scope().request_clients_command({ .operation = ServiceWorkerClientsCommand::Operation::Focus, .include_uncontrolled = false, .client_id = Utf16String::from_utf16(client_id.utf16_view()), .message_data = {}, .url = {} }, steps))
        steps->function()({});

    // 5. Return promise.
    return promise;
}

// https://w3c.github.io/ServiceWorker/#client-navigate
GC::Ref<WebIDL::Promise> WindowClient::navigate(Utf16String const& url)
{
    auto& realm = HTML::relevant_realm(global_scope());

    // 5. Let promise be a new promise.
    auto promise = WebIDL::create_promise(realm);

    // 1. Let url be the result of parsing url with this's relevant settings object's API base URL.
    // 2. If url is failure, return a promise rejected with a TypeError.
    auto url_record = HTML::relevant_settings_object(global_scope()).parse_url(url.utf16_view());
    if (!url_record.has_value()) {
        WebIDL::reject_promise(realm, promise, JS::TypeError::create(realm, "navigate() needs a valid URL"_utf16));
        return promise;
    }

    // 3. If url is about:blank, return a promise rejected with a TypeError.
    if (url_record->equals(URL::about_blank())) {
        WebIDL::reject_promise(realm, promise, JS::TypeError::create(realm, "navigate() cannot navigate to about:blank"_utf16));
        return promise;
    }

    // 4. If this's associated service worker client's active service worker is not this's relevant global object's
    //    service worker, return a promise rejected with a TypeError.
    // 6. Queue a task on the client's responsible event loop that navigates its browsing context to url, and, once that
    //    has a new document, queues a task on serviceWorkerEventLoop to resolve promise with a window client for it, or
    //    with null if it is of another origin than the service worker, or to reject promise with a TypeError if the
    //    navigation failed.
    // NB: The thread of the client checks whether the worker controls the client, and navigates it.
    auto steps = GC::create_function(realm.heap(), GC::captures(GC::Ref { realm }, GC::Ref { global_scope() }, promise), [](auto& realm, auto& global_scope, auto& promise, ServiceWorkerClientsAnswer answer) {
        if (!answer.succeeded) {
            reject_with_answer_error(realm, promise, answer, "The client could not be navigated"_utf16);
            return;
        }
        if (answer.clients.is_empty()) {
            WebIDL::resolve_promise(realm, promise, JS::js_null());
            return;
        }
        settle_with_window_client(realm, global_scope, promise, move(answer.clients.first()));
    });
    auto client_id = id();
    if (!global_scope().request_clients_command({ .operation = ServiceWorkerClientsCommand::Operation::Navigate, .include_uncontrolled = false, .client_id = Utf16String::from_utf16(client_id.utf16_view()), .message_data = {}, .url = url_record.release_value() }, steps))
        steps->function()({});

    // 7. Return promise.
    return promise;
}

}
