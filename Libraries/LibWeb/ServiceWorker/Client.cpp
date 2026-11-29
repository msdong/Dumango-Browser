/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <LibGC/Heap.h>
#include <LibWeb/HTML/MessagePort.h>
#include <LibWeb/ServiceWorker/Client.h>
#include <LibWeb/ServiceWorker/ServiceWorkerGlobalScope.h>

namespace Web::ServiceWorker {

GC_DEFINE_ALLOCATOR(Client);

GC::Ref<Client> Client::create(ServiceWorkerGlobalScope& global_scope)
{
    return GC::Heap::the().allocate<Client>(global_scope);
}

Client::Client(ServiceWorkerGlobalScope& global_scope)
    : m_global_scope(global_scope)
{
}

void Client::visit_edges(GC::Cell::Visitor& visitor)
{
    Base::visit_edges(visitor);
    visitor.visit(m_global_scope);
}

// https://w3c.github.io/ServiceWorker/#dom-client-url
Utf16String Client::url() const
{
    return Utf16String::from_utf8(m_global_scope->client_url().serialize());
}

// https://w3c.github.io/ServiceWorker/#dom-client-id
Utf16String Client::id() const
{
    return m_global_scope->client_id();
}

// https://w3c.github.io/ServiceWorker/#dom-client-postmessage-options
WebIDL::ExceptionOr<void> Client::post_message(JS::Realm& realm, JS::Value message, Bindings::StructuredSerializeOptions const& options)
{
    return post_message(realm, message, options.transfer);
}

// https://w3c.github.io/ServiceWorker/#dom-client-postmessage-message-transfer
// NB: The message goes through the port the worker was started with; the client's process dispatches it at its
//     ServiceWorkerContainer.
WebIDL::ExceptionOr<void> Client::post_message(JS::Realm& realm, JS::Value message, GC::RootVector<GC::Ref<JS::Object>> const& transfer)
{
    auto port = m_global_scope->internal_port();
    if (!port)
        return {};
    return port->post_message(realm, message, transfer);
}

}
