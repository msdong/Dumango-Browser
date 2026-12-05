/*
 * Copyright (c) 2024, Andrew Kaster <andrew@ladybird.org>
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/HashMap.h>
#include <AK/Mutex.h>
#include <AK/Hex.h>
#include <AK/NeverDestroyed.h>
#include <AK/NonnullOwnPtr.h>
#include <AK/RefCounted.h>
#include <LibCrypto/Hash/Hash.h>
#include <LibGC/Heap.h>
#include <LibJS/Runtime/VM.h>
#include <LibTextCodec/Decoder.h>
#include <LibURL/URL.h>
#include <LibWeb/DOMURL/DOMURL.h>
#include <LibWeb/Fetch/Fetching/Fetching.h>
#include <LibWeb/Fetch/Infrastructure/FetchController.h>
#include <LibWeb/Fetch/Infrastructure/HTTP/MIME.h>
#include <LibWebCommon/Fetch/Infrastructure/HTTP/Statuses.h>
#include <LibWeb/Fetch/Response.h>
#include <LibWeb/HTML/Scripting/ClassicScript.h>
#include <LibWeb/HTML/Scripting/Environments.h>
#include <LibWeb/HTML/Scripting/Fetching.h>
#include <LibWeb/HTML/Scripting/ModuleMap.h>
#include <LibWeb/HTML/Scripting/ModuleScript.h>
#include <LibWeb/HTML/Scripting/Script.h>
#include <LibWeb/HTML/Scripting/TemporaryExecutionContext.h>
#include <LibWeb/Bindings/WrapperWorld.h>
#include <LibWeb/DOM/Event.h>
#include <LibWeb/HTML/EventLoop/EventLoop.h>
#include <LibWeb/HTML/EventNames.h>
#include <LibWeb/HTML/MessagePort.h>
#include <LibWeb/HTML/WorkerAgentParent.h>
#include <LibWeb/ServiceWorker/EventNames.h>
#include <LibWeb/ServiceWorker/FetchEventData.h>
#include <LibWeb/HTML/LocalNavigable.h>
#include <LibWeb/StorageAPI/StorageKey.h>
#include <LibWeb/DOM/Document.h>
#include <LibWeb/HTML/Navigator.h>
#include <LibWeb/HTML/Window.h>
#include <LibWeb/ServiceWorker/Job.h>
#include <LibWeb/ServiceWorker/ServiceWorker.h>
#include <LibWeb/ServiceWorker/ServiceWorkerContainer.h>
#include <LibWeb/ServiceWorker/ServiceWorkerRegistration.h>
#include <LibWeb/ServiceWorker/Registration.h>
#include <LibWeb/WebIDL/Promise.h>
#include <LibWebCommon/SecureContexts/AbstractOperations.h>

namespace Web::ServiceWorker {

static void run_job(JS::VM&, JobQueue&);
static void finish_job(JS::VM&, GC::Ref<Job>);
static void resolve_job_promise(GC::Ref<Job>, Optional<Registration const&>, JS::Value = JS::js_null());
template<typename Error>
static void reject_job_promise(GC::Ref<Job>, Utf16String message);
static void register_(JS::VM&, GC::Ref<Job>);
static void update(JS::VM&, GC::Ref<Job>);
static void unregister(JS::VM&, GC::Ref<Job>);
static bool run_service_worker(GC::Ref<Job>, ServiceWorkerRecord&);
static void install(JS::VM&, GC::Ref<Job>, NonnullRefPtr<ServiceWorkerRecord>, NonnullRefPtr<Registration>);
static void terminate_service_worker(ServiceWorkerRecord&);

GC_DEFINE_ALLOCATOR(Job);

// https://w3c.github.io/ServiceWorker/#create-job-algorithm
GC::Ref<Job> Job::create(Job::Type type, StorageAPI::StorageKey storage_key, URL::URL scope_url, URL::URL script_url, GC::Ptr<WebIDL::Promise> promise, GC::Ptr<HTML::EnvironmentSettingsObject> client)
{
    return GC::Heap::the().allocate<Job>(type, move(storage_key), move(scope_url), move(script_url), promise, client);
}

Job::Job(Job::Type type, StorageAPI::StorageKey storage_key, URL::URL scope_url, URL::URL script_url, GC::Ptr<WebIDL::Promise> promise, GC::Ptr<HTML::EnvironmentSettingsObject> client)
    : job_type(type)
    , storage_key(move(storage_key))
    , scope_url(move(scope_url))
    , script_url(move(script_url))
    , client(client)
    , job_promise(promise)
{
    // 8. If client is not null, set job’s referrer to client’s creation URL.
    if (client)
        referrer = client->creation_url;
}

Job::~Job() = default;

void Job::visit_edges(JS::Cell::Visitor& visitor)
{
    Base::visit_edges(visitor);

    visitor.visit(client);
    visitor.visit(job_promise);
    for (auto& job : list_of_equivalent_jobs)
        visitor.visit(job);
}

// FIXME: Does this need to be a 'user agent' level thing? Or can we have one per renderer process?
// https://w3c.github.io/ServiceWorker/#dfn-scope-to-job-queue-map
static HashMap<ByteString, NonnullOwnPtr<JobQueue>>& scope_to_job_queue_map()
{
    // NB: The jobs in here are cells of the agent that scheduled them.
    static thread_local NeverDestroyed<HashMap<ByteString, NonnullOwnPtr<JobQueue>>> map;
    return *map;
}

void forget_job_queues_of_this_agent()
{
    scope_to_job_queue_map().clear();
}

// https://w3c.github.io/ServiceWorker/#register-algorithm
static void register_(JS::VM& vm, GC::Ref<Job> job)
{
    auto script_origin = job->script_url.origin();
    auto scope_origin = job->scope_url.origin();
    auto referrer_origin = job->referrer->origin();

    // 1. If the result of running potentially trustworthy origin with the origin of job’s script url as the argument is Not Trusted, then:
    if (SecureContexts::Trustworthiness::NotTrustworthy == SecureContexts::is_origin_potentially_trustworthy(script_origin)) {
        // 1. Invoke Reject Job Promise with job and "SecurityError" DOMException.
        reject_job_promise<WebIDL::SecurityError>(job, "Service Worker registration has untrustworthy script origin"_utf16);

        // 2. Invoke Finish Job with job and abort these steps.
        finish_job(vm, job);
        return;
    }

    // 2. If job’s script url's origin and job’s referrer's origin are not same origin, then:
    if (!script_origin.is_same_origin(referrer_origin)) {
        // 1. Invoke Reject Job Promise with job and "SecurityError" DOMException.
        reject_job_promise<WebIDL::SecurityError>(job, "Service Worker registration has incompatible script and referrer origins"_utf16);

        // 2. Invoke Finish Job with job and abort these steps.
        finish_job(vm, job);
        return;
    }

    // 3. If job’s scope url's origin and job’s referrer's origin are not same origin, then:
    if (!scope_origin.is_same_origin(referrer_origin)) {
        // 1. Invoke Reject Job Promise with job and "SecurityError" DOMException.
        reject_job_promise<WebIDL::SecurityError>(job, "Service Worker registration has incompatible scope and referrer origins"_utf16);

        // 2. Invoke Finish Job with job and abort these steps.
        finish_job(vm, job);
        return;
    }

    // 4. Let registration be the result of running Get Registration given job’s storage key and job’s scope url.
    auto registration = Registration::get(job->storage_key, job->scope_url);

    // 5. If registration is not null, then:
    if (registration.has_value()) {
        // 1. Let newestWorker be the result of running the Get Newest Worker algorithm passing registration as the argument.
        auto* newest_worker = registration->newest_worker();

        // 2. If newestWorker is not null, job’s script url equals newestWorker’s script url,
        //    job’s worker type equals newestWorker’s type, and job’s update via cache mode's value equals registration’s update via cache mode, then:
        if (newest_worker != nullptr
            && job->script_url == newest_worker->script_url
            && job->worker_type == newest_worker->worker_type
            && job->update_via_cache == registration->update_via_cache()) {
            // 1. Invoke Resolve Job Promise with job and registration.
            resolve_job_promise(job, registration.value());

            // 2. Invoke Finish Job with job and abort these steps.
            finish_job(vm, job);
            return;
        }
    }
    // 6. Else:
    else {
        // 1. Invoke Set Registration algorithm with job’s storage key, job’s scope url, and job’s update via cache mode.
        Registration::set(job->storage_key, job->scope_url, job->update_via_cache);
    }

    // Invoke Update algorithm passing job as the argument.
    update(vm, job);
}

// Used to share internal Update algorithm state b/w fetch callbacks
class UpdateAlgorithmState : public JS::Cell {
    GC_CELL(UpdateAlgorithmState, JS::Cell);
    GC_DECLARE_ALLOCATOR(UpdateAlgorithmState);

public:
    static GC::Ref<UpdateAlgorithmState> create(Registration& registration, ServiceWorkerRecord* newest_worker)
    {
        return GC::Heap::the().allocate<UpdateAlgorithmState>(registration, newest_worker);
    }

    Registration& registration() const { return *m_registration; }
    ServiceWorkerRecord* newest_worker() const { return m_newest_worker; }

    OrderedHashMap<URL::URL, GC::Ref<Fetch::Infrastructure::ResponseView>>& updated_resource_map() { return m_map; }
    bool has_updated_resources() const { return m_has_updated_resources; }
    void set_has_updated_resources(bool b) { m_has_updated_resources = b; }

    // NB: The SHA-256 digest of the fetched top-level script's body, which stands in for its bytes in the
    //     byte-for-byte comparison of the Update algorithm.
    Optional<String> const& script_digest() const { return m_script_digest; }
    void set_script_digest(Optional<String> digest) { m_script_digest = move(digest); }
    Optional<ServiceWorkerScriptResource>& script_resource() { return m_script_resource; }

private:
    UpdateAlgorithmState(Registration& registration, ServiceWorkerRecord* newest_worker)
        : m_registration(registration)
        , m_newest_worker(newest_worker)
    {
    }

    virtual void visit_edges(JS::Cell::Visitor& visitor) override
    {
        Base::visit_edges(visitor);
        visitor.visit(m_map);
    }

    // NB: The registration and the newest worker are not GC-allocated. The fetch callbacks of the Update algorithm
    //     reach them through this state.
    NonnullRefPtr<Registration> m_registration;
    ServiceWorkerRecord* m_newest_worker { nullptr };
    OrderedHashMap<URL::URL, GC::Ref<Fetch::Infrastructure::ResponseView>> m_map;
    bool m_has_updated_resources { false };
    Optional<String> m_script_digest;
    Optional<ServiceWorkerScriptResource> m_script_resource;
};

GC_DEFINE_ALLOCATOR(UpdateAlgorithmState);

// NB: The result of the processResponse steps of a job's top-level script fetch, which the perform the fetch hook
//     waits for.
struct ProcessResponseCompletionResult : RefCounted<ProcessResponseCompletionResult> {
    void visit_edges(GC::Cell::Visitor& visitor) const
    {
        if (value.has_value())
            value->visit_edges(visitor);
    }

    Optional<WebIDL::ExceptionOr<void>> value;
};

// The consume-body steps of one of a job's script fetches. They run once: when the fetch consumes its body, or when it
// is stopped.
class ScriptFetchConsumeBody : public JS::Cell {
    GC_CELL(ScriptFetchConsumeBody, JS::Cell);
    GC_DECLARE_ALLOCATOR(ScriptFetchConsumeBody);

public:
    using Steps = GC::Function<Fetch::Infrastructure::FetchAlgorithms::ProcessResponseConsumeBodyFunction::FunctionType>;

    static GC::Ref<ScriptFetchConsumeBody> create(GC::Ref<Steps> steps)
    {
        return GC::Heap::the().allocate<ScriptFetchConsumeBody>(steps);
    }

    void run(GC::Ref<Fetch::Infrastructure::ResponseView> response, Fetch::Infrastructure::FetchAlgorithms::BodyBytes body_bytes)
    {
        if (auto steps = exchange(m_steps, nullptr))
            steps->function()(response, move(body_bytes));
    }

private:
    explicit ScriptFetchConsumeBody(GC::Ref<Steps> steps)
        : m_steps(steps)
    {
    }

    virtual void visit_edges(JS::Cell::Visitor& visitor) override
    {
        Base::visit_edges(visitor);
        visitor.visit(m_steps);
    }

    GC::Ptr<Steps> m_steps;
};

GC_DEFINE_ALLOCATOR(ScriptFetchConsumeBody);

static GC::Ref<Fetch::Infrastructure::FetchController> fetch_job_script(Job const& job, Fetch::Infrastructure::Request& request, Fetch::Infrastructure::FetchAlgorithms::Input fetch_algorithms_input, GC::Ref<ScriptFetchConsumeBody> consume_body)
{
    fetch_algorithms_input.process_response_consume_body = GC::create_function(GC::Heap::the(), GC::captures(consume_body), [](auto& consume_body, GC::Ref<Fetch::Infrastructure::ResponseView> response, Fetch::Infrastructure::FetchAlgorithms::BodyBytes body_bytes) {
        consume_body->run(response, move(body_bytes));
    });

    // FIXME: Soft-Update has no client
    auto& realm = job.client->realm();
    auto fetch_controller = Fetch::Fetching::fetch(realm, request, Fetch::Infrastructure::FetchAlgorithms::create(move(fetch_algorithms_input)));

    // AD-HOC: Stopping a fetch does not guarantee that its consume-body steps run, so the stop completes the script
    //         fetch as with a network error.
    fetch_controller->set_stop_steps(GC::create_function(realm.heap(), GC::captures(consume_body), [](auto& consume_body) {
        consume_body->run(Fetch::Infrastructure::ResponseView::network_error("Service Worker script fetch was stopped"_string), Empty {});
    }));
    return fetch_controller;
}

// https://w3c.github.io/ServiceWorker/#update-algorithm
static void update(JS::VM& vm, GC::Ref<Job> job)
{
    // 1. Let registration be the result of running Get Registration given job’s storage key and job’s scope url.
    auto registration = Registration::get(job->storage_key, job->scope_url);

    // 2. If registration is null, then:
    if (!registration.has_value()) {
        // 1. Invoke Reject Job Promise with job and TypeError.
        reject_job_promise<JS::TypeError>(job, "Service Worker registration not found on update"_utf16);

        // 2. Invoke Finish Job with job and abort these steps.
        finish_job(vm, job);
        return;
    }

    // 3. Let newestWorker be the result of running Get Newest Worker algorithm passing registration as the argument.
    auto* newest_worker = registration->newest_worker();

    // 4. If job’s job type is update, and newestWorker is not null and its script url does not equal job’s script url, then:
    if (job->job_type == Job::Type::Update && newest_worker != nullptr && newest_worker->script_url != job->script_url) {
        // 1. Invoke Reject Job Promise with job and TypeError.
        reject_job_promise<JS::TypeError>(job, "Service Worker script URL mismatch on update"_utf16);

        // 2. Invoke Finish Job with job and abort these steps.
        finish_job(vm, job);
        return;
    }

    // 5. Let hasUpdatedResources be false.
    // 6. Let updatedResourceMap be an ordered map where the keys are URLs and the values are responses.
    auto state = UpdateAlgorithmState::create(*registration, newest_worker);

    // Fetch time, with a few caveats:
    // - The spec says to use the 'to be created environment settings object for this service worker'
    // - Soft-Update has no client

    // To perform the fetch hook given request, run the following steps:
    HTML::PerformTheFetchHook perform_the_fetch_hook = GC::create_function(GC::Heap::the(), GC::captures(job, state), [](auto& job, auto& state, NonnullRefPtr<Fetch::Infrastructure::Request> request, HTML::TopLevelModule top_level, GC::Ref<ScriptFetchConsumeBody::Steps> process_custom_fetch_response) -> WebIDL::ExceptionOr<void> {
        auto& registration = state->registration();
        auto* newest_worker = state->newest_worker();

        // 1. Append `Service-Worker`/`script` to request’s header list.
        // Note: See https://w3c.github.io/ServiceWorker/#service-worker
        request->header_list()->append(HTTP::Header::isomorphic_encode("Service-Worker"sv, "script"sv));

        // 2. Set request’s cache mode to "no-cache" if any of the following are true:
        //  - registration’s update via cache mode is not "all".
        //  - job’s force bypass cache flag is set.
        //  - newestWorker is not null and registration is stale.
        if (registration.update_via_cache() != ServiceWorkerUpdateViaCache::All
            || job->force_cache_bypass
            || (newest_worker != nullptr && registration.is_stale())) {
            request->set_cache_mode(HTTP::CacheMode::NoCache);
        }

        // 3. Set request’s service-workers mode to "none".
        request->set_service_workers_mode(Fetch::Infrastructure::Request::ServiceWorkersMode::None);

        Web::Fetch::Infrastructure::FetchAlgorithms::Input fetch_algorithms_input { Web::Fetch::Engine::BodyIntent::ConsumeForCallback };
        auto consume_body = ScriptFetchConsumeBody::create(top_level == HTML::TopLevelModule::No
                ? process_custom_fetch_response
                : GC::create_function(GC::Heap::the(), GC::captures(state, process_custom_fetch_response), [](auto& state, auto& process_custom_fetch_response, GC::Ref<Fetch::Infrastructure::ResponseView> response, Fetch::Infrastructure::FetchAlgorithms::BodyBytes body_bytes) {
                      state->set_script_digest({});
                      state->script_resource().clear();
                      if (auto const* bytes = body_bytes.template get_pointer<Core::ImmutableBytes>()) {
                          auto digest = ::Crypto::Hash::digest(::Crypto::Hash::HashKind::SHA256, bytes->bytes());
                          state->set_script_digest(MUST(String::from_byte_string(encode_hex(digest.bytes()))));
                          // NB: The worker runs this response instead of fetching its script once more.
                          if (!response->is_network_error() && response->url().has_value()) {
                              ServiceWorkerScriptResource resource;
                              resource.url = *response->url();
                              resource.url.set_blob_url_entry({});
                              resource.status = response->status();
                              resource.status_message = response->status_message();
                              resource.headers = response->header_list()->headers();
                              resource.body = *bytes;
                              state->script_resource() = move(resource);
                          }
                      }
                      process_custom_fetch_response->function()(response, move(body_bytes));
                  }));

        // 4. If the isTopLevel flag is unset, then return the result of fetching request.
        // FIXME: Needs spec issue, this wording is confusing and contradicts the way perform the fetch hook is used in `run a worker`
        if (top_level == HTML::TopLevelModule::No) {
            (void)fetch_job_script(*job, *request, move(fetch_algorithms_input), consume_body);
            return {};
        }

        // 5. Set request's redirect mode to "error".
        request->set_redirect_mode(Fetch::Infrastructure::Request::RedirectMode::Error);

        // 6. Fetch request, and asynchronously wait to run the remaining steps as part of fetch’s processResponse for the response response.
        // Note: The rest of the steps are in the processCustomFetchResponse algorithm
        // FIXME: Needs spec issue to mention the existence of processCustomFetchResponse, same as step 4

        // FIXME: Is there a better way to 'wait' for the fetch's processResponse to complete?
        //        Is this actually what the spec wants us to do?
        auto process_response_completion_result = make_ref_counted<ProcessResponseCompletionResult>();

        fetch_algorithms_input.process_response = GC::create_function(GC::Heap::the(), GC::captures(request, job, state, consume_body, process_response_completion_result), [](auto& request, auto& job, auto& state, auto& consume_body, auto& process_response_completion_result, GC::Ref<Fetch::Infrastructure::ResponseView> response) -> void {
            auto& registration = state->registration();
            auto* newest_worker = state->newest_worker();

            // AD-HOC: A response that failed, or whose status is not an ok status, completes these steps with a network
            //         error, which rejects the job promise with a TypeError, as in other browsers and the Web Platform
            //         Tests: a missing script or a broken transfer is no security problem. A redirect, which the redirect
            //         mode "error" turns into a network error, still rejects it with a "SecurityError" DOMException.
            if (response->is_network_error() && response->network_error_message().has_value() && response->network_error_message()->bytes_as_string_view() == Fetch::Fetching::redirect_mode_error_message) {
                reject_job_promise<WebIDL::SecurityError>(job, "Service Worker script response is a redirect"_utf16);
                consume_body->run(Fetch::Infrastructure::ResponseView::network_error("Service Worker script response is a redirect"_string), Empty {});
                process_response_completion_result->value = WebIDL::ExceptionOr<void> {};
                return;
            }
            if (response->is_network_error() || !Fetch::Infrastructure::is_ok_status(response->status())) {
                consume_body->run(Fetch::Infrastructure::ResponseView::network_error("Service Worker script could not be fetched"_string), Empty {});
                process_response_completion_result->value = WebIDL::ExceptionOr<void> {};
                return;
            }

            // 7. Extract a MIME type from the response’s header list. If s MIME type (ignoring parameters) is not a JavaScript MIME type, then:
            auto mime_type = Fetch::Infrastructure::extract_mime_type(response->header_list());
            if (!mime_type.has_value() || !mime_type->is_javascript()) {
                // 1. Invoke Reject Job Promise with job and "SecurityError" DOMException.
                reject_job_promise<WebIDL::SecurityError>(job, "Service Worker script response is not a JavaScript MIME type"_utf16);

                // 2. Asynchronously complete these steps with a network error.
                consume_body->run(Fetch::Infrastructure::ResponseView::network_error("Service Worker script response is not a JavaScript MIME type"_string), Empty {});
                process_response_completion_result->value = WebIDL::ExceptionOr<void> {};
                return;
            }

            // 8. Let serviceWorkerAllowed be the result of getting `Service-Worker-Allowed` from response’s header list.
            // Note: See the definition of the Service-Worker-Allowed header in Appendix B: Extended HTTP headers. https://w3c.github.io/ServiceWorker/#service-worker-allowed
            auto service_worker_allowed_bytes = response->header_list()->get("Service-Worker-Allowed"sv);

            // 9. If serviceWorkerAllowed is not null, then set serviceWorkerAllowed to the result of isomorphic decode serviceWorkerAllowed.
            Optional<Utf16String> service_worker_allowed;
            if (service_worker_allowed_bytes.has_value())
                service_worker_allowed = TextCodec::isomorphic_decode_to_utf16(*service_worker_allowed_bytes);

            // 10. Set policyContainer to the result of creating a policy container from a fetch response given response.
            // FIXME: CSP not implemented yet

            // 11. Let scopeURL be registration’s scope url.
            auto const& scope_url = registration.scope_url();

            // 12. Let maxScopeString be null.
            auto max_scope_string = Optional<ByteString> {};

            auto join_paths_with_slash = [](URL::URL const& url) -> ByteString {
                StringBuilder builder;
                builder.append('/');
                builder.join('/', url.path_segments());
                return builder.to_byte_string();
            };

            // 13. If serviceWorkerAllowed is null, then:
            if (!service_worker_allowed.has_value()) {
                // 1. Let resolvedScope be the result of parsing "./" using job’s script url as the base URL.
                auto resolved_scope = DOMURL::parse({ u"./", 2 }, job->script_url);

                // 2. Set maxScopeString to "/", followed by the strings in resolvedScope’s path (including empty strings), separated from each other by "/".
                max_scope_string = join_paths_with_slash(*resolved_scope);
            }
            // 14. Else:
            else {
                // 1. Let maxScope be the result of parsing serviceWorkerAllowed using job’s script url as the base URL.
                auto max_scope = DOMURL::parse(*service_worker_allowed, job->script_url);

                // 2. If maxScope is failure, then:
                if (!max_scope.has_value()) {
                    // 1. Asynchronously complete these steps with a network error.
                    consume_body->run(Fetch::Infrastructure::ResponseView::network_error("Failed to parse Service-Worker-Allowed header as a URL"_string), Empty {});
                    process_response_completion_result->value = WebIDL::ExceptionOr<void> {};
                    return;
                }

                // 3. If maxScope’s origin is job’s script url's origin, then:
                if (max_scope->origin().is_same_origin(job->script_url.origin())) {
                    // 1. Set maxScopeString to "/", followed by the strings in maxScope’s path (including empty strings), separated from each other by "/".
                    max_scope_string = join_paths_with_slash(*max_scope);
                }
            }

            // 15. Let scopeString be "/", followed by the strings in scopeURL’s path (including empty strings), separated from each other by "/".
            auto scope_string = join_paths_with_slash(scope_url);

            // 16. If maxScopeString is null or scopeString does not start with maxScopeString, then:
            if (!max_scope_string.has_value() || !scope_string.starts_with(max_scope_string.value())) {
                // 1. Invoke Reject Job Promise with job and "SecurityError" DOMException.
                reject_job_promise<WebIDL::SecurityError>(job, "Service Worker script scope does not match Service-Worker-Allowed header"_utf16);

                // 2. Asynchronously complete these steps with a network error.
                consume_body->run(Fetch::Infrastructure::ResponseView::network_error("Service Worker script scope does not match Service-Worker-Allowed header"_string), Empty {});
                process_response_completion_result->value = WebIDL::ExceptionOr<void> {};
                return;
            }

            // 17. Let url be request’s url.
            auto& url = request->url();

            // 18. Set updatedResourceMap[url] to response.
            state->updated_resource_map().set(url, response);

            // 19. If response’s cache state is not "local", set registration’s last update check time to the current time.
            if (response->cache_state() != Fetch::Infrastructure::Response::CacheState::Local)
                registration.set_last_update_check_time(MonotonicTime::now());

            // 20. Set hasUpdatedResources to true if any of the following are true:
            // - newestWorker is null.
            // - newestWorker’s script url is not url or newestWorker’s type is not job’s worker type.
            // - newestWorker’s script resource map[url]'s body is not byte-for-byte identical with response’s body.
            //   NB: The body has not arrived yet. Its digest is compared once the script has been fetched.
            if (newest_worker == nullptr
                || newest_worker->script_url != url
                || newest_worker->worker_type != job->worker_type) {
                state->set_has_updated_resources(true);
            }

            // 21. If hasUpdatedResources is false and newestWorker’s classic scripts imported flag is set, then:
            if (!state->has_updated_resources()) {
                VERIFY(newest_worker);
                if (newest_worker->classic_scripts_imported) {
                    // 1. For each importUrl → storedResponse of newestWorker’s script resource map:
                    if (false) {
                        // FIXME: 1. If importUrl is url, then continue.
                        // FIXME: 2. Let importRequest be a new request whose url is importUrl, client is job’s client, destination is "script", parser metadata
                        //    is "not parser-inserted", and whose use-URL-credentials flag is set.
                        // FIXME: 3. Set importRequest’s cache mode to "no-cache" if any of the following are true:
                        //     * registration’s update via cache mode is "none".
                        //     * job’s force bypass cache flag is set.
                        //     * registration is stale.
                        // FIXME: 4. Let fetchedResponse be the result of fetching importRequest.
                        // FIXME: 5. Set updatedResourceMap[importRequest’s url] to fetchedResponse.
                        // FIXME: 6. Set fetchedResponse to fetchedResponse’s unsafe response.
                        // FIXME: 7. If fetchedResponse’s cache state is not "local", set registration’s last update check time to the current time.
                        // FIXME: 8. If fetchedResponse is a bad import script response, continue.
                        // NOTE: Bad responses for importScripts() are ignored for the purpose of the byte-to-byte check. Only good responses for the incumbent worker
                        //       and good responses for the potential update worker are considered. See issue #1374 for some rationale
                        // FIXME: 9. If fetchedResponse’s body is not byte-for-byte identical with storedResponse’s unsafe response’s body, set hasUpdatedResources to true.
                        // NOTE: The control does not break the loop in this step to continue with all the imported scripts to populate the cache.
                    }
                }
            }

            // 22. Asynchronously complete these steps with response.
            process_response_completion_result->value = WebIDL::ExceptionOr<void> {};
        });

        auto fetch_controller = fetch_job_script(*job, *request, move(fetch_algorithms_input), consume_body);

        // FIXME: This feels.. uncomfortable but it should work to block the current task until the fetch has progressed past our processResponse hook or aborted
        auto& event_loop = job->client ? job->client->responsible_event_loop() : HTML::current_event_loop();
        event_loop.spin_until(GC::create_function(GC::Heap::the(), GC::captures(fetch_controller, process_response_completion_result), [](auto& fetch_controller, auto& process_response_completion_result) -> bool {
            if (process_response_completion_result->value.has_value())
                return true;
            if (fetch_controller->state() == Fetch::Infrastructure::FetchController::State::Terminated || fetch_controller->state() == Fetch::Infrastructure::FetchController::State::Aborted) {
                process_response_completion_result->value = WebIDL::AbortError::create("Service Worker fetch was terminated or aborted"_utf16);
                return true;
            }
            // NB: A stopped fetch's stop steps have completed the script fetch.
            if (fetch_controller->state() == Fetch::Infrastructure::FetchController::State::Stopped) {
                process_response_completion_result->value = WebIDL::ExceptionOr<void> {};
                return true;
            }
            return false;
        }));

        // NB: The event loop gave up on an aborted script.
        if (!process_response_completion_result->value.has_value())
            return WebIDL::AbortError::create("Service Worker fetch was terminated or aborted"_utf16);
        return process_response_completion_result->value.release_value();
    });

    // When the algorithm asynchronously completes, continue the rest of these steps, with script being the asynchronous completion value.
    HTML::OnFetchScriptComplete on_fetch_complete = GC::create_function(GC::Heap::the(), GC::captures(job, state), [](auto& job, auto& state, GC::Ptr<HTML::Script> script) -> void {
        auto& vm = JS::VM::the();
        auto& registration = state->registration();
        auto* newest_worker = state->newest_worker();

        // 8. If script is null or Is Async Module with script’s record, script’s base URL, and « » is true, then:
        // FIXME: Reject async modules
        if (!script) {
            // 1. Invoke Reject Job Promise with job and TypeError.
            reject_job_promise<JS::TypeError>(job, "Service Worker script could not be loaded"_utf16);

            // 2. If newestWorker is null, then remove registration map[(registration’s storage key, serialized scopeURL)].
            if (newest_worker == nullptr)
                Registration::remove(registration.storage_key(), registration.scope_url());

            // 3. Invoke Finish Job with job and abort these steps.
            finish_job(vm, job);
            return;
        }

        // NB: The body comparison of step 20 of the perform the fetch hook.
        if (!state->has_updated_resources() && (!state->script_digest().has_value() || state->script_digest() != newest_worker->script_digest))
            state->set_has_updated_resources(true);

        // 9. If hasUpdatedResources is false, then:
        if (!state->has_updated_resources()) {
            // 1. Set registration’s update via cache mode to job’s update via cache mode.
            registration.set_update_via_cache(job->update_via_cache);

            // 2. Invoke Resolve Job Promise with job and registration.
            resolve_job_promise(job, registration);

            // 3. Invoke Finish Job with job and abort these steps.
            finish_job(vm, job);
            return;
        }

        // 10. Let worker be a new service worker.
        auto worker = adopt_ref(*new ServiceWorkerRecord);

        // 11. Set worker’s script url to job’s script url, worker’s script resource to script, worker’s type to job’s worker type, and worker’s script resource map to updatedResourceMap.
        worker->script_url = job->script_url;
        worker->worker_type = job->worker_type;
        worker->script_digest = state->script_digest();
        worker->script_resource = move(state->script_resource());

        // FIXME: 12. Append url to worker’s set of used scripts.
        // FIXME: 13. Set worker’s script resource’s policy container to policyContainer.
        // FIXME: 14. Let forceBypassCache be true if job’s force bypass cache flag is set, and false otherwise.

        // 15. Let runResult be the result of running the Run Service Worker algorithm with worker and forceBypassCache.
        auto run_result = run_service_worker(job, worker);

        // 16. If runResult is failure or an abrupt completion, then:
        auto fail = [&vm, job, worker, registration = NonnullRefPtr { registration }, newest_worker = RefPtr { newest_worker }] {
            // NB: The worker that failed to start is not kept.
            terminate_service_worker(*worker);

            // 1. Invoke Reject Job Promise with job and TypeError.
            reject_job_promise<JS::TypeError>(job, "Service Worker script failed to evaluate"_utf16);

            // 2. If newestWorker is null, then remove registration map[(registration’s storage key, serialized scopeURL)].
            if (newest_worker == nullptr)
                Registration::remove(registration->storage_key(), registration->scope_url());

            // 3. Invoke Finish Job with job.
            finish_job(vm, job);
        };
        if (!run_result || !worker->agent) {
            fail();
            return;
        }

        // NB: The worker runs its script on its own thread; runResult is known once that script was evaluated, which
        //     a syntax error, a failed importScripts() or an exception at the top level of the script make abrupt.
        worker->agent->when_service_worker_script_ran([&vm, job, worker, registration = NonnullRefPtr { registration }, fail = move(fail)](bool completed_normally) {
            if (!completed_normally) {
                fail();
                return;
            }

            // 17. Else, invoke Install algorithm with job, worker, and registration as its arguments.
            install(vm, job, worker, registration);
        });
    });

    // 7. Switching on job’s worker type, run these substeps with the following options:
    switch (job->worker_type) {
    case WorkerType::Classic:
        // 1. Fetch a classic worker script given job’s serialized script url, job’s client, "serviceworker", and the to-be-created environment settings object for this service worker.
        // FIXME: Credentials mode
        // FIXME: Use a 'stub' service worker ESO as the fetch "environment"
        (void)HTML::fetch_classic_worker_script(job->script_url, GC::Ref { *job->client }, Fetch::Infrastructure::Request::Destination::ServiceWorker, *job->client, perform_the_fetch_hook, on_fetch_complete);
        break;
    case WorkerType::Module:
        // 2. Fetch a module worker script graph given job’s serialized script url, job’s client, "serviceworker", "omit", and the to-be-created environment settings object for this service worker.
        // FIXME: Credentials mode
        // FIXME: Use a 'stub' service worker ESO as the fetch "environment"
        (void)HTML::fetch_module_worker_script_graph(job->script_url, GC::Ref { *job->client }, Fetch::Infrastructure::Request::Destination::ServiceWorker, *job->client, perform_the_fetch_hook, on_fetch_complete);
        break;
    }
}

static void update_registration_state(Registration&, Optional<ServiceWorkerRecord&> installing, Optional<ServiceWorkerRecord&> waiting, Optional<ServiceWorkerRecord&> active);
static void update_worker_state(ServiceWorkerRecord&, ServiceWorkerState);

// https://w3c.github.io/ServiceWorker/#unregister-algorithm
static void unregister(JS::VM& vm, GC::Ref<Job> job)
{
    // 1. If the origin of job’s scope url is not job’s client's origin, then:
    if (job->client && !job->scope_url.origin().is_same_origin(job->client->origin())) {
        // 1. Invoke Reject Job Promise with job and "SecurityError" DOMException.
        reject_job_promise<WebIDL::SecurityError>(job, "Service Worker unregistration has incompatible scope and client origins"_utf16);

        // 2. Invoke Finish Job with job and abort these steps.
        finish_job(vm, job);
        return;
    }

    // 2. Let registration be the result of running Get Registration given job’s storage key and job’s scope url.
    auto maybe_registration = Registration::get(job->storage_key, job->scope_url);

    // 3. If registration is null, then:
    if (!maybe_registration.has_value()) {
        // 1. Invoke Resolve Job Promise with job and false.
        resolve_job_promise(job, {}, JS::Value(false));

        // 2. Invoke Finish Job with job and abort these steps.
        finish_job(vm, job);
        return;
    }
    NonnullRefPtr<Registration> registration = maybe_registration.value();

    // 4. Remove registration map[(registration’s storage key, job’s scope url)].
    Registration::remove(registration->storage_key(), registration->scope_url());

    // 5. Invoke Resolve Job Promise with job and true.
    resolve_job_promise(job, {}, JS::Value(true));

    // 6. Invoke Try Clear Registration with registration.
    // NB: The workers serve no client once the registration is gone, as no fetch is routed through them. The
    //     registration is cleared right away.
    for (RefPtr<ServiceWorkerRecord> worker : { RefPtr { registration->installing_worker() }, RefPtr { registration->waiting_worker() }, RefPtr { registration->active_worker() } }) {
        if (!worker)
            continue;
        terminate_service_worker(*worker);
        update_worker_state(*worker, ServiceWorkerState::Redundant);
    }
    update_registration_state(registration, {}, {}, {});

    // 7. Invoke Finish Job with job.
    finish_job(vm, job);
}

// https://w3c.github.io/ServiceWorker/#update-registration-state-algorithm
static void update_registration_state(Registration& registration, Optional<ServiceWorkerRecord&> installing, Optional<ServiceWorkerRecord&> waiting, Optional<ServiceWorkerRecord&> active)
{
    registration.set_installing_worker(installing.has_value() ? &installing.value() : nullptr);
    registration.set_waiting_worker(waiting.has_value() ? &waiting.value() : nullptr);
    registration.set_active_worker(active.has_value() ? &active.value() : nullptr);

    // Let registrationObjects be every ServiceWorkerRegistration object that represents registration. For each, queue a
    // task on its relevant settings object's responsible event loop to set its attributes.
    // NB: Only the environments of the agent running the job are reachable here; a job can run on a worker thread.
    HTML::current_event_loop().for_each_environment_settings_object([&](HTML::EnvironmentSettingsObject& environment) {
        auto registration_object = environment.existing_service_worker_registration_object(registration);
        if (!registration_object)
            return;
        auto installing_object = installing.has_value() ? GC::Ptr { environment.get_service_worker_object(&installing.value()) } : nullptr;
        auto waiting_object = waiting.has_value() ? GC::Ptr { environment.get_service_worker_object(&waiting.value()) } : nullptr;
        auto active_object = active.has_value() ? GC::Ptr { environment.get_service_worker_object(&active.value()) } : nullptr;
        HTML::queue_a_task(HTML::Task::Source::DOMManipulation, environment.responsible_event_loop(), nullptr, GC::create_function(GC::Heap::the(), GC::captures(*registration_object, installing_object, waiting_object, active_object), [](auto& registration_object, auto& installing_object, auto& waiting_object, auto& active_object) {
            registration_object.set_installing(installing_object);
            registration_object.set_waiting(waiting_object);
            registration_object.set_active(active_object);
        }));
    });
}

// https://w3c.github.io/ServiceWorker/#update-state-algorithm
static void update_worker_state(ServiceWorkerRecord& worker, ServiceWorkerState state)
{
    // 1. Assert: state is not "parsed".
    VERIFY(state != ServiceWorkerState::Parsed);

    // 2. Set worker's state to state.
    worker.state = state;

    // 3. Let settingsObjects be all environment settings objects whose origin is worker's script url's origin.
    // 4. For each settingsObject of settingsObjects, queue a task on settingsObject's responsible event loop in the DOM
    //    manipulation task source to run the following steps:
    HTML::current_event_loop().for_each_environment_settings_object([&](HTML::EnvironmentSettingsObject& environment) {
        // 1. Let objectMap be settingsObject's service worker object map.
        // 2. If objectMap[worker] does not exist, then abort these steps.
        auto worker_object = environment.existing_service_worker_object(&worker);
        if (!worker_object)
            return;
        HTML::queue_a_task(HTML::Task::Source::DOMManipulation, environment.responsible_event_loop(), nullptr, GC::create_function(GC::Heap::the(), GC::captures(*worker_object, environment.global_object(), state), [](auto& worker_object, auto& global_object, auto& state) {
            // 3. Let workerObj be objectMap[worker].
            // 4. Set workerObj's state to state.
            worker_object.set_service_worker_state(state);
            // 5. Fire an event named statechange at workerObj.
            worker_object.dispatch_event(DOM::Event::create(global_object, HTML::EventNames::statechange));
        }));
    });
}

// https://w3c.github.io/ServiceWorker/#terminate-service-worker
static void terminate_service_worker(ServiceWorkerRecord& worker)
{
    if (auto agent = move(worker.agent))
        agent->terminate();
}

void soft_update(Registration& registration, HTML::EnvironmentSettingsObject& client)
{
    // NB: A page that reloads again and again checks once in ten seconds at most; the check revalidates the script, which
    //     costs the site little more than a 304.
    static constexpr auto minimum_interval = AK::Duration::from_seconds(10);
    auto now = MonotonicTime::now();
    if (registration.m_last_soft_update_time.has_value() && now - *registration.m_last_soft_update_time < minimum_interval)
        return;

    // 1. Let newestWorker be the result of running Get Newest Worker algorithm passing registration as its argument.
    // 2. If newestWorker is null, abort these steps.
    auto* newest_worker = registration.newest_worker();
    if (!newest_worker || registration.installing_worker())
        return;
    registration.m_last_soft_update_time = now;

    // 3. Let job be the result of running Create Job with update, registration's storage key, registration's scope url,
    //    newestWorker's script url, null, and null.
    // NB: The job runs for the page that loads, which the jobs of this browser need, with a promise nobody waits for.
    auto& realm = client.realm();
    HTML::TemporaryExecutionContext const context(realm, HTML::TemporaryExecutionContext::CallbacksEnabled::Yes);
    auto promise = WebIDL::create_promise(realm);
    WebIDL::mark_promise_as_handled(*promise);
    auto job = Job::create(Job::Type::Update, registration.storage_key(), registration.scope_url(), newest_worker->script_url, promise, client);

    // 4. Set job's worker type to newestWorker's type.
    job->worker_type = newest_worker->worker_type;

    // 5. Invoke Schedule Job with job.
    schedule_job(realm.vm(), job);
}

void forget_service_workers_for_deleted_site_data(HTML::EnvironmentSettingsObject& client)
{
    client.active_service_worker = nullptr;
    auto storage_key = StorageAPI::obtain_a_storage_key(client);
    if (!storage_key.has_value())
        return;
    for (auto* registration : Registration::for_storage_key(*storage_key)) {
        for (auto* worker : { registration->installing_worker(), registration->waiting_worker(), registration->active_worker() }) {
            if (worker)
                terminate_service_worker(*worker);
        }
    }
    Registration::forget_deleted(*storage_key);
    HTML::WorkerAgentParent::terminate_agents_in_grace_period_of(client.origin());
}

// NB: The script resources that wait for the thread of their worker, by the owner token of the worker's agent.
static Mutex s_script_resources_mutex;
static HashMap<u64, ServiceWorkerScriptResource>& script_resources_for_workers()
{
    static NeverDestroyed<HashMap<u64, ServiceWorkerScriptResource>> resources;
    return *resources;
}

void hand_over_service_worker_script_resource(u64 owner_token, ServiceWorkerScriptResource resource)
{
    MutexLocker locker(s_script_resources_mutex);
    script_resources_for_workers().set(owner_token, move(resource));
}

Optional<ServiceWorkerScriptResource> take_service_worker_script_resource(u64 owner_token)
{
    MutexLocker locker(s_script_resources_mutex);
    return script_resources_for_workers().take(owner_token);
}

// https://w3c.github.io/ServiceWorker/#notify-controller-change-algorithm
static void notify_controller_change(HTML::EnvironmentSettingsObject& client)
{
    // 1. Assert: client is not null.
    // 2. If client is an environment settings object, queue a task to fire an event named controllerchange at the
    //    ServiceWorkerContainer object that client is associated with.
    auto document = client.responsible_document();
    if (!document || !document->window())
        return;
    auto container = document->window()->navigator()->service_worker();
    HTML::queue_a_task(HTML::Task::Source::DOMManipulation, client.responsible_event_loop(), nullptr, GC::create_function(GC::Heap::the(), GC::captures(container, client.global_object()), [](auto& container, auto& global_object) {
        container->dispatch_event(DOM::Event::create(global_object, HTML::EventNames::controllerchange));
    }));
}

// The window clients of this thread that are service worker clients of the storage key: their execution ready flag is
// set, they are not discarded, and their document is fully active.
template<typename Callback>
static void for_each_window_client(StorageAPI::StorageKey const& storage_key, Callback callback)
{
    Vector<GC::Ref<HTML::EnvironmentSettingsObject>> clients;
    HTML::current_event_loop().for_each_environment_settings_object([&](HTML::EnvironmentSettingsObject& client) {
        if (!client.execution_ready || client.discarded() || !HTML::window_from_global_object(client.global_object()))
            return;
        auto document = client.responsible_document();
        if (!document || !document->is_fully_active())
            return;
        auto client_storage_key = StorageAPI::obtain_a_storage_key(client);
        if (!client_storage_key.has_value() || *client_storage_key != storage_key)
            return;
        clients.append(client);
    });
    for (auto client : clients)
        callback(*client);
}

static ServiceWorkerClientInfo client_info(HTML::EnvironmentSettingsObject& client)
{
    ServiceWorkerClientInfo info;
    info.id = Utf16String::from_utf8(client.id.to_string());
    info.url = client.creation_url;
    info.url.set_blob_url_entry({});
    info.frame_type = ServiceWorkerClientInfo::FrameType::TopLevel;
    if (auto document = client.responsible_document(); document && document->navigable() && document->navigable()->parent())
        info.frame_type = ServiceWorkerClientInfo::FrameType::Nested;
    return info;
}

ServiceWorkerClientsAnswer run_clients_command(HTML::WorkerAgentParent const& agent, ServiceWorkerClientsCommand const& command)
{
    ServiceWorkerClientsAnswer answer;
    auto* registration = Registration::for_agent(agent);
    if (!registration)
        return answer;
    RefPtr<ServiceWorkerRecord> worker;
    for (auto* candidate : { registration->installing_worker(), registration->waiting_worker(), registration->active_worker() }) {
        if (candidate && candidate->agent.ptr() == &agent)
            worker = candidate;
    }
    if (!worker)
        return answer;

    switch (command.operation) {
    // https://w3c.github.io/ServiceWorker/#clients-claim
    case ServiceWorkerClientsCommand::Operation::Claim: {
        // 1. If the service worker is not an active worker, return a promise rejected with an "InvalidStateError".
        if (registration->active_worker() != worker.ptr())
            return answer;
        // 3.1. For each service worker client client where the result of running obtain a storage key given client
        //      equals the service worker's containing service worker registration's storage key:
        for_each_window_client(registration->storage_key(), [&](HTML::EnvironmentSettingsObject& client) {
            // 1. If client's execution ready flag is unset or client's discarded flag is set, continue.
            // 2. If client is not a secure context, continue.
            if (!HTML::is_secure_context(client))
                return;
            // 3. Let storage key be the result of running obtain a storage key given client.
            // 4. Let registration be the result of running Match Service Worker Registration given storage key and
            //    client's creation URL.
            auto matched = Registration::match(registration->storage_key(), client.creation_url);
            // 5. If registration is not the service worker's containing service worker registration, continue.
            if (!matched.has_value() || &matched.value() != registration)
                return;
            // 6. If client's active service worker is not the service worker, then:
            if (client.active_service_worker == worker)
                return;
            // 1. Invoke Handle Service Worker Client Unload with client as the argument.
            // 2. Set client's active service worker to service worker.
            client.active_service_worker = worker;
            // 3. Invoke Notify Controller Change algorithm with client as the argument.
            notify_controller_change(client);
        });
        answer.succeeded = true;
        return answer;
    }
    // https://w3c.github.io/ServiceWorker/#clients-matchall
    case ServiceWorkerClientsCommand::Operation::MatchAll:
        for_each_window_client(registration->storage_key(), [&](HTML::EnvironmentSettingsObject& client) {
            // If options["includeUncontrolled"] is false, and if client's active service worker is not the associated
            // service worker, continue.
            if (!command.include_uncontrolled && client.active_service_worker != worker)
                return;
            answer.clients.append(client_info(client));
        });
        answer.succeeded = true;
        return answer;
    // https://w3c.github.io/ServiceWorker/#clients-get
    case ServiceWorkerClientsCommand::Operation::Get:
        // For each service worker client client where the result of running obtain a storage key given client equals
        // the associated service worker's containing service worker registration's storage key: if client's id is not
        // id, continue.
        for_each_window_client(registration->storage_key(), [&](HTML::EnvironmentSettingsObject& client) {
            if (answer.clients.is_empty() && Utf16String::from_utf8(client.id.to_string()) == command.client_id)
                answer.clients.append(client_info(client));
        });
        answer.succeeded = true;
        return answer;
    }
    VERIFY_NOT_REACHED();
}

bool release_active_worker_agent(HTML::WorkerAgentParent& agent, HTML::EnvironmentSettingsObject& client)
{
    auto storage_key = StorageAPI::obtain_a_storage_key(client);
    if (!storage_key.has_value())
        return false;
    for (auto* registration : Registration::for_storage_key(*storage_key)) {
        auto* worker = registration->active_worker();
        if (!worker || worker->agent.ptr() != &agent)
            continue;
        // NB: A registration that is still being set up keeps its worker for the job that does so.
        if (registration->installing_worker() || registration->waiting_worker())
            return false;
        worker->agent = nullptr;
        worker->outside_port = nullptr;
        return true;
    }
    return false;
}

// https://w3c.github.io/ServiceWorker/#run-service-worker-algorithm
bool run_service_worker(ServiceWorkerRecord& worker, HTML::EnvironmentSettingsObject& client)
{
    // 1. If serviceWorker is running, then return serviceWorker's start status.
    if (worker.agent && worker.agent->is_running()) {
        // NB: The agent runs for the client that started it. Once that client is no longer a live document, as it went
        //     into the back/forward cache or was discarded, the next client takes the worker over; otherwise what the
        //     worker posts to its clients would reach a document that no one sees.
        auto& owner = worker.agent->outside_settings();
        auto owner_document = owner.responsible_document();
        auto owner_is_live = !owner.discarded() && (!owner_document || owner_document->is_fully_active());
        if (&owner == &client || owner_is_live)
            return true;
        worker.agent->terminate_after_grace_period();
        worker.agent = nullptr;
        worker.outside_port = nullptr;
    }

    // NB: The worker runs like a dedicated worker of a client of it, in that client's process, and lives as long as
    //     that client. Another client starts it again when it needs it.
    // FIXME: A service worker should outlive its clients, and be shared by every client of its origin.
    auto& realm = client.realm();
    HTML::TemporaryExecutionContext const context(realm, HTML::TemporaryExecutionContext::CallbacksEnabled::Yes);

    HTML::WorkerOptions options;
    options.type = worker.worker_type;
    // NB: A service worker has no name; it is started with the scope of its registration as one, which its global's
    //     registration attribute stands for in the worker's agent.
    if (auto storage_key = StorageAPI::obtain_a_storage_key(client); storage_key.has_value()) {
        for (auto* registration : Registration::for_storage_key(*storage_key)) {
            if (registration->active_worker() == &worker || registration->waiting_worker() == &worker || registration->installing_worker() == &worker) {
                options.name = Utf16String::from_utf8(registration->scope_url().serialize());
                break;
            }
        }
    }
    auto outside_port = HTML::MessagePort::create(realm);
    auto worker_object = client.get_service_worker_object(&worker);
    // NB: What the worker posts to its client arrives at the client's ServiceWorkerContainer.
    if (auto document = client.responsible_document(); document && document->window())
        outside_port->set_message_event_target(document->window()->navigator()->service_worker());
    worker.outside_port = outside_port;
    worker.agent = HTML::WorkerAgentParent::create(worker.script_url, options, false, outside_port, client, worker_object, HTML::AgentType::ServiceWorker, worker.script_resource);
    return true;
}

static bool run_service_worker(GC::Ref<Job> job, ServiceWorkerRecord& worker)
{
    if (!job->client)
        return false;
    return run_service_worker(worker, *job->client);
}

static void activate(Registration&);

// https://w3c.github.io/ServiceWorker/#try-activate-algorithm
static void try_activate(Registration& registration)
{
    // 1. If registration's waiting worker is null, return.
    auto* waiting = registration.waiting_worker();
    if (!waiting)
        return;

    // 2. If registration's active worker is not null and registration's active worker's state is "activating", return.
    auto* active = registration.active_worker();
    if (active && active->state == ServiceWorkerState::Activating)
        return;

    // 3. Invoke Activate with registration if either of the following is true:
    //    - registration's active worker is null.
    //    - The result of running Service Worker Has No Pending Events with registration's active worker is true, and no
    //      service worker client is using registration or registration's waiting worker's skip waiting flag is set.
    // FIXME: No client uses a registration yet, as no client is controlled.
    activate(registration);
}

// https://w3c.github.io/ServiceWorker/#activation-algorithm
static void activate(Registration& registration)
{
    // 1. If registration's waiting worker is null, abort these steps.
    RefPtr<ServiceWorkerRecord> waiting = registration.waiting_worker();
    if (!waiting)
        return;

    RefPtr<ServiceWorkerRecord> previous_active = registration.active_worker();

    // 2. If registration's active worker is not null, then:
    if (RefPtr<ServiceWorkerRecord> active = registration.active_worker()) {
        // 1. Terminate registration's active worker.
        terminate_service_worker(*active);
        // 2. Run the Update Worker State algorithm passing registration's active worker and "redundant" as the arguments.
        update_worker_state(*active, ServiceWorkerState::Redundant);
    }

    // 3. Run the Update Registration State algorithm passing registration, "active" and registration's waiting worker as the arguments.
    // 4. Run the Update Registration State algorithm passing registration, "waiting" and null as the arguments.
    update_registration_state(registration, {}, {}, *waiting);

    // 5. Run the Update Worker State algorithm passing registration's active worker and "activating" as the arguments.
    update_worker_state(*waiting, ServiceWorkerState::Activating);

    // 6. Let matchedClients be a list of service worker clients whose creation URL matches registration's storage key
    //    and registration's scope url.
    // 7. For each client of matchedClients, queue a task on client's responsible event loop, using the DOM
    //    manipulation task source, to run the following substeps: resolve readyPromise.
    ServiceWorkerContainer::registration_did_activate();

    // 8. For each service worker client client who is using registration: set client's active worker to registration's
    //    active worker, and invoke Notify Controller Change algorithm with client as the argument.
    // NB: A worker activates at once here, even while clients use the registration's previous worker. Those clients go
    //     over to the new worker, which the previous one hands its clients as it ends; they are told of the change when
    //     the new worker asked to skip waiting, as then it would have taken them over in other browsers too.
    if (previous_active) {
        for_each_window_client(registration.storage_key(), [&](HTML::EnvironmentSettingsObject& client) {
            if (client.active_service_worker != previous_active)
                return;
            client.active_service_worker = waiting;
            if (waiting->skip_waiting)
                notify_controller_change(client);
        });
    }

    // 9-11. Fire activate at the active worker, and wait for the promises it extended the event with.
    // 12. Run the Update Worker State algorithm passing registration's active worker and "activated" as the arguments.
    // NB: The profile keeps the registration once its worker activated.
    if (!waiting->agent) {
        update_worker_state(*waiting, ServiceWorkerState::Activated);
        Registration::persist(registration);
        return;
    }
    waiting->agent->dispatch_service_worker_event(EventNames::activate, [worker = waiting, registration = NonnullRefPtr { registration }](bool) {
        if (worker->state == ServiceWorkerState::Activating) {
            update_worker_state(*worker, ServiceWorkerState::Activated);
            Registration::persist(registration);
        }
    });
}

// https://w3c.github.io/ServiceWorker/#installation-algorithm
static void install(JS::VM& vm, GC::Ref<Job> job, NonnullRefPtr<ServiceWorkerRecord> worker, NonnullRefPtr<Registration> registration)
{
    // 1. Let installFailed be false.
    // 2. Let newestWorker be the result of running Get Newest Worker algorithm passing registration as its argument.
    RefPtr<ServiceWorkerRecord> newest_worker = registration->newest_worker();

    // 3. Set registration's update via cache mode to job's update via cache.
    registration->set_update_via_cache(job->update_via_cache);

    // 4. Run the Update Registration State algorithm passing registration, "installing" and worker as the arguments.
    update_registration_state(registration, *worker, registration->waiting_worker() ? Optional<ServiceWorkerRecord&> { *registration->waiting_worker() } : Optional<ServiceWorkerRecord&> {}, registration->active_worker() ? Optional<ServiceWorkerRecord&> { *registration->active_worker() } : Optional<ServiceWorkerRecord&> {});

    // 5. Run the Update Worker State algorithm passing registration's installing worker and "installing" as the arguments.
    update_worker_state(worker, ServiceWorkerState::Installing);

    // 6. Assert: job's job promise is not null.
    // 7. Invoke Resolve Job Promise with job and registration.
    resolve_job_promise(job, *registration);

    // 8. Let settingsObjects be all environment settings objects whose origin is registration's scope url's origin.
    // 9. For each settingsObject of settingsObjects, queue a task on settingsObject's responsible event loop in the DOM
    //    manipulation task source to run the following steps:
    HTML::current_event_loop().for_each_environment_settings_object([&](HTML::EnvironmentSettingsObject& environment) {
        // 1. Let registrationObjects be every ServiceWorkerRegistration object in settingsObject's realm, whose service
        //    worker registration is registration.
        auto registration_object = environment.existing_service_worker_registration_object(registration);
        if (!registration_object)
            return;
        // 2. For each registrationObject of registrationObjects, fire an event on registrationObject named updatefound.
        HTML::queue_a_task(HTML::Task::Source::DOMManipulation, environment.responsible_event_loop(), nullptr, GC::create_function(GC::Heap::the(), GC::captures(*registration_object, environment.global_object()), [](auto& registration_object, auto& global_object) {
            registration_object.dispatch_event(DOM::Event::create(global_object, EventNames::updatefound));
        }));
    });

    // 10. Let installingWorker be registration's installing worker.
    // 11. If the result of running the Should Skip Event algorithm with installingWorker and "install" is false, then:
    //     Fire install at the worker, and wait for the promises it extended the event with.
    worker->agent->dispatch_service_worker_event(EventNames::install, [&vm, job, worker, registration, newest_worker](bool succeeded) {
        // 12. If installFailed is true, then:
        if (!succeeded || registration->installing_worker() != worker.ptr()) {
            terminate_service_worker(worker);
            // 1. Run the Update Worker State algorithm passing registration's installing worker and "redundant" as the arguments.
            update_worker_state(worker, ServiceWorkerState::Redundant);
            // 2. Run the Update Registration State algorithm passing registration, "installing" and null as the arguments.
            if (registration->installing_worker() == worker.ptr())
                update_registration_state(registration, {}, registration->waiting_worker() ? Optional<ServiceWorkerRecord&> { *registration->waiting_worker() } : Optional<ServiceWorkerRecord&> {}, registration->active_worker() ? Optional<ServiceWorkerRecord&> { *registration->active_worker() } : Optional<ServiceWorkerRecord&> {});
            // 3. If newestWorker is null, then remove registration map[(registration's storage key, serialized registration's scope url)].
            if (!newest_worker)
                Registration::remove(registration->storage_key(), registration->scope_url());
            // 4. Invoke Finish Job with job and abort these steps.
            finish_job(vm, job);
            return;
        }

        // FIXME: 13. Let map be registration's installing worker's script resource map.
        // FIXME: 14. Let usedSet be registration's installing worker's set of used scripts.

        // 15. If registration's waiting worker is not null, then:
        if (RefPtr<ServiceWorkerRecord> waiting = registration->waiting_worker()) {
            // 1. Terminate registration's waiting worker.
            terminate_service_worker(*waiting);
            // 2. Run the Update Worker State algorithm passing registration's waiting worker and "redundant" as the arguments.
            update_worker_state(*waiting, ServiceWorkerState::Redundant);
        }

        // 16. Run the Update Registration State algorithm passing registration, "waiting" and registration's installing worker as the arguments.
        // 17. Run the Update Registration State algorithm passing registration, "installing" and null as the arguments.
        update_registration_state(registration, {}, *worker, registration->active_worker() ? Optional<ServiceWorkerRecord&> { *registration->active_worker() } : Optional<ServiceWorkerRecord&> {});

        // 18. Run the Update Worker State algorithm passing registration's waiting worker and "installed" as the arguments.
        update_worker_state(worker, ServiceWorkerState::Installed);

        // 19. Invoke Finish Job with job.
        finish_job(vm, job);

        // 20. Wait for all the tasks queued by Update Worker State invoked in this algorithm to have executed.
        // 21. Invoke Try Activate with registration.
        try_activate(registration);
    });
}

// https://w3c.github.io/ServiceWorker/#run-job-algorithm
static void run_job(JS::VM&, JobQueue& job_queue)
{
    // 1. Assert: jobQueue is not empty.
    VERIFY(!job_queue.is_empty());

    // 2. Queue a task to run these steps:
    // NB: The job queue is not GC-allocated, so the task reaches it through the job at its front, which is not dequeued
    //     before the task runs.
    auto job_run_steps = GC::create_function(GC::Heap::the(), GC::captures(job_queue.first()), [](auto& first_job) {
        auto& vm = JS::VM::the();
        auto& job_queue = *first_job->containing_job_queue;

        // 1. Let job be the first item in jobQueue.
        auto& job = job_queue.first();

        // FIXME: Do these really need to be in parallel to the HTML event loop? Sounds fishy
        switch (job->job_type) {
        case Job::Type::Register:
            // 2. If job’s job type is register, run Register with job in parallel.
            register_(vm, job);
            break;
        case Job::Type::Update:
            // 3. If job’s job type is update, run Update with job in parallel.
            update(vm, job);
            break;
        case Job::Type::Unregister:
            // 4. If job’s job type is unregister, run Unregister with job in parallel.
            unregister(vm, job);
            break;
        }
    });

    // FIXME: How does the user agent ensure this happens? Is this a normative note?
    // NOTE: For a register job and an update job, the user agent delays queuing a task for running the job until after
    //       a DOMContentLoaded event has been dispatched to the document that initiated the job.

    // FIXME: Spec should be updated to avoid 'queue a task' and use 'queue a global task' instead
    // FIXME: On which task source? On which event loop? On behalf of which document?
    HTML::queue_a_task(HTML::Task::Source::Unspecified, nullptr, nullptr, job_run_steps);
}

// https://w3c.github.io/ServiceWorker/#finish-job-algorithm
static void finish_job(JS::VM& vm, GC::Ref<Job> job)
{
    // 1. Let jobQueue be job’s containing job queue.
    auto& job_queue = *job->containing_job_queue;

    // 2. Assert: the first item in jobQueue is job.
    VERIFY(job_queue.first() == job);

    // 3. Dequeue from jobQueue
    (void)job_queue.take_first();

    // 4. If jobQueue is not empty, invoke Run Job with jobQueue.
    if (!job_queue.is_empty())
        run_job(vm, job_queue);
}

// https://w3c.github.io/ServiceWorker/#resolve-job-promise-algorithm
// https://w3c.github.io/ServiceWorker/#resolve-job-promise-algorithm (substeps 1 to 3)
static JS::Value converted_job_value(Job const& job, RefPtr<Registration const> const& registration, JS::Value value)
{
    if (!registration || (job.job_type != Job::Type::Register && job.job_type != Job::Type::Update))
        return value;
    auto& realm = job.client->realm();
    auto registration_object = job.client->get_service_worker_registration_object(*registration);
    return Bindings::wrap(Bindings::host_defined_wrapper_world(realm), realm, registration_object);
}

// NB: The registration object is made as the promise settlement is queued, not when the task runs. The Update Registration
//     State and Update Worker State steps that follow then reach it, so it never shows a later state than its workers.
static void make_registration_object_ahead(Job const& job, RefPtr<Registration const> const& registration)
{
    if (!job.client || !registration || (job.job_type != Job::Type::Register && job.job_type != Job::Type::Update))
        return;
    (void)job.client->get_service_worker_registration_object(*registration);
}

static void resolve_job_promise(GC::Ref<Job> job, Optional<Registration const&> maybe_registration, JS::Value value)
{
    RefPtr<Registration const> registration = maybe_registration.has_value() ? &maybe_registration.value() : nullptr;
    make_registration_object_ahead(job, registration);
    // 1. If job’s client is not null, queue a task, on job’s client's responsible event loop using the DOM manipulation task source, to run the following substeps:
    if (job->client) {
        auto& realm = job->client->realm();
        HTML::queue_a_task(HTML::Task::Source::DOMManipulation, job->client->responsible_event_loop(), nullptr, GC::create_function(GC::Heap::the(), GC::captures(realm, job, value, registration), [](auto& realm, auto& job, auto& value, auto& registration) {
            HTML::TemporaryExecutionContext const context(realm, HTML::TemporaryExecutionContext::CallbacksEnabled::Yes);
            // 1. Let convertedValue be null.
            // 2. If job’s job type is either register or update, set convertedValue to the result of
            //    getting the service worker registration object that represents value in job’s client.
            // 3. Else, set convertedValue to value, in job’s client's Realm.
            // 4. Resolve job’s job promise with convertedValue.
            WebIDL::resolve_promise(*job->job_promise, converted_job_value(job, registration, value));
        }));
    }

    // 2. For each equivalentJob in job’s list of equivalent jobs:
    for (auto& equivalent_job : job->list_of_equivalent_jobs) {
        // 1. If equivalentJob’s client is null, continue.
        if (!equivalent_job->client)
            continue;
        make_registration_object_ahead(equivalent_job, registration);

        // 2. Queue a task, on equivalentJob’s client's responsible event loop using the DOM manipulation task source,
        //    to run the following substeps:
        auto& realm = equivalent_job->client->realm();
        HTML::queue_a_task(HTML::Task::Source::DOMManipulation, equivalent_job->client->responsible_event_loop(), nullptr, GC::create_function(GC::Heap::the(), GC::captures(realm, equivalent_job, value, registration), [](auto& realm, auto& equivalent_job, auto& value, auto& registration) {
            HTML::TemporaryExecutionContext const context(realm, HTML::TemporaryExecutionContext::CallbacksEnabled::Yes);
            // 1. Let convertedValue be null.
            // 2. If equivalentJob’s job type is either register or update, set convertedValue to the result of
            //    getting the service worker registration object that represents value in equivalentJob’s client.
            // 3. Else, set convertedValue to value, in equivalentJob’s client's Realm.
            // 4. Resolve equivalentJob’s job promise with convertedValue.
            WebIDL::resolve_promise(*equivalent_job->job_promise, converted_job_value(equivalent_job, registration, value));
        }));
    }
}

// https://w3c.github.io/ServiceWorker/#reject-job-promise-algorithm
template<typename Error>
static void reject_job_promise(GC::Ref<Job> job, Utf16String message)
{
    // 1. If job’s client is not null, queue a task, on job’s client's responsible event loop using the DOM manipulation task source,
    //    to reject job’s job promise with a new exception with errorData and a user agent-defined message, in job’s client's Realm.
    if (job->client) {
        auto& realm = job->client->realm();
        HTML::queue_a_task(HTML::Task::Source::DOMManipulation, job->client->responsible_event_loop(), nullptr, GC::create_function(GC::Heap::the(), GC::captures(realm, job, message), [](auto& realm, auto& job, auto& message) {
            HTML::TemporaryExecutionContext const context(realm, HTML::TemporaryExecutionContext::CallbacksEnabled::Yes);
            WebIDL::reject_promise(*job->job_promise, Error::create(realm, message));
        }));
    }

    // 2. For each equivalentJob in job’s list of equivalent jobs:
    for (auto& equivalent_job : job->list_of_equivalent_jobs) {
        // 1. If equivalentJob’s client is null, continue.
        if (!equivalent_job->client)
            continue;

        // 2. Queue a task, on equivalentJob’s client's responsible event loop using the DOM manipulation task source,
        //    to reject equivalentJob’s job promise with a new exception with errorData and a user agent-defined message,
        //    in equivalentJob’s client's Realm.
        auto& realm = equivalent_job->client->realm();
        HTML::queue_a_task(HTML::Task::Source::DOMManipulation, equivalent_job->client->responsible_event_loop(), nullptr, GC::create_function(GC::Heap::the(), GC::captures(realm, equivalent_job, message), [](auto& realm, auto& equivalent_job, auto& message) {
            HTML::TemporaryExecutionContext const context(realm, HTML::TemporaryExecutionContext::CallbacksEnabled::Yes);
            WebIDL::reject_promise(*equivalent_job->job_promise, Error::create(realm, message));
        }));
    }
}

// https://w3c.github.io/ServiceWorker/#schedule-job-algorithm
void schedule_job(JS::VM& vm, GC::Ref<Job> job)
{
    // 1. Let jobQueue be null.
    // Note: See below for how we ensure job queue

    // 2. Let jobScope be job’s scope url, serialized.
    // FIXME: Suspect that spec should specify to not use fragment here
    auto job_scope = job->scope_url.serialize().to_byte_string();

    // 3. If scope to job queue map[jobScope] does not exist, set scope to job queue map[jobScope] to a new job queue.
    // 4. Set jobQueue to scope to job queue map[jobScope].
    auto& job_queue = *scope_to_job_queue_map().ensure(job_scope, [] {
        return make<JobQueue>();
    });

    // 5. If jobQueue is empty, then:
    if (job_queue.is_empty()) {
        // 2. Set job’s containing job queue to jobQueue, and enqueue job to jobQueue.
        job->containing_job_queue = &job_queue;
        job_queue.append(job);
        run_job(vm, job_queue);
    }
    // 6. Else:
    else {
        // 1. Let lastJob be the element at the back of jobQueue.
        auto& last_job = job_queue.last();

        // 2. If job is equivalent to lastJob and lastJob’s job promise has not settled, append job to lastJob’s list of equivalent jobs.
        // FIXME: There's no WebIDL AO that corresponds to checking if an ECMAScript promise has settled
        if (job == last_job && !as<JS::Promise>(*job->job_promise->promise()).is_handled()) {
            last_job->list_of_equivalent_jobs.append(job);
        }
        // 3. Else, set job’s containing job queue to jobQueue, and enqueue job to jobQueue.
        else {
            job->containing_job_queue = &job_queue;
            job_queue.append(job);
        }
    }
}

}
