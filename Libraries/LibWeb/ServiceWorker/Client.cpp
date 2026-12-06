/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <LibGC/Heap.h>
#include <LibWeb/HTML/MessagePort.h>
#include <LibWeb/HTML/StructuredSerialize.h>
#include <LibWeb/WebIDL/DOMException.h>
#include <LibWeb/ServiceWorker/Client.h>
#include <LibWeb/ServiceWorker/ServiceWorkerGlobalScope.h>
#include <LibWeb/ServiceWorker/WindowClient.h>

namespace Web::ServiceWorker {

GC_DEFINE_ALLOCATOR(Client);

GC::Ref<Client> Client::create(ServiceWorkerGlobalScope& global_scope, ServiceWorkerClientInfo info)
{
    return WindowClient::create(global_scope, move(info));
}

Client::Client(ServiceWorkerGlobalScope& global_scope, ServiceWorkerClientInfo info)
    : m_global_scope(global_scope)
    , m_info(move(info))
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
    return Utf16String::from_utf8(m_info.url.serialize());
}

// https://w3c.github.io/ServiceWorker/#dom-client-frametype
Bindings::FrameType Client::frame_type() const
{
    switch (m_info.frame_type) {
    case ServiceWorkerClientInfo::FrameType::Auxiliary:
        return Bindings::FrameType::Auxiliary;
    case ServiceWorkerClientInfo::FrameType::TopLevel:
        return Bindings::FrameType::TopLevel;
    case ServiceWorkerClientInfo::FrameType::Nested:
        return Bindings::FrameType::Nested;
    case ServiceWorkerClientInfo::FrameType::None:
        return Bindings::FrameType::None;
    }
    VERIFY_NOT_REACHED();
}

// https://w3c.github.io/ServiceWorker/#dom-client-postmessage-options
WebIDL::ExceptionOr<void> Client::post_message(JS::Realm& realm, JS::Value message, Bindings::StructuredSerializeOptions const& options)
{
    return post_message(realm, message, options.transfer);
}

// https://w3c.github.io/ServiceWorker/#dom-client-postmessage-message-transfer
// NB: The thread of the client that runs the worker knows the clients of its registration, and dispatches the message
//     at the ServiceWorkerContainer of the client, with the worker as its source. A message that transfers objects
//     goes through the port the worker was started with, which reaches only that client.
WebIDL::ExceptionOr<void> Client::post_message(JS::Realm& realm, JS::Value message, GC::RootVector<GC::Ref<JS::Object>> const& transfer)
{
    if (!transfer.is_empty()) {
        if (m_info.id != m_global_scope->client_id())
            return WebIDL::DataCloneError::create(realm, "Objects can only be transferred to the client that runs the service worker"_utf16);
        auto port = m_global_scope->internal_port();
        if (!port)
            return {};
        return port->post_message(realm, message, transfer);
    }

    // 1. Let serializeWithTransferResult be StructuredSerializeWithTransfer(message, options["transfer"]).
    //    Rethrow any exceptions.
    auto record = TRY(HTML::structured_serialize(realm.vm(), message));
    // NB: The message goes to another thread, which a SharedArrayBuffer is not shared with.
    if (record.same_agent_side_table)
        return WebIDL::DataCloneError::create(realm, "A SharedArrayBuffer cannot be posted to a client"_utf16);

    ServiceWorkerClientsCommand command;
    command.operation = ServiceWorkerClientsCommand::Operation::PostMessage;
    command.client_id = Utf16String::from_utf16(m_info.id.utf16_view());
    command.message_data.append(record.data.data(), record.data.size());
    auto steps = GC::create_function(realm.heap(), [](ServiceWorkerClientsAnswer) { });
    (void)m_global_scope->request_clients_command(move(command), steps);
    return {};
}

}
