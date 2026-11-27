/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <LibGC/Heap.h>
#include <LibJS/Runtime/Realm.h>
#include <LibWeb/HTML/EventLoop/EventLoop.h>
#include <LibWeb/HTML/Scripting/Environments.h>
#include <LibWeb/HTML/Scripting/TemporaryExecutionContext.h>
#include <LibWeb/ServiceWorker/ExtendableEvent.h>
#include <LibWeb/WebIDL/DOMException.h>

namespace Web::ServiceWorker {

GC_DEFINE_ALLOCATOR(ExtendableEvent);

GC::Ref<ExtendableEvent> ExtendableEvent::create(Utf16FlyString const& event_name, ExtendableEventInit const& event_init, HighResolutionTime::DOMHighResTimeStamp time_stamp)
{
    return GC::Heap::the().allocate<ExtendableEvent>(event_name, event_init, time_stamp);
}

ExtendableEvent::ExtendableEvent(Utf16FlyString const& event_name, ExtendableEventInit const& event_init, HighResolutionTime::DOMHighResTimeStamp time_stamp)
    : DOM::Event(event_name, event_init, time_stamp)
{
}

ExtendableEvent::~ExtendableEvent() = default;

void ExtendableEvent::visit_edges(Cell::Visitor& visitor)
{
    Base::visit_edges(visitor);
    visitor.visit(m_extend_lifetime_promises);
}

// https://w3c.github.io/ServiceWorker/#extendableevent-active
bool ExtendableEvent::is_active() const
{
    // An ExtendableEvent object is said to be active when its timed out flag is unset and either its pending promises
    // count is greater than zero or its dispatch flag is set.
    return m_pending_promises_count > 0 || dispatched();
}

// https://w3c.github.io/ServiceWorker/#dom-extendableevent-waituntil
WebIDL::ExceptionOr<void> ExtendableEvent::wait_until(GC::Ref<WebIDL::Promise> promise)
{
    // https://w3c.github.io/ServiceWorker/#extendableevent-add-lifetime-promise
    // 1. If event's isTrusted attribute is false, throw an "InvalidStateError" DOMException.
    if (!is_trusted())
        return WebIDL::InvalidStateError::create("The event is not trusted"_utf16);

    // 2. If event is not active, throw an "InvalidStateError" DOMException.
    if (!is_active())
        return WebIDL::InvalidStateError::create("The event is no longer active"_utf16);

    // 3. Add promise to event's extend lifetime promises.
    m_extend_lifetime_promises.append(promise);

    // 4. Increment event's pending promises count by one.
    ++m_pending_promises_count;

    // 5. Upon fulfillment or rejection of promise, queue a microtask to decrement event's pending promises count by one.
    auto decrement = GC::create_function(heap(), GC::captures(GC::Ref { *this }), [](auto& event, JS::Value) -> WebIDL::ExceptionOr<JS::Value> {
        HTML::queue_a_microtask(nullptr, GC::create_function(event->heap(), GC::captures(event), [](auto& event) {
            --event->m_pending_promises_count;
        }));
        return JS::js_undefined();
    });
    WebIDL::react_to_promise(promise, decrement, decrement);
    return {};
}

void ExtendableEvent::when_lifetime_promises_settle(JS::Realm& realm, GC::Ref<GC::Function<void(bool rejected)>> steps)
{
    if (m_extend_lifetime_promises.is_empty()) {
        steps->function()(false);
        return;
    }

    // NB: A promise added while others are still pending is waited for too, so this waits again until none is left.
    auto promises = m_extend_lifetime_promises;
    WebIDL::wait_for_all(
        realm, promises,
        GC::create_function(realm.heap(), GC::captures(GC::Ref { *this }, GC::Ref { realm }, steps, promises.size()), [](auto& event, auto& realm, auto& steps, auto& count, Vector<JS::Value> const&) {
            if (event->m_extend_lifetime_promises.size() > count) {
                event->when_lifetime_promises_settle(realm, steps);
                return;
            }
            steps->function()(false);
        }),
        GC::create_function(realm.heap(), GC::captures(steps), [](auto& steps, JS::Value) {
            steps->function()(true);
        }));
}

}
