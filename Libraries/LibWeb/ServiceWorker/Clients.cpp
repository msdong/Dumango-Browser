/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <LibGC/Heap.h>
#include <LibJS/Runtime/Array.h>
#include <LibWeb/Bindings/Wrappable.h>
#include <LibWeb/Bindings/WrapperWorld.h>
#include <LibWeb/HTML/Scripting/Environments.h>
#include <LibWeb/ServiceWorker/Client.h>
#include <LibWeb/ServiceWorker/Clients.h>
#include <LibWeb/ServiceWorker/ServiceWorkerGlobalScope.h>
#include <LibWeb/WebIDL/DOMException.h>

namespace Web::ServiceWorker {

GC_DEFINE_ALLOCATOR(Clients);

GC::Ref<Clients> Clients::create(ServiceWorkerGlobalScope& global_scope)
{
    return GC::Heap::the().allocate<Clients>(global_scope);
}

Clients::Clients(ServiceWorkerGlobalScope& global_scope)
    : m_global_scope(global_scope)
{
}

void Clients::visit_edges(GC::Cell::Visitor& visitor)
{
    Base::visit_edges(visitor);
    visitor.visit(m_global_scope);
}

static JS::Value wrapped_client(JS::Realm& realm, ServiceWorkerGlobalScope& global_scope, ServiceWorkerClientInfo info)
{
    return Bindings::wrap(Bindings::host_defined_wrapper_world(realm), realm, Client::create(global_scope, move(info)));
}

// The client that started the worker, for a worker whose thread cannot ask that client's thread.
static Optional<ServiceWorkerClientInfo> starting_client_info(ServiceWorkerGlobalScope& global_scope)
{
    if (!global_scope.has_client())
        return {};
    return ServiceWorkerClientInfo { .id = global_scope.client_id(), .url = global_scope.client_url(), .frame_type = ServiceWorkerClientInfo::FrameType::TopLevel, .visible = true, .focused = false, .ancestor_origins = {} };
}

// https://w3c.github.io/ServiceWorker/#clients-get
GC::Ref<WebIDL::Promise> Clients::get(Utf16String const& id)
{
    auto& realm = HTML::relevant_realm(*m_global_scope);

    // 1. Let promise be a new promise.
    auto promise = WebIDL::create_promise(realm);

    // 2. Run these substeps in parallel: find the service worker client whose id is id, and resolve promise with a
    //    Client object that represents it, or with undefined.
    auto steps = GC::create_function(realm.heap(), GC::captures(GC::Ref { realm }, m_global_scope, promise), [](auto& realm, auto& global_scope, auto& promise, ServiceWorkerClientsAnswer answer) {
        if (answer.clients.is_empty()) {
            WebIDL::resolve_promise(realm, promise, JS::js_undefined());
            return;
        }
        WebIDL::resolve_promise(realm, promise, wrapped_client(realm, global_scope, move(answer.clients.first())));
    });
    if (!m_global_scope->request_clients_command({ .operation = ServiceWorkerClientsCommand::Operation::Get, .include_uncontrolled = false, .client_id = Utf16String::from_utf16(id.utf16_view()), .message_data = {}, .url = {} }, steps)) {
        ServiceWorkerClientsAnswer answer;
        if (auto info = starting_client_info(*m_global_scope); info.has_value() && info->id == id)
            answer.clients.append(info.release_value());
        steps->function()(move(answer));
    }
    return promise;
}

// https://w3c.github.io/ServiceWorker/#clients-matchall
GC::Ref<WebIDL::Promise> Clients::match_all(ClientQueryOptions const& options)
{
    auto& realm = HTML::relevant_realm(*m_global_scope);

    // 1. Let promise be a new promise.
    auto promise = WebIDL::create_promise(realm);

    // 2.-5. Run these substeps in parallel: collect the service worker clients of the worker's storage key that match
    //       options, and resolve promise with a new frozen array of Client objects that represent them.
    auto steps = GC::create_function(realm.heap(), GC::captures(GC::Ref { realm }, m_global_scope, promise), [](auto& realm, auto& global_scope, auto& promise, ServiceWorkerClientsAnswer answer) {
        GC::RootVector<JS::Value> clients;
        for (auto& info : answer.clients)
            clients.append(wrapped_client(realm, global_scope, move(info)));
        auto array = JS::Array::create_from(realm, clients);
        MUST(array->set_integrity_level(JS::Object::IntegrityLevel::Frozen));
        WebIDL::resolve_promise(realm, promise, array);
    });

    // NB: The clients of this browser that a worker learns of are windows.
    if (options.type != Bindings::ClientType::Window && options.type != Bindings::ClientType::All) {
        steps->function()({});
        return promise;
    }
    if (!m_global_scope->request_clients_command({ .operation = ServiceWorkerClientsCommand::Operation::MatchAll, .include_uncontrolled = options.include_uncontrolled, .client_id = {}, .message_data = {}, .url = {} }, steps)) {
        ServiceWorkerClientsAnswer answer;
        if (auto info = starting_client_info(*m_global_scope); info.has_value())
            answer.clients.append(info.release_value());
        steps->function()(move(answer));
    }
    return promise;
}

// https://w3c.github.io/ServiceWorker/#clients-openwindow
// FIXME: Opening a window needs a click on a notification, and this browser shows no notifications to service workers.
// https://w3c.github.io/ServiceWorker/#clients-openwindow
// NB: The window opens as a new tab of the browser, which gives the worker no client for it, so the promise resolves
//     with null, as it does for a window of another origin.
GC::Ref<WebIDL::Promise> Clients::open_window(Utf16String const& url)
{
    auto& realm = HTML::relevant_realm(*m_global_scope);
    auto promise = WebIDL::create_promise(realm);

    // 1. Let urlRecord be the result of parsing url with this's relevant settings object's API base URL.
    // 2. If urlRecord is failure, reject promise with a TypeError and return promise.
    auto url_record = HTML::relevant_settings_object(*m_global_scope).parse_url(url.utf16_view());
    if (!url_record.has_value() || !url_record->scheme().is_one_of("http"sv, "https"sv)) {
        WebIDL::reject_promise(realm, promise, JS::TypeError::create(realm, "openWindow() needs an http or https URL"_utf16));
        return promise;
    }

    // 4. If this algorithm is not triggered by user activation, reject promise with an "InvalidAccessError".
    if (!m_global_scope->open_window(url_record.release_value())) {
        WebIDL::reject_promise(realm, promise, WebIDL::InvalidAccessError::create(realm, "openWindow() needs a notification click"_utf16));
        return promise;
    }
    WebIDL::resolve_promise(realm, promise, JS::js_null());
    return promise;
}

// https://w3c.github.io/ServiceWorker/#clients-claim
GC::Ref<WebIDL::Promise> Clients::claim()
{
    auto& realm = HTML::relevant_realm(*m_global_scope);

    // 2. Let promise be a new promise.
    auto promise = WebIDL::create_promise(realm);

    // 1. If the service worker is not an active worker, return a promise rejected with an "InvalidStateError".
    // 3. Run the following substeps in parallel: make the worker the active service worker of every client that its
    //    registration matches, and resolve promise with undefined.
    // NB: The thread of the client that runs the worker knows whether it is the active worker, and claims the clients.
    auto steps = GC::create_function(realm.heap(), GC::captures(GC::Ref { realm }, promise), [](auto& realm, auto& promise, ServiceWorkerClientsAnswer answer) {
        if (!answer.succeeded) {
            WebIDL::reject_promise(realm, promise, WebIDL::InvalidStateError::create(realm, "claim() needs an active service worker"_utf16));
            return;
        }
        WebIDL::resolve_promise(realm, promise, JS::js_undefined());
    });
    if (!m_global_scope->request_clients_command({ .operation = ServiceWorkerClientsCommand::Operation::Claim, .include_uncontrolled = false, .client_id = {}, .message_data = {}, .url = {} }, steps))
        steps->function()({ .succeeded = true, .clients = {}, .result = false, .error_name = {}, .error_message = {} });
    return promise;
}

}
