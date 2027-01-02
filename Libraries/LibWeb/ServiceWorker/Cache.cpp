/*
 * Copyright (c) 2026, Tim Flynn <trflynn89@ladybird.org>
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <LibGC/Heap.h>
#include <LibGC/RootVector.h>
#include <LibJS/Runtime/Array.h>
#include <LibJS/Runtime/ArrayBuffer.h>
#include <LibWeb/Bindings/Wrappable.h>
#include <LibWeb/Bindings/WrapperWorld.h>
#include <LibWeb/DOM/AbortSignal.h>
#include <LibWeb/Fetch/Fetching/Checks.h>
#include <LibWeb/Fetch/Fetching/ClientContextSnapshots.h>
#include <LibWeb/Fetch/Fetching/Fetching.h>
#include <LibWeb/Fetch/Infrastructure/FetchController.h>
#include <LibWeb/Fetch/Infrastructure/HTTP/Bodies.h>
#include <LibWeb/Fetch/Infrastructure/HTTP/Requests.h>
#include <LibWeb/Fetch/Infrastructure/HTTP/Responses.h>
#include <LibWeb/Fetch/Request.h>
#include <LibWeb/Fetch/Response.h>
#include <LibWeb/HTML/PolicyContainers.h>
#include <LibWeb/HTML/Scripting/Environments.h>
#include <LibWeb/HTML/Scripting/TemporaryExecutionContext.h>
#include <LibWeb/HTML/WorkerGlobalScope.h>
#include <LibWeb/Platform/EventLoopPlugin.h>
#include <LibWeb/ServiceWorker/Cache.h>
#include <LibWeb/ServiceWorker/CacheStorage.h>
#include <LibWeb/ServiceWorker/ServiceWorkerGlobalScope.h>
#include <LibWeb/Streams/ReadableStream.h>
#include <LibWeb/Streams/ReadableStreamDefaultReader.h>
#include <LibWeb/WebIDL/QuotaExceededError.h>

namespace Web::ServiceWorker {

GC_DEFINE_ALLOCATOR(Cache);
GC_DEFINE_ALLOCATOR(CacheBatchOperation);

static void resolve_cache_response_list(JS::Realm& realm, WebIDL::Promise& promise, GC::Ref<GC::HeapVector<GC::Ref<Fetch::Infrastructure::ResponseView>>> responses)
{
    auto response_list = GC::Heap::the().allocate<GC::HeapVector<JS::Value>>();

    for (auto response : responses->elements())
        response_list->elements().append(Bindings::wrap(Bindings::host_defined_wrapper_world(realm), realm, Fetch::Response::create(response, Fetch::Headers::Guard::Immutable)));

    WebIDL::resolve_promise(promise, JS::Array::create_from(realm, response_list->elements()));
}

static void resolve_cache_request_list(JS::Realm& realm, WebIDL::Promise& promise, Vector<NonnullRefPtr<Fetch::Infrastructure::Request>> const& requests)
{
    auto request_list = GC::Heap::the().allocate<GC::HeapVector<JS::Value>>();

    for (auto const& request : requests)
        request_list->elements().append(Bindings::wrap(Bindings::host_defined_wrapper_world(realm), realm, Fetch::Request::create(request, Fetch::Headers::Guard::Immutable, DOM::AbortSignal::create())));

    WebIDL::resolve_promise(promise, JS::Array::create_from(realm, request_list->elements()));
}

Cache::Cache(GC::Ref<RequestResponseList> request_response_list, GC::Ptr<CacheStorage> cache_storage)
    : m_request_response_list(request_response_list)
    , m_cache_storage(cache_storage)
{
}

void Cache::visit_edges(GC::Cell::Visitor& visitor)
{
    Base::visit_edges(visitor);
    visitor.visit(m_request_response_list);
    visitor.visit(m_cache_storage);
}

// https://w3c.github.io/ServiceWorker/#cache-match
void Cache::match(JS::Realm& realm, Fetch::RequestInfo request, CacheQueryOptions options, GC::Ref<WebIDL::Promise> promise)
{
    // 2. Run these substeps in parallel:
    Platform::EventLoopPlugin::the().deferred_invoke(GC::create_function(GC::Heap::the(), GC::captures(*this, realm, promise, move(request), options), [](auto& self, auto& realm, auto& promise, auto& request, auto& options) {
        HTML::TemporaryExecutionContext context { realm, HTML::TemporaryExecutionContext::CallbacksEnabled::Yes };

        // 1. Let p be the result of running the algorithm specified in matchAll(request, options) method with request and options.
        // 2. Wait until p settles.
        auto match_all_promise = WebIDL::create_promise(realm);
        self.match_all(realm, move(request), options, match_all_promise);
        WebIDL::react_to_promise(match_all_promise,
            // 4. Else if p resolves with an array, responses, then:
            GC::create_function(GC::Heap::the(), GC::captures(realm, promise), [](auto& realm, auto& promise, JS::Value value) -> WebIDL::ExceptionOr<JS::Value> {
                HTML::TemporaryExecutionContext context { realm, HTML::TemporaryExecutionContext::CallbacksEnabled::Yes };

                // 1. If responses is an empty array, then:
                // NB: A page that defines "then" for all arrays can put anything else in the place of the array.
                auto responses = value.as_if<JS::Array>();
                if (!responses || responses->indexed_array_like_size() == 0) {
                    // 1. Resolve promise with undefined.
                    WebIDL::resolve_promise(promise);
                }
                // 2. Else:
                else {
                    // 1. Resolve promise with the first element of responses.
                    auto first_element = TRY(responses->get(0));
                    WebIDL::resolve_promise(promise, first_element);
                }

                return JS::js_undefined();
            }),

            // 3. If p rejects with an exception, then:
            GC::create_function(GC::Heap::the(), GC::captures(realm, promise), [](auto& realm, auto& promise, JS::Value exception) -> WebIDL::ExceptionOr<JS::Value> {
                HTML::TemporaryExecutionContext context { realm, HTML::TemporaryExecutionContext::CallbacksEnabled::Yes };

                // 1. Reject promise with that exception.
                WebIDL::reject_promise(promise, exception);

                return JS::js_undefined();
            }));
    }));
}

// https://w3c.github.io/ServiceWorker/#cache-matchall
void Cache::match_all(JS::Realm& realm, Optional<Fetch::RequestInfo> request, CacheQueryOptions options, GC::Ref<WebIDL::Promise> promise)
{
    // 1. Let r be null.
    RefPtr<Fetch::Infrastructure::Request> inner_request;
    bool completed_synchronously = false;

    // 2. If the optional argument request is not omitted, then:
    if (request.has_value()) {
        auto result = request->visit(
            // 1. If request is a Request object, then:
            [&](GC::Ref<Fetch::Request> request) -> WebIDL::ExceptionOr<void> {
                // 1. Set r to request’s request.
                inner_request = request->request();

                // 2. If r’s method is not `GET` and options.ignoreMethod is false, return a promise resolved with an
                //    empty array.
                if (inner_request->method() != "GET"sv && !options.ignore_method) {
                    WebIDL::resolve_promise(promise, MUST(JS::Array::create(realm, 0)));
                    completed_synchronously = true;
                    return {};
                }

                return {};
            },
            // 2. Else if request is a string, then:
            [&](Utf16String const& request) -> WebIDL::ExceptionOr<void> {
                // 1. Set r to the associated request of the result of invoking the initial value of Request as
                //    constructor with request as its argument. If this throws an exception, return a promise rejected
                //    with that exception.
                auto request_object = Fetch::Request::create_with_settings(HTML::principal_realm_settings_object(realm), request);
                if (request_object.is_error()) {
                    WebIDL::reject_promise_with_exception(promise, request_object.release_error());
                    return {};
                }

                inner_request = request_object.value()->request();
                return {};
            });

        if (result.is_error()) {
            WebIDL::reject_promise_with_exception(promise, result.release_error());
            return;
        }

        if (completed_synchronously || !inner_request)
            return;
    }

    // 5. Run these substeps in parallel:
    Platform::EventLoopPlugin::the().deferred_invoke(GC::create_function(GC::Heap::the(), GC::captures(*this, realm, inner_request, promise, move(request), options), [](auto& self, auto& realm, auto& inner_request, auto& promise, auto& request, auto& options) {
        // 1. Let responses be an empty list.
        auto responses = GC::Heap::the().allocate<GC::HeapVector<GC::Ref<Fetch::Infrastructure::ResponseView>>>();

        // 2. If the optional argument request is omitted, then:
        if (!request.has_value()) {
            // 1. For each requestResponse of the relevant request response list:
            for (auto& request_response : self.m_request_response_list->elements()) {
                // 1. Add a copy of requestResponse’s response to responses.
                responses->elements().append(request_response->response->clone(realm));
            }
        }
        // 3. Else:
        else {
            // 1. Let requestResponses be the result of running Query Cache with r and options.
            auto request_responses = self.query_cache(realm, *inner_request, options);

            // 2. For each requestResponse of requestResponses:
            for (auto request_response : request_responses->elements()) {
                // 1. Add a copy of requestResponse’s response to responses.
                // NB: No need to copy. Query Cache creates a copy, and the requestResponses list is dropped hereafter.
                responses->elements().append(request_response->response);
            }
        }

        // 3. For each response of responses:
        for (auto response : responses->elements()) {
            // 1. If response’s type is "opaque" and cross-origin resource policy check with promise’s relevant settings
            //    object’s origin, promise’s relevant settings object, "", and response’s internal response returns
            //    blocked, then reject promise with a TypeError and abort these steps.
            if (response->type() == Fetch::Infrastructure::Response::Type::Opaque) {
                auto& settings = HTML::relevant_settings_object(promise->promise());
                if (Fetch::Fetching::cross_origin_resource_policy_check(settings.origin(), settings.policy_container()->embedder_policy, response->record()->unsafe_response()) == Fetch::Infrastructure::RequestOrResponseBlocking::Blocked) {
                    // NB: This runs outside of any task, so rejecting needs a task with an execution context, just as
                    //     resolving does below.
                    HTML::queue_a_task(
                        HTML::Task::Source::DOMManipulation,
                        settings.responsible_event_loop(),
                        {},
                        GC::create_function(GC::Heap::the(), GC::captures(realm, promise), [](auto& realm, auto& promise) {
                            HTML::TemporaryExecutionContext context { realm, HTML::TemporaryExecutionContext::CallbacksEnabled::Yes };
                            WebIDL::reject_promise(promise, JS::TypeError::create(realm, "Cross-Origin-Resource-Policy blocks reading this cached response"sv));
                        }));
                    return;
                }
            }
        }

        // 4. Queue a task, on promise’s relevant settings object’s responsible event loop using the DOM manipulation
        //    task source, to perform the following steps:
        HTML::queue_a_task(
            HTML::Task::Source::DOMManipulation,
            HTML::relevant_settings_object(promise->promise()).responsible_event_loop(),
            {},
            GC::create_function(GC::Heap::the(), GC::captures(realm, promise, responses), [](auto& realm, auto& promise, auto& responses) {
                HTML::TemporaryExecutionContext context { realm, HTML::TemporaryExecutionContext::CallbacksEnabled::Yes };

                resolve_cache_response_list(realm, promise, responses);
            }));
    }));
}

// https://w3c.github.io/ServiceWorker/#cache-add
void Cache::add(JS::Realm& realm, Fetch::RequestInfo request, GC::Ref<WebIDL::Promise> promise)
{
    // 1. Let requests be an array containing only request.
    // 2. Let responseArrayPromise be the result of running the algorithm specified in addAll(requests) passing requests
    //    as the argument.
    auto add_all_promise = WebIDL::create_promise(realm);
    add_all(realm, { { request } }, add_all_promise);

    // 3. Return the result of reacting to responseArrayPromise with a fulfillment handler that returns undefined.
    WebIDL::react_to_promise(add_all_promise,
        GC::create_function(GC::Heap::the(), GC::captures(promise), [](auto& promise, JS::Value) -> WebIDL::ExceptionOr<JS::Value> {
            WebIDL::resolve_promise(promise);
            return JS::js_undefined();
        }),
        GC::create_function(GC::Heap::the(), GC::captures(promise), [](auto& promise, JS::Value reason) -> WebIDL::ExceptionOr<JS::Value> {
            WebIDL::reject_promise(promise, reason);
            return JS::js_undefined();
        }));
}

// https://w3c.github.io/ServiceWorker/#cache-addAll
// NB: The bodies of a batch's responses are read before it runs, so that it knows what they take up and can refuse
//     those that do not fit with a QuotaExceededError, as a body's length is not known before it was read when the
//     server sent it in chunks. Reading stops as soon as the bodies read so far no longer fit.
struct BatchBodyReading : public RefCounted<BatchBodyReading> {
    GC_HOLDS_NO_CELL_EDGES;
    size_t remaining { 0 };
    u64 bytes_read { 0 };
    u64 room { 0 };
    bool failed { false };
};

static void finish_batch_body(BatchBodyReading& reading, GC::Ref<GC::Function<void(Optional<JS::Value>)>> on_done, JS::Realm& realm, u64 size)
{
    if (reading.failed)
        return;
    reading.bytes_read += size;
    if (reading.bytes_read > reading.room) {
        reading.failed = true;
        (void)realm;
        on_done->function()(JS::js_null());
        return;
    }
    if (--reading.remaining == 0)
        on_done->function()({});
}

static void read_batch_bodies(JS::Realm& realm, GC::Ref<GC::HeapVector<GC::Ref<CacheBatchOperation>>> operations, u64 room,
    GC::Ref<GC::Function<void(Optional<JS::Value> error)>> on_done)
{
    auto reading = adopt_ref(*new BatchBodyReading);
    reading->room = room;

    GC::RootVector<GC::Ref<CacheBatchOperation>> to_read;
    for (auto operation : operations->elements()) {
        if (operation->type != CacheBatchOperation::Type::Put || !operation->response || operation->body_bytes.has_value())
            continue;
        if (auto source = operation->response->body_source(); source.has_value()) {
            operation->body_bytes = MUST(ByteBuffer::copy(source->bytes()));
            continue;
        }
        if (!operation->response->body()) {
            operation->body_bytes = ByteBuffer {};
            continue;
        }
        to_read.append(operation);
    }

    u64 known = 0;
    for (auto operation : operations->elements()) {
        if (operation->body_bytes.has_value())
            known += operation->body_bytes->size();
    }
    reading->remaining = to_read.size() + 1;
    for (auto operation : to_read) {
        // NB: A copy is read, as the cache keeps the response itself readable.
        auto copy = operation->response->clone(realm);
        auto on_read = GC::create_function(GC::Heap::the(), GC::captures(operation, on_done, realm, reading), [](auto& operation, auto& on_done, auto& realm, auto& reading, ByteBuffer bytes) {
            auto size = bytes.size();
            operation->body_bytes = move(bytes);
            finish_batch_body(*reading, on_done, realm, size);
        });
        auto on_error = GC::create_function(GC::Heap::the(), GC::captures(on_done, reading), [](auto& on_done, auto& reading, JS::Value error) {
            if (reading->failed)
                return;
            reading->failed = true;
            on_done->function()(error.is_null() ? JS::js_undefined() : error);
        });
        copy->body()->fully_read(realm, on_read, on_error, GC::Ref { realm.global_object() });
    }
    finish_batch_body(*reading, on_done, realm, known);
}

struct AddAllAbort : public RefCounted<AddAllAbort> {
    GC_HOLDS_NO_CELL_EDGES;
    bool aborted { false };
};

void Cache::add_all(JS::Realm& realm, ReadonlySpan<Fetch::RequestInfo> requests, GC::Ref<WebIDL::Promise> promise)
{
    auto abort_state = adopt_ref(*new AddAllAbort);

    // 1. Let responsePromises be an empty list.
    auto response_promises = GC::Heap::the().allocate<GC::HeapVector<GC::Ref<WebIDL::Promise>>>();

    // 2. Let requestList be an empty list.
    Vector<NonnullRefPtr<Fetch::Infrastructure::Request>> request_list;

    // 3. For each request whose type is Request in requests:
    for (auto const& request_info : requests) {
        if (auto const* request = request_info.get_pointer<GC::Ref<Fetch::Request>>()) {
            // 1. Let r be request’s request.
            auto inner_request = (*request)->request();

            // 2. If r’s url’s scheme is not one of "http" and "https", or r’s method is not `GET`, return a promise
            //    rejected with a TypeError.
            if (!inner_request->url().scheme().is_one_of("http"sv, "https"sv) || inner_request->method() != "GET"sv) {
                WebIDL::reject_promise(promise, JS::TypeError::create(realm, "Request must be a GET request with an HTTP(S) URL"sv));
                return;
            }
        }
    }

    // 4. Let fetchControllers be a list of fetch controllers.
    auto fetch_controllers = GC::Heap::the().allocate<GC::HeapVector<GC::Ref<Fetch::Infrastructure::FetchController>>>();

    // 5. For each request in requests:
    for (auto const& request_info : requests) {
        // 1. Let r be the associated request of the result of invoking the initial value of Request as constructor with
        //    request as its argument. If this throws an exception, return a promise rejected with that exception.
        auto result = Fetch::Request::create_with_settings(HTML::principal_realm_settings_object(realm), request_info);
        if (result.is_error()) {
            WebIDL::reject_promise_with_exception(promise, result.release_error());
            return;
        }

        auto request_object = result.release_value();
        auto inner_request = request_object->request();

        // AD-HOC: The signal of the request ends its fetch, as it does for fetch() and in other browsers; an aborted
        //         one rejects the whole operation.
        if (request_object->signal()->aborted()) {
            for (auto fetch_controller : fetch_controllers->elements())
                fetch_controller->abort(realm, {});
            WebIDL::reject_promise(promise, request_object->signal()->reason());
            return;
        }

        // 2. If r’s url’s scheme is not one of "http" and "https", then:
        if (!inner_request->url().scheme().is_one_of("http"sv, "https"sv)) {
            // 1. For each fetchController of fetchControllers, abort fetchController.
            for (auto fetch_controller : fetch_controllers->elements())
                fetch_controller->abort(realm, {});

            // 2. Return a promise rejected with a TypeError.
            WebIDL::reject_promise(promise, JS::TypeError::create(realm, "Request must have an HTTP(S) URL"sv));
            return;
        }

        // 3. If r’s client’s global object is a ServiceWorkerGlobalScope object, set request’s service-workers mode to "none".
        auto client = Fetch::Fetching::resolve_client(inner_request);
        if (Bindings::service_worker_global_scope_from_global_object(client->global_object()))
            inner_request->set_service_workers_mode(Fetch::Infrastructure::Request::ServiceWorkersMode::None);

        // 4. Add r to requestList.
        request_list.append(inner_request);

        // 5. Let responsePromise be a new promise.
        auto response_promise = WebIDL::create_promise(realm);

        // 6. Run the following substeps in parallel:
        Platform::EventLoopPlugin::the().deferred_invoke(GC::create_function(GC::Heap::the(), GC::captures(realm, fetch_controllers, inner_request, response_promise, request_object, promise, abort_state), [](auto& realm, auto& fetch_controllers, auto& inner_request, auto& response_promise, auto& request_object, auto& promise, auto& abort_state) {
            if (request_object->signal()->aborted()) {
                HTML::TemporaryExecutionContext context { realm, HTML::TemporaryExecutionContext::CallbacksEnabled::Yes };
                WebIDL::reject_promise(response_promise, request_object->signal()->reason());
                return;
            }

            // * Append the result of fetching r.
            Fetch::Infrastructure::FetchAlgorithms::Input fetch_algorithms_input { Fetch::Engine::BodyIntent::DeliverStreamToConsumerAgent };

            // * To processResponse for response, run these substeps:
            fetch_algorithms_input.process_response = GC::create_function(GC::Heap::the(), GC::captures(realm, fetch_controllers, response_promise), [](auto& realm, auto& fetch_controllers, auto& response_promise, GC::Ref<Fetch::Infrastructure::ResponseView> response) {
                HTML::TemporaryExecutionContext context { realm, HTML::TemporaryExecutionContext::CallbacksEnabled::Yes };
                bool did_reject_promise = false;

                // 1. If response’s type is "error", or response’s status is not an ok status or is 206, reject
                //    responsePromise with a TypeError.
                auto status = response->status();
                if (response->type() == Fetch::Infrastructure::Response::Type::Error || !Fetch::Infrastructure::is_ok_status(status) || status == 206) {
                    WebIDL::reject_promise(response_promise, JS::TypeError::create(realm, "Fetch request failed"_utf16));
                    did_reject_promise = true;
                }
                // 2. Else if response’s header list contains a header named `Vary`, then:
                else if (response->header_list()->contains("Vary"sv)) {
                    // 1. Let fieldValues be the list containing the elements corresponding to the field-values of the
                    //    Vary header.
                    // 2. For each fieldValue of fieldValues:
                    response->header_list()->for_each_vary_header([&](StringView field_value) {
                        // 1. If fieldValue matches "*", then:
                        if (field_value == "*"sv) {
                            // 1. Reject responsePromise with a TypeError.
                            WebIDL::reject_promise(response_promise, JS::TypeError::create(realm, "Vary '*' is not supported"_utf16));
                            did_reject_promise = true;

                            // 2. For each fetchController of fetchControllers, abort fetchController.
                            for (auto fetch_controller : fetch_controllers->elements())
                                fetch_controller->abort(realm, {});

                            // 3. Abort these steps.
                            return IterationDecision::Break;
                        }

                        return IterationDecision::Continue;
                    });
                }

                if (did_reject_promise)
                    return;

                // * To processResponseEndOfBody for response, run these substeps:
                // FIXME: Spec issue? processResponseEndOfBody is not invoked until the response's body is read, but
                //        doing so here locks the body's stream, thus cloning the response during batch operations fails.
                //        So we resolve the pending promise here, which seems to work fine.

                // 1. If response’s aborted flag is set, reject responsePromise with an "AbortError" DOMException and
                //    abort these steps.
                if (response->aborted()) {
                    WebIDL::reject_promise(response_promise, WebIDL::AbortError::create("Fetch request was aborted"_utf16));
                    return;
                }

                // 2. Resolve responsePromise with response.
                WebIDL::resolve_promise(response_promise, response);
            });

            auto fetch_controller = Fetch::Fetching::fetch(realm, inner_request, Fetch::Infrastructure::FetchAlgorithms::create(move(fetch_algorithms_input)));
            fetch_controllers->elements().append(fetch_controller);
            // NB: Aborting the fetch also ends the reading of a body for the cache.
            //     A response that arrived already is not put into the cache, and the operation rejects at once.
            (void)request_object->signal()->add_abort_algorithm(GC::create_function(GC::Heap::the(), GC::captures(realm, fetch_controllers, response_promise, request_object, promise, abort_state), [](auto& realm, auto& fetch_controllers, auto& response_promise, auto& request_object, auto& promise, auto& abort_state) {
                auto reason = request_object->signal()->reason();
                abort_state->aborted = true;
                for (auto fetch_controller : fetch_controllers->elements())
                    fetch_controller->abort(realm, reason);
                HTML::TemporaryExecutionContext context { realm, HTML::TemporaryExecutionContext::CallbacksEnabled::Yes };
                WebIDL::reject_promise(response_promise, reason);
                WebIDL::reject_promise(promise, reason);
            }));

            // Note: The cache commit is allowed when the response’s body is fully received.
        }));

        // 7. Add responsePromise to responsePromises.
        response_promises->elements().append(response_promise);
    }

    // 6. Let p be the result of getting a promise to wait for all of responsePromises.
    // NB: There is no p: resolving a promise with the array of responses would look up "then" on it, which a page can
    //     define for all arrays, and hand the page responses that are no JavaScript objects.

    // 7. Return the result of reacting to p with a fulfillment handler that, when called with argument responses, performs the following substeps:
    WebIDL::wait_for_all(realm, response_promises->elements(),
        GC::create_function(GC::Heap::the(), GC::captures(*this, realm, move(request_list), promise, fetch_controllers, abort_state), [](auto& self, auto& realm, auto& request_list, auto& promise, auto& fetch_controllers, auto& abort_state, Vector<JS::Value> const& responses) {
            if (abort_state->aborted)
                return;
            HTML::TemporaryExecutionContext context { realm };

            // 1. Let operations be an empty list.
            auto operations = GC::Heap::the().allocate<GC::HeapVector<GC::Ref<CacheBatchOperation>>>();

            // 2. Let index be zero.
            // 3. For each response in responses:
            for (size_t index = 0; index < responses.size(); ++index) {
                auto& response = as<Fetch::Infrastructure::ResponseView>(responses[index].as_cell());

                // 1. Let operation be a cache batch operation.
                auto operation = GC::Heap::the().allocate<CacheBatchOperation>(
                    // 2. Set operation’s type to "put".
                    CacheBatchOperation::Type::Put,
                    // 3. Set operation’s request to requestList[index].
                    request_list[index],
                    // 4. Set operation’s response to response.
                    response);

                // 5. Append operation to operations.
                operations->elements().append(operation);

                // 6. Increment index by one.
            }

            // NB: The cache commit is allowed when the responses' bodies are fully received, see read_batch_bodies().
            auto on_bodies_read = GC::create_function(GC::Heap::the(), GC::captures(self, realm, operations, promise, fetch_controllers, abort_state), [](auto& self, auto& realm, auto& operations, auto& promise, auto& fetch_controllers, auto& abort_state, Optional<JS::Value> error) {
                if (abort_state->aborted)
                    return;
                if (error.has_value()) {
                    for (auto fetch_controller : fetch_controllers->elements())
                        fetch_controller->abort(realm, {});
                    HTML::TemporaryExecutionContext context { realm };
                    // NB: Null stands for bodies that did not fit.
                    if (error->is_null())
                        WebIDL::reject_promise(promise, WebIDL::QuotaExceededError::create("The caches of this site are full"_utf16));
                    else
                        WebIDL::reject_promise(promise, *error);
                    return;
                }
                self.run_batch_and_settle(realm, operations, promise);
            });
            read_batch_bodies(realm, operations, self.room_in_caches(), on_bodies_read);
        }),
        GC::create_function(GC::Heap::the(), GC::captures(promise), [](auto& promise, JS::Value reason) {
            WebIDL::reject_promise(promise, reason);
        }));
}

static GC::Ptr<Fetch::Infrastructure::ResponseView> opaque_internal_response(Fetch::Infrastructure::ResponseView& response)
{
    if (response.type() != Fetch::Infrastructure::Response::Type::Opaque || !as_if<Fetch::Infrastructure::FilteredResponse>(*response.record()))
        return nullptr;
    return response.unsafe_response();
}

// The rest of put(), once the body of the response was read.
void Cache::settle_put(JS::Realm& realm, GC::Ref<GC::HeapVector<GC::Ref<CacheBatchOperation>>> operations, GC::Ref<WebIDL::Promise> promise)
{
    auto& operation = operations->elements().first();
    if (operation->body_bytes.has_value() && operation->body_bytes->size() > room_in_caches()) {
        WebIDL::reject_promise(promise, WebIDL::QuotaExceededError::create("The caches of this site are full"_utf16));
        return;
    }

    // 2. Return cacheJobPromise and run these steps in parallel:
    run_batch_and_settle(realm, operations, promise);
}

u64 Cache::room_in_caches() const
{
    auto usage = m_cache_storage ? m_cache_storage->usage_in_bytes() : 0;
    return usage >= CacheStorage::quota_in_bytes ? 0 : CacheStorage::quota_in_bytes - usage;
}

// The steps of addAll() and put() that run Batch Cache Operations in parallel and settle cacheJobPromise.
void Cache::run_batch_and_settle(JS::Realm& realm, GC::Ref<GC::HeapVector<GC::Ref<CacheBatchOperation>>> operations, GC::Ref<WebIDL::Promise> promise)
{
    // 1. Let cacheJobPromise be a new promise.
    // 2. Run the following substeps in parallel:
    Platform::EventLoopPlugin::the().deferred_invoke(GC::create_function(GC::Heap::the(), GC::captures(*this, realm, operations, promise), [](auto& self, auto& realm, auto& operations, auto& promise) {
        // 1. Let errorData be null.
        // 2. Invoke Batch Cache Operations with operations. If this throws an exception, set errorData to the
        //    exception.
        auto error_data = self.batch_cache_operations(realm, operations);

        // 3. Queue a task, on cacheJobPromise’s relevant settings object’s responsible event loop using the DOM
        //    manipulation task source, to perform the following substeps:
        HTML::queue_a_task(
            HTML::Task::Source::DOMManipulation,
            HTML::relevant_settings_object(promise->promise()).responsible_event_loop(),
            {},
            GC::create_function(GC::Heap::the(), GC::captures(realm, promise, move(error_data)), [](auto& realm, auto& promise, auto& error_data) {
                HTML::TemporaryExecutionContext context { realm, HTML::TemporaryExecutionContext::CallbacksEnabled::Yes };

                // 1. If errorData is null, resolve cacheJobPromise with undefined.
                if (!error_data.is_error())
                    WebIDL::resolve_promise(promise);
                // 2. Else, reject cacheJobPromise with a new exception with errorData, in realm.
                else
                    WebIDL::reject_promise_with_exception(promise, error_data.release_error());
            }));
    }));
}

// https://w3c.github.io/ServiceWorker/#cache-put
void Cache::put(JS::Realm& realm, Fetch::RequestInfo request, GC::Ref<Fetch::Response> response, GC::Ref<WebIDL::Promise> promise)
{
    // 1. Let innerRequest be null.
    RefPtr<Fetch::Infrastructure::Request> inner_request;

    auto request_result = request.visit(
        // 2. If request is a Request object, then set innerRequest to request’s request.
        [&](GC::Ref<Fetch::Request> request) -> WebIDL::ExceptionOr<void> {
            inner_request = request->request();
            return {};
        },
        // 3. Else:
        [&](Utf16String const& request) -> WebIDL::ExceptionOr<void> {
            // 1. Let requestObj be the result of invoking Request’s constructor with request as its argument. If this
            //    throws an exception, return a promise rejected with exception.
            auto request_object = Fetch::Request::create_with_settings(HTML::principal_realm_settings_object(realm), request);
            if (request_object.is_error()) {
                WebIDL::reject_promise_with_exception(promise, request_object.release_error());
                return {};
            }

            inner_request = request_object.value()->request();
            return {};
        });

    if (request_result.is_error()) {
        WebIDL::reject_promise_with_exception(promise, request_result.release_error());
        return;
    }

    if (!inner_request)
        return;

    // 4. If innerRequest’s url’s scheme is not one of "http" and "https", or innerRequest’s method is not `GET`, return
    //    a promise rejected with a TypeError.
    if (!inner_request->url().scheme().is_one_of("http"sv, "https"sv) || inner_request->method() != "GET"sv) {
        WebIDL::reject_promise(promise, JS::TypeError::create(realm, "Request must be a GET request with an HTTP(S) URL"sv));
        return;
    }

    // 5. Let innerResponse be response’s response.
    auto inner_response = response->response();

    // 6. If innerResponse’s status is 206, return a promise rejected with a TypeError.
    if (inner_response->status() == 206) {
        WebIDL::reject_promise(promise, JS::TypeError::create(realm, "Partial responses are not supported"sv));
        return;
    }

    // 7. If innerResponse’s header list contains a header named `Vary`, then:
    //     1. Let fieldValues be the list containing the items corresponding to the Vary header’s field-values.
    //     2. For each fieldValue in fieldValues:
    bool found_vary_wildcard = false;

    inner_response->header_list()->for_each_vary_header([&](StringView field_value) {
        // 1. If fieldValue matches "*", return a promise rejected with a TypeError.
        found_vary_wildcard = field_value == "*"sv;
        return found_vary_wildcard ? IterationDecision::Break : IterationDecision::Continue;
    });

    if (found_vary_wildcard) {
        WebIDL::reject_promise(promise, JS::TypeError::create(realm, "Vary '*' is not supported"sv));
        return;
    }

    // 8. If innerResponse’s body is disturbed or locked, return a promise rejected with a TypeError.
    if (auto body = inner_response->body()) {
        if (auto stream = body->stream(); stream->is_disturbed() || stream->is_locked()) {
            WebIDL::reject_promise(promise, JS::TypeError::create(realm, "Response's body stream is disturbed or locked"sv));
            return;
        }
    }

    // 9. Let clonedResponse be a clone of innerResponse.
    auto cloned_response = inner_response->clone(realm);

    // 10. Let bodyReadPromise be a promise resolved with undefined.
    auto body_read_promise = WebIDL::create_resolved_promise(realm, JS::js_undefined());

    // 11. If innerResponse’s body is non-null, run these substeps:
    if (auto body = inner_response->body()) {
        // 1. Let stream be innerResponse’s body’s stream.
        auto stream = body->stream();

        // 2. Let reader be the result of getting a reader for stream.
        auto reader = MUST(stream->get_a_reader());

        // 3. Set bodyReadPromise to the result of reading all bytes from reader.
        body_read_promise = reader->read_all_bytes_deprecated();
    }

    // Note: This ensures that innerResponse’s body is locked, and we have a full buffered copy of the body in
    //       clonedResponse. An implementation could optimize by streaming directly to disk rather than memory.

    // 12. Let operations be an empty list.
    auto operations = GC::Heap::the().allocate<GC::HeapVector<GC::Ref<CacheBatchOperation>>>();

    // 13. Let operation be a cache batch operation.
    auto operation = GC::Heap::the().allocate<CacheBatchOperation>(
        // 14. Set operation’s type to "put".
        CacheBatchOperation::Type::Put,
        // 15. Set operation’s request to innerRequest.
        *inner_request,
        // 16. Set operation’s response to clonedResponse.
        cloned_response);

    // 17. Append operation to operations.
    operations->elements().append(operation);
    // 19. Return the result of the fulfillment of bodyReadPromise:
    WebIDL::react_to_promise(body_read_promise,
        GC::create_function(GC::Heap::the(), GC::captures(*this, realm, operations, promise), [](auto& self, auto& realm, auto& operations, auto& promise, JS::Value body) -> WebIDL::ExceptionOr<JS::Value> {
            HTML::TemporaryExecutionContext context { realm };

            // NB: The body was read in full, so the batch knows what the response takes up, and the profile need not
            //     read it once more to keep the response.
            auto& operation = operations->elements().first();
            if (body.is_object() && is<JS::ArrayBuffer>(body.as_object())) {
                auto const& array_buffer = static_cast<JS::ArrayBuffer const&>(body.as_object());
                if (auto bytes = array_buffer.copy_to_byte_buffer(); !bytes.is_error())
                    operation->body_bytes = bytes.release_value();
            } else if (!operation->response->body()) {
                // NB: The body of an opaque response is that of its internal response, which the profile keeps too.
                if (auto internal = opaque_internal_response(*operation->response); internal && internal->body()) {
                    auto copy = internal->clone(realm);
                    auto on_read = GC::create_function(GC::Heap::the(), GC::captures(self, realm, operations, promise), [](auto& self, auto& realm, auto& operations, auto& promise, ByteBuffer bytes) {
                        operations->elements().first()->body_bytes = move(bytes);
                        self.settle_put(realm, operations, promise);
                    });
                    auto on_error = GC::create_function(GC::Heap::the(), GC::captures(promise), [](auto& promise, JS::Value error) {
                        WebIDL::reject_promise(promise, error.is_null() ? JS::js_undefined() : error);
                    });
                    copy->body()->fully_read(realm, on_read, on_error, GC::Ref { realm.global_object() });
                    return JS::js_undefined();
                }
                operation->body_bytes = ByteBuffer {};
            }
            self.settle_put(realm, operations, promise);
            return JS::js_undefined();
        }),
        GC::create_function(GC::Heap::the(), GC::captures(promise), [](auto& promise, JS::Value reason) -> WebIDL::ExceptionOr<JS::Value> {
            WebIDL::reject_promise(promise, reason);
            return JS::js_undefined();
        }));
}

// https://w3c.github.io/ServiceWorker/#cache-delete
void Cache::delete_(JS::Realm& realm, Fetch::RequestInfo request, CacheQueryOptions options, GC::Ref<WebIDL::Promise> promise)
{
    // 1. Let r be null.
    RefPtr<Fetch::Infrastructure::Request> inner_request;
    bool completed_synchronously = false;

    auto result = request.visit(
        // 2. If request is a Request object, then:
        [&](GC::Ref<Fetch::Request> request) -> WebIDL::ExceptionOr<void> {
            // 1. Set r to request’s request.
            inner_request = request->request();

            // 2. If r’s method is not `GET` and options.ignoreMethod is false, return a promise resolved with false.
            if (inner_request->method() != "GET"sv && !options.ignore_method) {
                WebIDL::resolve_promise(promise, JS::Value { false });
                completed_synchronously = true;
                return {};
            }

            return {};
        },
        // 3. Else if request is a string, then:
        [&](Utf16String const& request) -> WebIDL::ExceptionOr<void> {
            // 1. Set r to the associated request of the result of invoking the initial value of Request as constructor
            //    with request as its argument. If this throws an exception, return a promise rejected with that
            //    exception.
            auto request_object = Fetch::Request::create_with_settings(HTML::principal_realm_settings_object(realm), request);
            if (request_object.is_error()) {
                WebIDL::reject_promise_with_exception(promise, request_object.release_error());
                return {};
            }

            inner_request = request_object.value()->request();
            return {};
        });

    if (result.is_error()) {
        WebIDL::reject_promise_with_exception(promise, result.release_error());
        return;
    }

    if (completed_synchronously || !inner_request)
        return;

    // 4. Let operations be an empty list.
    auto operations = GC::Heap::the().allocate<GC::HeapVector<GC::Ref<CacheBatchOperation>>>();

    // 5. Let operation be a cache batch operation.
    auto operation = GC::Heap::the().allocate<CacheBatchOperation>(
        // 6. Set operation’s type to "delete".
        CacheBatchOperation::Type::Delete,
        // 7. Set operation’s request to r.
        *inner_request,
        nullptr,
        // 8. Set operation’s options to options.
        options);

    // 9. Append operation to operations.
    operations->elements().append(operation);
    // 12. Run the following substeps in parallel:
    Platform::EventLoopPlugin::the().deferred_invoke(GC::create_function(GC::Heap::the(), GC::captures(*this, realm, operations, promise), [](auto& self, auto& realm, auto& operations, auto& promise) {
        // 1. Let errorData be null.
        // 2. Let requestResponses be the result of running Batch Cache Operations with operations. If this throws an
        //    exception, set errorData to the exception.
        auto error_data = self.batch_cache_operations(realm, operations);

        // 3. Queue a task, on cacheJobPromise’s relevant settings object’s responsible event loop using the DOM
        //    manipulation task source, to perform the following substeps:
        HTML::queue_a_task(
            HTML::Task::Source::DOMManipulation,
            HTML::relevant_settings_object(promise->promise()).responsible_event_loop(),
            {},
            GC::create_function(GC::Heap::the(), GC::captures(realm, promise, move(error_data)), [](auto& realm, auto& promise, auto& error_data) {
                HTML::TemporaryExecutionContext context { realm, HTML::TemporaryExecutionContext::CallbacksEnabled::Yes };

                // 1. If errorData is null, then:
                if (!error_data.is_error()) {
                    // 1. If requestResponses is not empty, resolve cacheJobPromise with true.
                    // 2. Else, resolve cacheJobPromise with false.
                    WebIDL::resolve_promise(promise, JS::Value { error_data.value() });
                }
                // 2. Else, reject cacheJobPromise with a new exception with errorData, in realm.
                else {
                    WebIDL::reject_promise_with_exception(promise, error_data.release_error());
                }
            }));
    }));
}

// https://w3c.github.io/ServiceWorker/#cache-keys
void Cache::keys(JS::Realm& realm, Optional<Fetch::RequestInfo> request, CacheQueryOptions options, GC::Ref<WebIDL::Promise> promise)
{
    // 1. Let r be null.
    RefPtr<Fetch::Infrastructure::Request> inner_request;
    bool completed_synchronously = false;

    // 2. If the optional argument request is not omitted, then:
    if (request.has_value()) {
        auto result = request->visit(
            // 1. If request is a Request object, then:
            [&](GC::Ref<Fetch::Request> request) -> WebIDL::ExceptionOr<void> {
                // 1. Set r to request’s request.
                inner_request = request->request();

                // 2. If r’s method is not `GET` and options.ignoreMethod is false, return a promise resolved with an
                //    empty array.
                if (inner_request->method() != "GET"sv && !options.ignore_method) {
                    WebIDL::resolve_promise(promise, MUST(JS::Array::create(realm, 0)));
                    completed_synchronously = true;
                    return {};
                }

                return {};
            },
            // 2. Else if request is a string, then:
            [&](Utf16String const& request) -> WebIDL::ExceptionOr<void> {
                // 1. Set r to the associated request of the result of invoking the initial value of Request as
                //    constructor with request as its argument. If this throws an exception, return a promise rejected
                //    with that exception.
                auto request_object = Fetch::Request::create_with_settings(HTML::principal_realm_settings_object(realm), request);
                if (request_object.is_error()) {
                    WebIDL::reject_promise_with_exception(promise, request_object.release_error());
                    return {};
                }

                inner_request = request_object.value()->request();
                return {};
            });

        if (result.is_error()) {
            WebIDL::reject_promise_with_exception(promise, result.release_error());
            return;
        }

        if (completed_synchronously || !inner_request)
            return;
    }

    // 5. Run these substeps in parallel:
    Platform::EventLoopPlugin::the().deferred_invoke(GC::create_function(GC::Heap::the(), GC::captures(*this, realm, inner_request, promise, move(request), options), [](auto& self, auto& realm, auto& inner_request, auto& promise, auto& request, auto& options) {
        // 1. Let requests be an empty list.
        Vector<NonnullRefPtr<Fetch::Infrastructure::Request>> requests;

        // 2. If the optional argument request is omitted, then:
        if (!request.has_value()) {
            // 1. For each requestResponse of the relevant request response list:
            for (auto& request_response : self.m_request_response_list->elements()) {
                // 1. Add requestResponse’s request to requests.
                requests.append(request_response->request);
            }
        }
        // 3. Else:
        else {
            // 1. Let requestResponses be the result of running Query Cache with r and options.
            // NB: Only the requests are used, so we copy them below. Copying the responses would tee their bodies.
            auto request_responses = self.query_cache(realm, *inner_request, options, {}, CloneCache::No);

            // 2. For each requestResponse of requestResponses:
            for (auto request_response : request_responses->elements()) {
                // 1. Add requestResponse’s request to requests.
                requests.append(request_response->request->clone());
            }
        }

        // 4. Queue a task, on promise’s relevant settings object’s responsible event loop using the DOM manipulation
        //    task source, to perform the following steps:
        HTML::queue_a_task(
            HTML::Task::Source::DOMManipulation,
            HTML::relevant_settings_object(promise->promise()).responsible_event_loop(),
            {},
            GC::create_function(GC::Heap::the(), GC::captures(realm, promise, move(requests)), [](auto& realm, auto& promise, auto& requests) {
                HTML::TemporaryExecutionContext context { realm, HTML::TemporaryExecutionContext::CallbacksEnabled::Yes };

                resolve_cache_request_list(realm, promise, requests);
            }));
    }));
}

// https://w3c.github.io/ServiceWorker/#request-matches-cached-item-algorithm
static bool request_matches_cached_item(
    NonnullRefPtr<Fetch::Infrastructure::Request> request_query,
    NonnullRefPtr<Fetch::Infrastructure::Request> request,
    GC::Ptr<Fetch::Infrastructure::ResponseView> response,
    CacheQueryOptions options)
{
    // 1. If options["ignoreMethod"] is false and request’s method is not `GET`, return false.
    if (!options.ignore_method && request->method() != "GET"sv)
        return false;

    // 2. Let queryURL be requestQuery’s url.
    auto query_url = request_query->url();

    // 3. Let cachedURL be request’s url.
    auto cached_url = request->url();

    // 4. If options["ignoreSearch"] is true, then:
    if (options.ignore_search) {
        // 1. Set cachedURL’s query to the empty string.
        cached_url.set_query(""sv);

        // 2. Set queryURL’s query to the empty string.
        query_url.set_query(""sv);
    }

    // 5. If queryURL does not equal cachedURL with the exclude fragment flag set, then return false.
    if (!query_url.equals(cached_url, URL::ExcludeFragment::Yes))
        return false;

    // 6. If response is null, options["ignoreVary"] is true, or response’s header list does not contain `Vary`, then
    //    return true.
    if (!response || options.ignore_vary || !response->header_list()->contains("Vary"sv))
        return true;

    // 7. Let fieldValues be the list containing the elements corresponding to the field-values of the Vary header for
    //    the value of the header with name `Vary`.
    // 8. For each fieldValue in fieldValues:
    bool matches = true;

    response->header_list()->for_each_vary_header([&](StringView field_value) {
        // 1. If fieldValue matches "*", or the combined value given fieldValue and request’s header list does not match
        //    the combined value given fieldValue and requestQuery’s header list, then return false.
        if (field_value == "*"sv || request->header_list()->get(field_value) != request_query->header_list()->get(field_value)) {
            matches = false;
            return IterationDecision::Break;
        }
        return IterationDecision::Continue;
    });

    // 9. Return true.
    return matches;
}

// https://w3c.github.io/ServiceWorker/#query-cache-algorithm
GC::Ref<RequestResponseList> Cache::query_cache(JS::Realm& realm, NonnullRefPtr<Fetch::Infrastructure::Request> request_query, CacheQueryOptions options, GC::Ptr<RequestResponseList> target_storage, CloneCache clone_cache)
{
    // 1. Let resultList be an empty list.
    auto result_list = GC::Heap::the().allocate<RequestResponseList>();

    // 2. Let storage be null.
    // 3. If the optional argument targetStorage is omitted, set storage to the relevant request response list.
    // 4. Else, set storage to targetStorage.
    auto& storage = target_storage ? *target_storage : *m_request_response_list;

    // 5. For each requestResponse of storage:
    for (auto request_response : storage.elements()) {
        // 1. Let cachedRequest be requestResponse’s request.
        auto cached_request = request_response->request;

        // 2. Let cachedResponse be requestResponse’s response.
        auto cached_response = request_response->response;

        // 3. If Request Matches Cached Item with requestQuery, cachedRequest, cachedResponse, and options returns true, then:
        if (request_matches_cached_item(request_query, cached_request, cached_response, options)) {
            // AD-HOC: Not all callers actually need a copy. In Batch Cache Operations, it becomes much easier to remove
            //         matching items from the cache if we can do a pointer comparison.
            if (clone_cache == CloneCache::No) {
                result_list->elements().append(request_response);
                continue;
            }

            // 1. Let requestCopy be a copy of cachedRequest.
            auto request_copy = cached_request->clone();

            // 2. Let responseCopy be a copy of cachedResponse.
            auto response_copy = cached_response->clone(realm);

            // 3. Add requestCopy/responseCopy to resultList.
            result_list->elements().append(GC::Heap::the().allocate<RequestResponse>(request_copy, response_copy));
        }
    }

    // 6. Return resultList.
    return result_list;
}

// https://w3c.github.io/ServiceWorker/#batch-cache-operations-algorithm
WebIDL::ExceptionOr<bool> Cache::batch_cache_operations(JS::Realm& realm, GC::Ref<GC::HeapVector<GC::Ref<CacheBatchOperation>>> operations)
{
    // 1. Let cache be the relevant request response list.
    auto cache = m_request_response_list;

    // 2. Let backupCache be a new request response list that is a copy of cache.
    // NB: This copies the list, not its items. The operations below only add and remove items, so restoring the list
    //     undoes them, and cloning the responses would tee the body of every cached response on every operation.
    auto backup_cache = GC::Heap::the().allocate<RequestResponseList>();
    backup_cache->elements().extend(cache->elements());

    // 3. Let addedItems be an empty list.
    auto added_items = GC::Heap::the().allocate<RequestResponseList>();

    // 4. Try running the following substeps atomically:
    auto result = [&]() -> WebIDL::ExceptionOr<bool> {
        // 1. Let resultList be an empty list.
        // NB: This result list is unused, only Cache.delete needs to know if there were any results.
        bool removed_any_items = false;

        auto remove_items_from_cache = [&](auto request_responses) {
            removed_any_items |= cache->elements().remove_all_matching([&](GC::Ref<RequestResponse> request_response) {
                return request_responses->elements().contains_slow(request_response);
            });
        };

        // 2. For each operation in operations:
        for (auto operation : operations->elements()) {
            // 1. If operation’s type matches neither "delete" nor "put", throw a TypeError.
            if (operation->type != CacheBatchOperation::Type::Delete && operation->type != CacheBatchOperation::Type::Put)
                return WebIDL::SimpleException { WebIDL::SimpleExceptionType::TypeError, "Batch operation type must be 'delete' or 'put'"_utf16 };

            // 2. If operation’s type matches "delete" and operation’s response is not null, throw a TypeError.
            if (operation->type == CacheBatchOperation::Type::Delete && operation->response)
                return WebIDL::SimpleException { WebIDL::SimpleExceptionType::TypeError, "Batch operations of type 'delete' must not have a response"_utf16 };

            // 3. If the result of running Query Cache with operation’s request, operation’s options, and addedItems is
            //    not empty, throw an "InvalidStateError" DOMException.
            if (!query_cache(realm, operation->request, operation->options, added_items, CloneCache::No)->elements().is_empty())
                return WebIDL::InvalidStateError::create("Batch operation requests must be unique"_utf16);

            // 4. Let requestResponses be an empty list.
            GC::Ptr<RequestResponseList> request_responses;

            // 5. If operation’s type matches "delete", then:
            if (operation->type == CacheBatchOperation::Type::Delete) {
                // 1. Set requestResponses to the result of running Query Cache with operation’s request and operation’s options.
                request_responses = query_cache(realm, operation->request, operation->options, {}, CloneCache::No);

                // 2. For each requestResponse in requestResponses:
                //     1. Remove the item whose value matches requestResponse from cache.
                remove_items_from_cache(request_responses);
            }
            // 6. Else if operation’s type matches "put", then:
            else if (operation->type == CacheBatchOperation::Type::Put) {
                // 1. If operation’s response is null, throw a TypeError.
                if (!operation->response)
                    return WebIDL::SimpleException { WebIDL::SimpleExceptionType::TypeError, "Batch operations of type 'put' must have a response"_utf16 };

                // 2. Let r be operation’s request’s associated request.
                auto request = operation->request;

                // 3. If r’s url’s scheme is not one of "http" and "https", throw a TypeError.
                if (!request->url().scheme().is_one_of("http"sv, "https"sv))
                    return WebIDL::SimpleException { WebIDL::SimpleExceptionType::TypeError, "Request must be a GET request with an HTTP(S) URL"_utf16 };

                // 4. If r’s method is not `GET`, throw a TypeError.
                if (request->method() != "GET"sv)
                    return WebIDL::SimpleException { WebIDL::SimpleExceptionType::TypeError, "Request must be a GET request with an HTTP(S) URL"_utf16 };

                // 5. If operation’s options is not null, throw a TypeError.
                // FIXME: Spec issue: No other part of the spec indicates that options may be created as null.

                // 6. Set requestResponses to the result of running Query Cache with operation’s request.
                request_responses = query_cache(realm, operation->request, {}, {}, CloneCache::No);

                // 7. For each requestResponse of requestResponses:
                //     1. Remove the item whose value matches requestResponse from cache.
                remove_items_from_cache(request_responses);

                // 8. Append operation’s request/operation’s response to cache.
                operation->response->record()->mark_as_from_cache_storage();
                auto item = GC::Heap::the().allocate<RequestResponse>(operation->request, *operation->response);
                item->body_bytes = move(operation->body_bytes);
                cache->elements().append(item);

                // 9. If the cache write operation in the previous two steps failed due to exceeding the granted quota
                //    limit, throw a QuotaExceededError.
                // NB: A site may keep up to a gigabyte in its caches, so that one site cannot fill the disk.
                if (m_cache_storage && m_cache_storage->usage_in_bytes() > CacheStorage::quota_in_bytes)
                    return WebIDL::QuotaExceededError::create("The caches of this site are full"_utf16);

                // 10. Append operation’s request/operation’s response to addedItems.
                added_items->elements().append(GC::Heap::the().allocate<RequestResponse>(operation->request, *operation->response));
            }

            // 7. Append operation’s request/operation’s response to resultList.
        }

        // 3. Return resultList.
        return removed_any_items;
    }();

    // The profile keeps the cache as it is now, once the bodies of its new responses are read.
    if (!result.is_error() && m_cache_storage)
        m_cache_storage->cache_did_change(realm, cache);

    // 5. And then, if an exception was thrown, then:
    if (result.is_error()) {
        // 1. Remove all the items from the relevant request response list.
        // 2. For each requestResponse of backupCache:
        //     1. Append requestResponse to the relevant request response list.
        // NB: The list is shared with every other Cache object for this cache, so restore it in place.
        cache->elements().clear();
        cache->elements().extend(backup_cache->elements());

        // 3. Throw the exception.
        return result.release_error();

        // Note: When an exception is thrown, the implementation does undo (roll back) any changes made to the cache
        //       storage during the batch operation job.
    }

    return result.release_value();
}

void CacheBatchOperation::visit_edges(Visitor& visitor)
{
    Base::visit_edges(visitor);
    visitor.visit(response);
}

}
