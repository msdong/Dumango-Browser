/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <LibJS/Runtime/Array.h>
#include <LibWeb/Bindings/WindowClient.h>
#include <LibWeb/Bindings/WrapperWorld.h>
#include <LibWeb/ServiceWorker/Client.h>
#include <LibWebCommon/HTML/VisibilityState.h>

namespace Web::ServiceWorker {

// https://w3c.github.io/ServiceWorker/#windowclient-interface
class WEB_API WindowClient final : public Client {
    WEB_WRAPPABLE(WindowClient, Client);
    GC_DECLARE_ALLOCATOR(WindowClient);

public:
    [[nodiscard]] static GC::Ref<WindowClient> create(ServiceWorkerGlobalScope&, ServiceWorkerClientInfo);

    // https://w3c.github.io/ServiceWorker/#dom-windowclient-visibilitystate
    HTML::VisibilityState visibility_state() const { return info().visible ? HTML::VisibilityState::Visible : HTML::VisibilityState::Hidden; }
    // https://w3c.github.io/ServiceWorker/#dom-windowclient-focused
    bool focused() const { return info().focused; }
    // https://w3c.github.io/ServiceWorker/#dom-windowclient-ancestororigins
    JS::Value ancestor_origins(JS::Realm&);

    GC::Ref<WebIDL::Promise> focus();
    GC::Ref<WebIDL::Promise> navigate(Utf16String const& url);

private:
    WindowClient(ServiceWorkerGlobalScope&, ServiceWorkerClientInfo);

    virtual void visit_edges(GC::Cell::Visitor&) override;

    // The frozen array that the ancestorOrigins attribute returns, created once for each wrapper world that gets it.
    Bindings::WrapperWorldWeakValueCache<JS::Array> m_ancestor_origins_arrays;
    Vector<GC::Ref<JS::Array>> m_retained_ancestor_origins_arrays;
};

}
