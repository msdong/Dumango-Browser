/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/Utf16FlyString.h>
#include <LibWeb/Bindings/ExtendableEvent.h>
#include <LibWeb/DOM/Event.h>
#include <LibWeb/WebIDL/ExceptionOr.h>
#include <LibWeb/WebIDL/Promise.h>

namespace Web::ServiceWorker {

using ExtendableEventInit = Bindings::ExtendableEventInit;

// https://w3c.github.io/ServiceWorker/#extendableevent-interface
class WEB_API ExtendableEvent : public DOM::Event {
    WEB_WRAPPABLE(ExtendableEvent, DOM::Event);
    GC_DECLARE_ALLOCATOR(ExtendableEvent);

public:
    [[nodiscard]] static GC::Ref<ExtendableEvent> create(Utf16FlyString const& event_name, ExtendableEventInit const&, HighResolutionTime::DOMHighResTimeStamp);

    virtual ~ExtendableEvent() override;

    WebIDL::ExceptionOr<void> wait_until(GC::Ref<WebIDL::Promise>);

    // https://w3c.github.io/ServiceWorker/#extendableevent-active
    bool is_active() const;

    // Runs the steps once every extend lifetime promise has settled, with whether any of them was rejected.
    void when_lifetime_promises_settle(JS::Realm&, GC::Ref<GC::Function<void(bool rejected)>>);

protected:
    ExtendableEvent(Utf16FlyString const& event_name, ExtendableEventInit const&, HighResolutionTime::DOMHighResTimeStamp);

    virtual void visit_edges(Cell::Visitor&) override;

private:
    // https://w3c.github.io/ServiceWorker/#extendableevent-extend-lifetime-promises
    Vector<GC::Ref<WebIDL::Promise>> m_extend_lifetime_promises;
    // https://w3c.github.io/ServiceWorker/#extendableevent-pending-promises-count
    size_t m_pending_promises_count { 0 };
};

}
