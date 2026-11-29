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
#include <LibWeb/WebIDL/ExceptionOr.h>

namespace Web::ServiceWorker {

// https://w3c.github.io/ServiceWorker/#client-interface
// NB: A service worker runs in the process of the client that started it, and reaches that client through the port it
//     was started with. That client is the one it knows.
class Client : public Bindings::GCAllocatedWrappable {
    WEB_WRAPPABLE(Client, Bindings::GCAllocatedWrappable);
    GC_DECLARE_ALLOCATOR(Client);

public:
    [[nodiscard]] static GC::Ref<Client> create(ServiceWorkerGlobalScope&);

    Utf16String url() const;
    Bindings::FrameType frame_type() const { return Bindings::FrameType::TopLevel; }
    Utf16String id() const;
    Bindings::ClientType type() const { return Bindings::ClientType::Window; }

    WebIDL::ExceptionOr<void> post_message(JS::Realm&, JS::Value message, Bindings::StructuredSerializeOptions const&);
    WebIDL::ExceptionOr<void> post_message(JS::Realm&, JS::Value message, GC::RootVector<GC::Ref<JS::Object>> const& transfer);

private:
    explicit Client(ServiceWorkerGlobalScope&);

    virtual void visit_edges(GC::Cell::Visitor&) override;

    GC::Ref<ServiceWorkerGlobalScope> m_global_scope;
};

}
