/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <LibWeb/Bindings/NavigationPreloadManager.h>
#include <LibWeb/Bindings/Wrappable.h>
#include <LibWeb/ServiceWorker/FetchEventData.h>
#include <LibWeb/ServiceWorker/Registration.h>
#include <LibWeb/WebIDL/Promise.h>

namespace Web::ServiceWorker {

// https://w3c.github.io/ServiceWorker/#navigationpreloadmanager
class NavigationPreloadManager final : public Bindings::GCAllocatedWrappable {
    WEB_WRAPPABLE(NavigationPreloadManager, Bindings::GCAllocatedWrappable);
    GC_DECLARE_ALLOCATOR(NavigationPreloadManager);

public:
    static GC::Ref<NavigationPreloadManager> create(Registration const&);

    GC::Ref<WebIDL::Promise> enable();
    GC::Ref<WebIDL::Promise> disable();
    GC::Ref<WebIDL::Promise> set_header_value(String const& value);
    GC::Ref<WebIDL::Promise> get_state();

    // Runs a command on a registration of this thread, which holds the state the navigations of its clients use.
    static ServiceWorkerNavigationPreloadAnswer run_command(Registration&, ServiceWorkerNavigationPreloadCommand const&);

    // Settles the promise of a command with its answer, in the realm the promise belongs to.
    static void settle(JS::Realm&, WebIDL::Promise&, ServiceWorkerNavigationPreloadCommand::Operation, ServiceWorkerNavigationPreloadAnswer const&);

private:
    explicit NavigationPreloadManager(Registration const&);

    GC::Ref<WebIDL::Promise> run(ServiceWorkerNavigationPreloadCommand);

    NonnullRefPtr<Registration> m_registration;
};

}
