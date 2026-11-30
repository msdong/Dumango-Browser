/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <LibJS/Runtime/ArrayBuffer.h>
#include <LibWeb/Bindings/PushSubscriptionOptions.h>
#include <LibWeb/Bindings/Wrappable.h>

namespace Web::Push {

// https://w3c.github.io/push-api/#pushsubscriptionoptions-interface
class PushSubscriptionOptions final : public Bindings::GCAllocatedWrappable {
    WEB_WRAPPABLE(PushSubscriptionOptions, Bindings::GCAllocatedWrappable);
    GC_DECLARE_ALLOCATOR(PushSubscriptionOptions);

public:
    static GC::Ref<PushSubscriptionOptions> create(JS::Realm&, ByteBuffer const& application_server_key);

    bool user_visible_only() const { return true; }
    GC::Ptr<JS::ArrayBuffer> application_server_key() const { return m_application_server_key; }

private:
    PushSubscriptionOptions() = default;
    virtual void visit_edges(JS::Cell::Visitor&) override;

    GC::Ptr<JS::ArrayBuffer> m_application_server_key;
};

}
