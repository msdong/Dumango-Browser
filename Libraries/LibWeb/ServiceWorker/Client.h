/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/Utf16String.h>
#include <LibURL/URL.h>
#include <LibWeb/Bindings/Client.h>
#include <LibWeb/Bindings/Clients.h>
#include <LibWeb/Bindings/MessagePort.h>
#include <LibWeb/Bindings/Wrappable.h>
#include <LibWeb/Forward.h>
#include <LibWeb/ServiceWorker/FetchEventData.h>
#include <LibWeb/WebIDL/ExceptionOr.h>

namespace Web::ServiceWorker {

// https://w3c.github.io/ServiceWorker/#client-interface
// NB: A service worker runs in the process of the client that started it. Its Clients object learns the clients of
//     that process from the thread of that client; the client that started the worker gets messages through the port
//     the worker was started with.
class WEB_API Client : public Bindings::GCAllocatedWrappable {
    WEB_WRAPPABLE(Client, Bindings::GCAllocatedWrappable);
    GC_DECLARE_ALLOCATOR(Client);

public:
    // NB: The clients a worker of this browser learns of are windows, so the object is a WindowClient.
    [[nodiscard]] static GC::Ref<Client> create(ServiceWorkerGlobalScope&, ServiceWorkerClientInfo);

    Utf16String url() const;
    Bindings::FrameType frame_type() const;
    Utf16String id() const { return m_info.id; }
    Bindings::ClientType type() const { return Bindings::ClientType::Window; }

    WebIDL::ExceptionOr<void> post_message(JS::Realm&, JS::Value message, Bindings::StructuredSerializeOptions const&);
    WebIDL::ExceptionOr<void> post_message(JS::Realm&, JS::Value message, GC::RootVector<GC::Ref<JS::Object>> const& transfer);

protected:
    Client(ServiceWorkerGlobalScope&, ServiceWorkerClientInfo);

    virtual void visit_edges(GC::Cell::Visitor&) override;

    ServiceWorkerGlobalScope& global_scope() { return m_global_scope; }
    ServiceWorkerClientInfo const& info() const { return m_info; }

private:
    GC::Ref<ServiceWorkerGlobalScope> m_global_scope;
    ServiceWorkerClientInfo m_info;
};

}
