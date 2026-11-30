/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <LibWeb/Bindings/PushManager.h>
#include <LibWeb/Bindings/Wrappable.h>
#include <LibWeb/Page/Page.h>
#include <LibWeb/ServiceWorker/Registration.h>
#include <LibWeb/WebIDL/Promise.h>

namespace Web::Push {

using Bindings::PushSubscriptionOptionsInit;

// https://w3c.github.io/push-api/#pushmanager-interface
class PushManager final : public Bindings::GCAllocatedWrappable {
    WEB_WRAPPABLE(PushManager, Bindings::GCAllocatedWrappable);
    GC_DECLARE_ALLOCATOR(PushManager);

public:
    static GC::Ref<PushManager> create(ServiceWorker::Registration const&);

    static Vector<String> supported_content_encodings();

    GC::Ref<WebIDL::Promise> subscribe(PushSubscriptionOptionsInit const&);
    GC::Ref<WebIDL::Promise> get_subscription();
    GC::Ref<WebIDL::Promise> permission_state(PushSubscriptionOptionsInit const&);

    // Asks the UI process about the subscription of a registration, for the window whose script is running.
    // It resolves the promise with a PushSubscription (or null) for Get and Subscribe, and with true for Unsubscribe.
    static void request(JS::Realm&, ServiceWorker::Registration const&, Page::PushSubscriptionAction, ByteBuffer application_server_key, GC::Ref<WebIDL::Promise>);

private:
    explicit PushManager(ServiceWorker::Registration const&);

    NonnullRefPtr<ServiceWorker::Registration const> m_registration;
};

}
