/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <LibGC/Heap.h>
#include <LibWeb/Bindings/Wrappable.h>
#include <LibWeb/Bindings/WrapperWorld.h>
#include <LibWeb/DOM/AbortSignal.h>
#include <LibWeb/Fetch/Engine/FetchByteChannel.h>
#include <LibWeb/Fetch/Fetching/BodyStreamPullSource.h>
#include <LibWeb/Fetch/Infrastructure/HTTP/FetchBody.h>
#include <LibWeb/Fetch/Infrastructure/HTTP/ResponseView.h>
#include <LibWeb/HTML/Scripting/Environments.h>
#include <LibWeb/HTML/Scripting/TemporaryExecutionContext.h>
#include <LibWeb/HighResolutionTime/TimeOrigin.h>
#include <LibWeb/ResourceTiming/PerformanceResourceTiming.h>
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

GC::Ref<FetchEvent> FetchEvent::create_for_request(JS::Realm& realm, NonnullRefPtr<Fetch::Infrastructure::Request> request, Utf16String client_id, Utf16String resulting_client_id, bool awaits_navigation_preload)
{
    auto request_object = Fetch::Request::create(move(request), Fetch::Headers::Guard::Immutable, DOM::AbortSignal::create());
    auto event = create(EventNames::fetch, request_object, move(client_id), move(resulting_client_id), HighResolutionTime::current_high_resolution_time(realm.global_object()));
    event->set_is_trusted(true);
    // https://w3c.github.io/ServiceWorker/#handle-fetch (step 22): Let preloadResponse be a new promise.
    if (awaits_navigation_preload)
        event->m_preload_response = WebIDL::create_promise(realm);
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
    visitor.visit(m_preload_response);
}

// https://w3c.github.io/ServiceWorker/#dom-fetchevent-preloadresponse
GC::Ref<WebIDL::Promise> FetchEvent::preload_response()
{
    // NB: An event without a navigation preload has a promise resolved with undefined, as the event's
    //     preloadResponse is initialized to.
    if (!m_preload_response) {
        auto& realm = HTML::current_settings_object().realm();
        m_preload_response = WebIDL::create_resolved_promise(realm, JS::js_undefined());
        m_preload_response_settled = true;
    }
    return *m_preload_response;
}

// https://w3c.github.io/ServiceWorker/#handle-fetch (step 23.4.2, processResponse of the navigation preload)
namespace {

// The producer of a body that broke before it reached the worker: nothing more is ever written to it.
class ErroredBodyProducerSink final : public Fetch::Engine::FetchByteChannelProducerSink {
public:
    virtual void grant_credit(u64) override { }
    virtual void consumer_cancelled() override { }
};

}

void FetchEvent::settle_preload_response(ServiceWorkerFetchResponse outcome)
{
    if (!m_preload_response || m_preload_response_settled)
        return;
    m_preload_response_settled = true;
    auto& realm = WebIDL::promise_realm(*m_preload_response);
    HTML::TemporaryExecutionContext context(realm, HTML::TemporaryExecutionContext::CallbacksEnabled::Yes);

    // 1. If navigationPreloadResponse's type is "error", reject preloadResponse with a TypeError and terminate these
    //    substeps.
    if (outcome.is_network_error) {
        WebIDL::reject_promise(realm, *m_preload_response, JS::TypeError::create(realm, "The navigation preload request failed"_utf16));
        // NB: A worker that does not use the preload is not told of its failure as of a rejection it left unhandled.
        WebIDL::mark_promise_as_handled(*m_preload_response);
        return;
    }

    // 2. Let preloadResponseObject be the result of creating a Response object, given navigationPreloadResponse,
    //    "immutable", and fetchController's realm.
    bool is_opaque_redirect = outcome.type == Fetch::Infrastructure::Response::Type::OpaqueRedirect;
    NonnullRefPtr<Fetch::Infrastructure::Response> response = Fetch::Infrastructure::Response::create();
    response->set_type(is_opaque_redirect ? Fetch::Infrastructure::Response::Type::Basic : outcome.type);
    response->set_status(outcome.status);
    response->set_status_message(move(outcome.status_message));
    response->set_header_list(HTTP::HeaderList::create(move(outcome.headers)));
    response->set_url_list(move(outcome.url_list));
    RefPtr<Fetch::Engine::FetchByteChannel> failed_body_channel;
    if (outcome.body_failed) {
        // NB: The body's stream errors when it is read, as the body of the network response did.
        failed_body_channel = Fetch::Engine::FetchByteChannel::create({ .low = 1, .high = 1 }, adopt_ref(*new ErroredBodyProducerSink));
        (void)failed_body_channel->error({ .message = MUST(ByteBuffer::copy("The navigation preload response body failed"sv.bytes())) });
        response->set_body(Fetch::Infrastructure::ResponseBody { NonnullRefPtr { *failed_body_channel }, {} });
    } else {
        // NB: The body of a redirect stays inside the opaque-redirect filtered response, where script cannot read it.
        response->set_body(Fetch::Infrastructure::byte_sequence_as_response_body(outcome.body));
    }
    // NB: A redirect of the navigation reaches the worker as an opaque-redirect filtered response, as fetch() would
    //     give it for a request whose redirect mode is "manual"; the redirect itself stays inside it.
    if (is_opaque_redirect)
        response = Fetch::Infrastructure::OpaqueRedirectFilteredResponse::create(response);
    auto response_view = failed_body_channel
        ? Fetch::Infrastructure::ResponseView::create(response, Fetch::Fetching::create_body_from_channel(realm, nullptr, *failed_body_channel))
        : Fetch::Infrastructure::ResponseView::create(realm, response);
    auto response_object = Fetch::Response::create(response_view, Fetch::Headers::Guard::Immutable);

    // https://w3c.github.io/ServiceWorker/#handle-fetch (step 23.4.4): report timing for preloadFetchController given
    // the worker's global object, which marks resource timing with the initiator type "navigation".
    if (outcome.preload_timing.has_value()) {
        auto& timing = *outcome.preload_timing;
        ResourceTiming::mark_resource_timing(timing.timing_info, timing.requested_url, "navigation"_utf16_fly_string, realm.global_object(), timing.cache_state, timing.body_info, timing.response_status);
    }

    // 3. Resolve preloadResponse with preloadResponseObject.
    WebIDL::resolve_promise(realm, *m_preload_response, Bindings::wrap(Bindings::host_defined_wrapper_world(realm), realm, response_object));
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
