/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <LibWeb/Bindings/FetchEvent.h>
#include <LibWeb/Fetch/Request.h>
#include <LibWeb/Fetch/Response.h>
#include <LibWeb/ServiceWorker/ExtendableEvent.h>

namespace Web::ServiceWorker {

using FetchEventInit = Bindings::FetchEventInit;

// https://w3c.github.io/ServiceWorker/#fetchevent-interface
class WEB_API FetchEvent final : public ExtendableEvent {
    WEB_WRAPPABLE(FetchEvent, ExtendableEvent);
    GC_DECLARE_ALLOCATOR(FetchEvent);

public:
    [[nodiscard]] static GC::Ref<FetchEvent> create(Utf16FlyString const& event_name, FetchEventInit const&, HighResolutionTime::DOMHighResTimeStamp);
    [[nodiscard]] static GC::Ref<FetchEvent> create(Utf16FlyString const& event_name, GC::Ref<Fetch::Request>, Utf16String client_id, Utf16String resulting_client_id, HighResolutionTime::DOMHighResTimeStamp);

    // https://w3c.github.io/ServiceWorker/#fire-fetch-event (steps 2 to 4): the fetch event a request goes to a worker in.
    [[nodiscard]] static GC::Ref<FetchEvent> create_for_request(JS::Realm&, NonnullRefPtr<Fetch::Infrastructure::Request>, Utf16String client_id, Utf16String resulting_client_id);

    virtual ~FetchEvent() override;

    GC::Ref<Fetch::Request> request() const { return m_request; }
    Utf16String const& client_id() const { return m_client_id; }
    Utf16String const& resulting_client_id() const { return m_resulting_client_id; }
    Utf16String const& replaces_client_id() const { return m_replaces_client_id; }

    WebIDL::ExceptionOr<void> respond_with(GC::Ref<WebIDL::Promise>);

    bool respond_with_entered() const { return m_respond_with_entered; }

    // Runs once the promise respondWith() got settles: with the response, or with null if it was not a Response or the
    // promise was rejected.
    void when_response_settles(GC::Ref<GC::Function<void(GC::Ptr<Fetch::Response>)>>);

private:
    FetchEvent(Utf16FlyString const& event_name, ExtendableEventInit const&, GC::Ref<Fetch::Request>, Utf16String client_id, Utf16String resulting_client_id, Utf16String replaces_client_id, HighResolutionTime::DOMHighResTimeStamp);

    virtual void visit_edges(Cell::Visitor&) override;

    void settle(GC::Ptr<Fetch::Response>);

    GC::Ref<Fetch::Request> m_request;
    Utf16String m_client_id;
    Utf16String m_resulting_client_id;
    Utf16String m_replaces_client_id;

    // https://w3c.github.io/ServiceWorker/#fetchevent-respond-with-entered-flag
    bool m_respond_with_entered { false };
    bool m_response_settled { false };
    GC::Ptr<Fetch::Response> m_response;
    GC::Ptr<GC::Function<void(GC::Ptr<Fetch::Response>)>> m_on_response;
};

}
