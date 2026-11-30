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

static JS::Value wrapped_client(JS::Realm& realm, ServiceWorkerGlobalScope& global_scope)
{
    return Bindings::wrap(Bindings::host_defined_wrapper_world(realm), realm, Client::create(global_scope));
}

// https://w3c.github.io/ServiceWorker/#clients-get
GC::Ref<WebIDL::Promise> Clients::get(Utf16String const& id)
{
    auto& realm = HTML::relevant_realm(*m_global_scope);
    auto promise = WebIDL::create_promise(realm);
    auto matches = m_global_scope->has_client() && m_global_scope->client_id() == id;
    WebIDL::resolve_promise(realm, promise, matches ? wrapped_client(realm, *m_global_scope) : JS::js_undefined());
    return promise;
}

// https://w3c.github.io/ServiceWorker/#clients-matchall
GC::Ref<WebIDL::Promise> Clients::match_all(ClientQueryOptions const& options)
{
    auto& realm = HTML::relevant_realm(*m_global_scope);
    auto promise = WebIDL::create_promise(realm);
    GC::RootVector<JS::Value> clients;
    if (m_global_scope->has_client() && (options.type == Bindings::ClientType::Window || options.type == Bindings::ClientType::All))
        clients.append(wrapped_client(realm, *m_global_scope));
    auto array = JS::Array::create_from(realm, clients);
    MUST(array->set_integrity_level(JS::Object::IntegrityLevel::Frozen));
    WebIDL::resolve_promise(realm, promise, array);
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
// NB: The client that started the worker is controlled by it already.
GC::Ref<WebIDL::Promise> Clients::claim()
{
    auto& realm = HTML::relevant_realm(*m_global_scope);
    auto promise = WebIDL::create_promise(realm);
    WebIDL::resolve_promise(realm, promise, JS::js_undefined());
    return promise;
}

}
