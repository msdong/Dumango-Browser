/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <LibGC/Heap.h>
#include <LibWeb/Bindings/Wrappable.h>
#include <LibWeb/DOM/AbortSignal.h>
#include <LibWeb/HighResolutionTime/TimeOrigin.h>
#include <LibWeb/ServiceWorker/EventNames.h>
#include <LibWeb/ServiceWorker/FetchEvent.h>
#include <LibWeb/WebIDL/DOMException.h>

namespace Web::ServiceWorker {

GC_DEFINE_ALLOCATOR(FetchEvent);

GC::Ref<FetchEvent> FetchEvent::create(Utf16FlyString const& event_name, FetchEventInit const& event_init, HighResolutionTime::DOMHighResTimeStamp time_stamp)
{
    return GC::Heap::the().allocate<FetchEvent>(event_name, event_init, *event_init.request, event_init.client_id, event_init.resulting_client_id, event_init.replaces_client_id, time_stamp);
}

GC::Ref<FetchEvent> FetchEvent::create(Utf16FlyString const& event_name, GC::Ref<Fetch::Request> request, Utf16String client_id, Utf16String resulting_client_id, HighResolutionTime::DOMHighResTimeStamp time_stamp)
{
    return GC::Heap::the().allocate<FetchEvent>(event_name, ExtendableEventInit {}, request, move(client_id), move(resulting_client_id), Utf16String {}, time_stamp);
}

GC::Ref<FetchEvent> FetchEvent::create_for_request(JS::Realm& realm, NonnullRefPtr<Fetch::Infrastructure::Request> request, Utf16String client_id, Utf16String resulting_client_id)
{
    auto request_object = Fetch::Request::create(move(request), Fetch::Headers::Guard::Immutable, DOM::AbortSignal::create());
    auto event = create(EventNames::fetch, request_object, move(client_id), move(resulting_client_id), HighResolutionTime::current_high_resolution_time(realm.global_object()));
    event->set_is_trusted(true);
    return event;
}

FetchEvent::FetchEvent(Utf16FlyString const& event_name, ExtendableEventInit const& event_init, GC::Ref<Fetch::Request> request, Utf16String client_id, Utf16String resulting_client_id, Utf16String replaces_client_id, HighResolutionTime::DOMHighResTimeStamp time_stamp)
    : ExtendableEvent(event_name, event_init, time_stamp)
    , m_request(request)
    , m_client_id(move(client_id))
    , m_resulting_client_id(move(resulting_client_id))
    , m_replaces_client_id(move(replaces_client_id))
{
}

FetchEvent::~FetchEvent() = default;

void FetchEvent::visit_edges(Cell::Visitor& visitor)
{
    Base::visit_edges(visitor);
    visitor.visit(m_request);
    visitor.visit(m_response);
    visitor.visit(m_on_response);
}

// https://w3c.github.io/ServiceWorker/#dom-fetchevent-respondwith
WebIDL::ExceptionOr<void> FetchEvent::respond_with(GC::Ref<WebIDL::Promise> promise)
{
    // 1. Let event be this.
    // 2. If event's dispatch flag is unset, throw an "InvalidStateError" DOMException.
    if (!dispatched())
        return WebIDL::InvalidStateError::create("respondWith() must be called while the fetch event is dispatched"_utf16);

    // 3. If event's respond-with entered flag is set, throw an "InvalidStateError" DOMException.
    if (m_respond_with_entered)
        return WebIDL::InvalidStateError::create("respondWith() was already called"_utf16);

    // 4. Add lifetime promise r to event.
    TRY(wait_until(promise));

    // 5. Set event's stop propagation flag and stop immediate propagation flag.
    set_stop_propagation(true);
    set_stop_immediate_propagation(true);

    // 6. Set event's respond-with entered flag.
    m_respond_with_entered = true;

    // 7-8. Upon rejection of r, set event's respond-with error flag. Upon fulfillment of r with response: if response
    //      is not a Response object, then set the respond-with error flag; otherwise, it is the response.
    auto on_fulfilled = GC::create_function(heap(), GC::captures(GC::Ref { *this }), [](auto& event, JS::Value value) -> WebIDL::ExceptionOr<JS::Value> {
        GC::Ptr<Fetch::Response> response;
        if (value.is_object())
            response = Bindings::impl_from<Fetch::Response>(&value.as_object());
        event->settle(response);
        return JS::js_undefined();
    });
    auto on_rejected = GC::create_function(heap(), GC::captures(GC::Ref { *this }), [](auto& event, JS::Value) -> WebIDL::ExceptionOr<JS::Value> {
        event->settle(nullptr);
        return JS::js_undefined();
    });
    WebIDL::react_to_promise(promise, on_fulfilled, on_rejected);
    return {};
}

void FetchEvent::settle(GC::Ptr<Fetch::Response> response)
{
    if (m_response_settled)
        return;
    m_response_settled = true;
    m_response = response;
    if (auto on_response = exchange(m_on_response, nullptr))
        on_response->function()(m_response);
}

void FetchEvent::when_response_settles(GC::Ref<GC::Function<void(GC::Ptr<Fetch::Response>)>> on_response)
{
    if (m_response_settled) {
        on_response->function()(m_response);
        return;
    }
    m_on_response = on_response;
}

}
