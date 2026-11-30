/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <LibJS/Runtime/ArrayBuffer.h>
#include <LibURL/URL.h>
#include <LibWeb/Bindings/PushSubscription.h>
#include <LibWeb/Bindings/Wrappable.h>
#include <LibWeb/Page/Page.h>
#include <LibWeb/ServiceWorker/Registration.h>

namespace Web::Push {

class PushSubscriptionOptions;

// https://w3c.github.io/push-api/#pushsubscription-interface
class PushSubscription final : public Bindings::GCAllocatedWrappable {
    WEB_WRAPPABLE(PushSubscription, Bindings::GCAllocatedWrappable);
    GC_DECLARE_ALLOCATOR(PushSubscription);

public:
    static GC::Ref<PushSubscription> create(JS::Realm&, ServiceWorker::Registration const&, Page::PushSubscriptionResult const&);

    String endpoint() const { return m_endpoint.serialize(); }
    Optional<u64> expiration_time() const { return {}; }
    GC::Ref<PushSubscriptionOptions> options() const { return *m_options; }
    GC::Ptr<JS::ArrayBuffer> get_key(Bindings::PushEncryptionKeyName) const;
    GC::Ref<WebIDL::Promise> unsubscribe();
    JS::ThrowCompletionOr<GC::Ref<JS::Object>> to_json() const;

private:
    explicit PushSubscription(ServiceWorker::Registration const&);
    virtual void visit_edges(JS::Cell::Visitor&) override;

    NonnullRefPtr<ServiceWorker::Registration const> m_registration;
    URL::URL m_endpoint;
    ByteBuffer m_public_key;
    ByteBuffer m_auth_secret;
    GC::Ptr<PushSubscriptionOptions> m_options;
    GC::Ptr<JS::ArrayBuffer> m_public_key_buffer;
    GC::Ptr<JS::ArrayBuffer> m_auth_secret_buffer;
};

}
