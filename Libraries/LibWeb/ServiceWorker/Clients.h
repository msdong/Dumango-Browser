/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/Utf16String.h>
#include <LibWeb/Bindings/Clients.h>
#include <LibWeb/Bindings/Wrappable.h>
#include <LibWeb/Forward.h>
#include <LibWeb/WebIDL/Promise.h>

namespace Web::ServiceWorker {

using ClientQueryOptions = Bindings::ClientQueryOptions;

// https://w3c.github.io/ServiceWorker/#clients-interface
class Clients : public Bindings::GCAllocatedWrappable {
    WEB_WRAPPABLE(Clients, Bindings::GCAllocatedWrappable);
    GC_DECLARE_ALLOCATOR(Clients);

public:
    [[nodiscard]] static GC::Ref<Clients> create(ServiceWorkerGlobalScope&);

    GC::Ref<WebIDL::Promise> get(Utf16String const& id);
    GC::Ref<WebIDL::Promise> match_all(ClientQueryOptions const&);
    GC::Ref<WebIDL::Promise> open_window(Utf16String const& url);
    GC::Ref<WebIDL::Promise> claim();

private:
    explicit Clients(ServiceWorkerGlobalScope&);

    virtual void visit_edges(GC::Cell::Visitor&) override;

    GC::Ref<ServiceWorkerGlobalScope> m_global_scope;
};

}
