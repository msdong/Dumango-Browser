/*
 * Copyright (c) 2024, Andrew Kaster <andrew@ladybird.org>
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/HashMap.h>
#include <AK/Hex.h>
#include <AK/Mutex.h>
#include <AK/NeverDestroyed.h>
#include <AK/NonnullOwnPtr.h>
#include <AK/RefCounted.h>
#include <AK/TemporaryChange.h>
#include <LibCrypto/Hash/Hash.h>
#include <LibGC/Heap.h>
#include <LibJS/Runtime/Object.h>
#include <LibJS/Runtime/VM.h>
#include <LibTextCodec/Decoder.h>
#include <LibURL/URL.h>
#include <LibURL/Parser.h>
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
#include <LibWeb/HTML/MessageEvent.h>
#include <LibWeb/HTML/MessagePort.h>
#include <LibWeb/HTML/StructuredSerialize.h>
#include <LibWeb/Bindings/RustInterface.h>
#include <LibWeb/HTML/WorkerAgentParent.h>
#include <LibWeb/ServiceWorker/EventNames.h>
#include <LibWeb/ServiceWorker/FetchEventData.h>
#include <LibWeb/HTML/Focus.h>
#include <LibWeb/HTML/LocalNavigable.h>
#include <LibWeb/HTML/NavigationObserver.h>
#include <LibWeb/Page/Page.h>
#include <LibWeb/Platform/Timer.h>
#include <LibWeb/StorageAPI/StorageKey.h>
#include <LibWeb/DOM/Document.h>
#include <LibWeb/HTML/Navigator.h>
#include <LibWeb/HTML/Window.h>
#include <LibWeb/ServiceWorker/Job.h>
#include <LibWeb/ServiceWorker/ServiceWorker.h>
#include <LibWeb/ServiceWorker/ServiceWorkerContainer.h>
#include <LibWeb/ServiceWorker/ServiceWorkerRegistration.h>
#include <LibWeb/ServiceWorker/Registration.h>
#include <LibWeb/WebIDL/DOMException.h>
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
static void try_activate(Registration&);
static bool registration_is_used_by_a_client(ServiceWorkerRecord const&);
static bool run_service_worker(GC::Ref<Job>, ServiceWorkerRecord&, Registration&);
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
    visitor.visit(requesting_agent);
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

static HashMap<HTML::WorkerAgentParent const*, NonnullRefPtr<Registration>>& registrations_of_evaluating_workers();

// The workers that hold roots of cells of this agent's heap: their agent and port.
static Vector<WeakPtr<ServiceWorkerRecord>>& workers_holding_roots()
{
    static thread_local Vector<WeakPtr<ServiceWorkerRecord>> workers;
    return workers;
}

static void note_worker_holds_roots(ServiceWorkerRecord& worker)
{
    auto& workers = workers_holding_roots();
    workers.remove_all_matching([](auto const& record) { return !record || (!record->agent && !record->outside_port); });
    for (auto const& record : workers) {
        if (record.ptr() == &worker)
            return;
    }
    workers.append(worker);
}

void forget_job_queues_of_this_agent()
{
    scope_to_job_queue_map().clear();
    // NB: The registrations hold their workers, whose roots must go before the heap of this agent, also those of a
    //     registration a ServiceWorkerRegistration object still holds.
    registrations_of_evaluating_workers().clear();
    for (auto& record : workers_holding_roots()) {
        if (!record)
            continue;
        record->agent = nullptr;
        record->outside_port = nullptr;
    }
    workers_holding_roots().clear();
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
    ServiceWorkerRecord* newest_worker() const { return m_newest_worker.ptr(); }

    OrderedHashMap<URL::URL, GC::Ref<Fetch::Infrastructure::ResponseView>>& updated_resource_map() { return m_map; }
    bool has_updated_resources() const { return m_has_updated_resources; }
    void set_has_updated_resources(bool b) { m_has_updated_resources = b; }

    // NB: The SHA-256 digest of the fetched top-level script's body, which stands in for its bytes in the
    //     byte-for-byte comparison of the Update algorithm.
    Optional<String> const& script_digest() const { return m_script_digest; }
    void set_script_digest(Optional<String> digest) { m_script_digest = move(digest); }
    Optional<ServiceWorkerScriptResource>& script_resource() { return m_script_resource; }
    // The module scripts the top-level script imports, which become the new worker's script resource map.
    Vector<ServiceWorkerScriptResource>& imported_resources() { return m_imported_resources; }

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
    //     reach them through this state. Another process may replace the registration's worker while the scripts are
    //     fetched (see Registration::apply_stored_change()), so the state keeps the worker alive itself.
    NonnullRefPtr<Registration> m_registration;
    RefPtr<ServiceWorkerRecord> m_newest_worker;
    OrderedHashMap<URL::URL, GC::Ref<Fetch::Infrastructure::ResponseView>> m_map;
    bool m_has_updated_resources { false };
    Optional<String> m_script_digest;
    Optional<ServiceWorkerScriptResource> m_script_resource;
    Vector<ServiceWorkerScriptResource> m_imported_resources;
};

GC_DEFINE_ALLOCATOR(UpdateAlgorithmState);

static Optional<ServiceWorkerScriptResource> script_resource_from(Fetch::Infrastructure::ResponseView const& response, Fetch::Infrastructure::FetchAlgorithms::BodyBytes const& body_bytes)
{
    auto const* bytes = body_bytes.get_pointer<Core::ImmutableBytes>();
    if (!bytes || response.is_network_error() || !response.url().has_value())
        return {};
    ServiceWorkerScriptResource resource;
    resource.url = *response.url();
    resource.url.set_blob_url_entry({});
    resource.status = response.status();
    resource.status_message = response.status_message();
    resource.headers = response.header_list()->headers();
    resource.body = *bytes;
    return resource;
}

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

struct ImportComparison : public RefCounted<ImportComparison> {
    GC_HOLDS_NO_CELL_EDGES;
    size_t remaining { 0 };
};

struct StoredImportBody {
    GC_HOLDS_NO_CELL_EDGES;
    Core::ImmutableBytes bytes;
};

struct ImportFetch : public RefCounted<ImportFetch> {
    GC_HOLDS_NO_CELL_EDGES;
    bool finished { false };
};

static void finish_import_comparison(ImportComparison& comparison, GC::Ref<GC::Function<void()>> done)
{
    if (--comparison.remaining == 0)
        done->function()();
}

// https://w3c.github.io/ServiceWorker/#update-algorithm, step 21 of the perform the fetch hook: the scripts the newest
// worker imported are fetched again, and a change in any of them is an update, like one in the main script.
static void compare_imported_scripts(GC::Ref<Job> job, GC::Ref<UpdateAlgorithmState> state, GC::Ref<GC::Function<void()>> done)
{
    auto* newest_worker = state->newest_worker();
    if (state->has_updated_resources() || !newest_worker || !newest_worker->keeps_all_scripts) {
        done->function()();
        return;
    }

    auto find = [](Vector<ServiceWorkerScriptResource> const& resources, URL::URL const& url) -> ServiceWorkerScriptResource const* {
        for (auto const& resource : resources) {
            if (resource.url == url)
                return &resource;
        }
        return nullptr;
    };

    // NB: The module scripts were fetched again with the module graph of the main script.
    if (job->worker_type == WorkerType::Module) {
        auto const& fetched = state->imported_resources();
        bool changed = fetched.size() != newest_worker->imported_scripts.size();
        for (auto const& stored : newest_worker->imported_scripts) {
            auto const* resource = find(fetched, stored.url);
            if (!resource || resource->body.bytes() != stored.body.bytes())
                changed = true;
        }
        if (changed)
            state->set_has_updated_resources(true);
        done->function()();
        return;
    }

    if (!job->client || newest_worker->imported_scripts.is_empty()) {
        done->function()();
        return;
    }

    auto comparison = adopt_ref(*new ImportComparison);
    comparison->remaining = newest_worker->imported_scripts.size() + 1;

    auto& realm = job->client->realm();
    auto& registration = state->registration();
    // 1. For each importUrl → storedResponse of newestWorker’s script resource map:
    for (auto const& stored : newest_worker->imported_scripts) {
        // 1. If importUrl is url, then continue.
        if (stored.url == job->script_url) {
            finish_import_comparison(*comparison, done);
            continue;
        }

        // 2. Let importRequest be a new request whose url is importUrl, client is job’s client, destination is
        //    "script", parser metadata is "not parser-inserted", and whose use-URL-credentials flag is set.
        auto request = Fetch::Infrastructure::Request::create();
        request->set_url(stored.url);
        request->set_client(job->client->address());
        request->set_destination(Fetch::Infrastructure::Request::Destination::Script);
        request->set_parser_metadata(Fetch::Infrastructure::Request::ParserMetadata::NotParserInserted);
        request->set_use_url_credentials(true);
        request->set_service_workers_mode(Fetch::Infrastructure::Request::ServiceWorkersMode::None);

        // 3. Set importRequest’s cache mode to "no-cache" if any of the following are true: registration’s update via
        //    cache mode is "none", job’s force bypass cache flag is set, registration is stale.
        if (registration.update_via_cache() == ServiceWorkerUpdateViaCache::None || job->force_cache_bypass || registration.is_stale())
            request->set_cache_mode(HTTP::CacheMode::NoCache);

        // 4. Let fetchedResponse be the result of fetching importRequest.
        Fetch::Infrastructure::FetchAlgorithms::Input fetch_algorithms_input { Fetch::Engine::BodyIntent::ConsumeForCallback };
        auto import_fetch = adopt_ref(*new ImportFetch);
        fetch_algorithms_input.process_response_consume_body = GC::create_function(GC::Heap::the(), GC::captures(state, done, comparison, import_fetch, StoredImportBody { stored.body }), [](auto& state, auto& done, auto& comparison, auto& import_fetch, auto& stored_body, GC::Ref<Fetch::Infrastructure::ResponseView> response, Fetch::Infrastructure::FetchAlgorithms::BodyBytes body_bytes) {
            if (import_fetch->finished)
                return;
            import_fetch->finished = true;
            // 7. If fetchedResponse’s cache state is not "local", set registration’s last update check time to the
            //    current time.
            if (response->cache_state() != Fetch::Infrastructure::Response::CacheState::Local)
                state->registration().set_last_update_check_time(MonotonicTime::now());

            // 8. If fetchedResponse is a bad import script response, continue.
            // 9. If fetchedResponse’s body is not byte-for-byte identical with storedResponse’s unsafe response’s body,
            //    set hasUpdatedResources to true.
            // 5. Set updatedResourceMap[importRequest’s url] to fetchedResponse.
            auto resource = script_resource_from(*response, body_bytes);
            if (resource.has_value() && Fetch::Infrastructure::is_ok_status(resource->status)) {
                if (resource->body.bytes() != stored_body.bytes.bytes())
                    state->set_has_updated_resources(true);
                state->imported_resources().append(resource.release_value());
            }
            finish_import_comparison(*comparison, done);
        });
        // NB: A stopped fetch counts as a bad import script response.
        auto fetch_controller = Fetch::Fetching::fetch(realm, request, Fetch::Infrastructure::FetchAlgorithms::create(move(fetch_algorithms_input)));
        fetch_controller->set_stop_steps(GC::create_function(realm.heap(), GC::captures(done, comparison, import_fetch), [](auto& done, auto& comparison, auto& import_fetch) {
            if (import_fetch->finished)
                return;
            import_fetch->finished = true;
            finish_import_comparison(*comparison, done);
        }));
    }
    finish_import_comparison(*comparison, done);
}

// The steps of the Update algorithm after the scripts were fetched and compared, from step 9 on.
static void continue_update_after_fetch(GC::Ref<Job> job, GC::Ref<UpdateAlgorithmState> state)
{
    auto& vm = JS::VM::the();
    auto& registration = state->registration();
    auto* newest_worker = state->newest_worker();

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
    worker->imported_scripts = move(state->imported_resources());
    worker->keeps_all_scripts = true;

    // FIXME: 12. Append url to worker’s set of used scripts.
    // FIXME: 13. Set worker’s script resource’s policy container to policyContainer.
    // FIXME: 14. Let forceBypassCache be true if job’s force bypass cache flag is set, and false otherwise.

    // 15. Let runResult be the result of running the Run Service Worker algorithm with worker and forceBypassCache.
    auto run_result = run_service_worker(job, worker, registration);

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
}

// https://w3c.github.io/ServiceWorker/#update-algorithm
static bool client_document_is_gone(Job const& job)
{
    if (!job.client)
        return false;
    auto document = job.client->responsible_document();
    return document && document->has_been_destroyed();
}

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

    // NB: The scripts are fetched for the client, whose tasks no longer run once its document is gone.
    if (client_document_is_gone(*job)) {
        reject_job_promise<WebIDL::AbortError>(job, "The document that started the Service Worker job is gone"_utf16);
        if (!newest_worker)
            Registration::remove(registration->storage_key(), registration->scope_url());
        finish_job(vm, job);
        return;
    }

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
                ? GC::create_function(GC::Heap::the(), GC::captures(state, process_custom_fetch_response), [](auto& state, auto& process_custom_fetch_response, GC::Ref<Fetch::Infrastructure::ResponseView> response, Fetch::Infrastructure::FetchAlgorithms::BodyBytes body_bytes) {
                      // NB: The worker runs the modules its script imports from its script resource map.
                      if (auto resource = script_resource_from(*response, body_bytes); resource.has_value() && Fetch::Infrastructure::is_ok_status(resource->status)) {
                          state->imported_resources().remove_all_matching([&](auto const& imported) { return imported.url == resource->url; });
                          state->imported_resources().append(resource.release_value());
                      }
                      process_custom_fetch_response->function()(response, move(body_bytes));
                  })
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
        if (job->abandoned)
            return;
        auto& vm = JS::VM::the();
        auto& registration = state->registration();
        auto* newest_worker = state->newest_worker();

        // 8. If script is null or Is Async Module with script’s record, script’s base URL, and « » is true, then:
        // FIXME: Reject async modules
        if (!script) {
            job->fetching_scripts = false;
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

        // NB: Step 21 of the perform the fetch hook, and the module scripts the top-level script imports: a change in
        //     any script the worker runs is an update.
        compare_imported_scripts(job, state, GC::create_function(GC::Heap::the(), GC::captures(job, state), [](auto& job, auto& state) {
            if (job->abandoned)
                return;
            job->fetching_scripts = false;
            continue_update_after_fetch(job, state);
        }));
    });

    // 7. Switching on job’s worker type, run these substeps with the following options:
    job->fetching_scripts = true;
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
    //     registration is cleared right away, unless its own worker unregistered it: that worker goes on until it
    //     ends, so that it can still answer and reach its clients, as sites do that unregister a broken worker.
    if (job->requesting_agent) {
        for (auto const* worker : { registration->installing_worker(), registration->waiting_worker(), registration->active_worker() }) {
            if (worker && worker->agent.ptr() == job->requesting_agent.ptr()) {
                Registration::keep_until_cleared(registration);
                finish_job(vm, job);
                return;
            }
        }
    }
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

ServiceWorkerScriptResource isolated_copy(ServiceWorkerScriptResource const& resource)
{
    ServiceWorkerScriptResource copy;
    copy.url = URL::Parser::basic_parse(resource.url.serialize()).value_or(resource.url);
    copy.status = resource.status;
    copy.status_message = ByteString { resource.status_message.view() };
    copy.headers.ensure_capacity(resource.headers.size());
    for (auto const& header : resource.headers)
        copy.headers.unchecked_append({ ByteString { header.name.view() }, ByteString { header.value.view() } });
    copy.body = resource.body;
    return copy;
}

// NB: The service workers of this thread that run, by their agent.
static HashMap<HTML::WorkerAgentParent const*, WeakPtr<ServiceWorkerRecord>>& workers_by_agent()
{
    static thread_local HashMap<HTML::WorkerAgentParent const*, WeakPtr<ServiceWorkerRecord>> workers;
    return workers;
}

// NB: The registration whose update runs a worker, while the worker is in none of the registration's slots yet: its script
//     may already use the Clients API as it is evaluated.
static HashMap<HTML::WorkerAgentParent const*, NonnullRefPtr<Registration>>& registrations_of_evaluating_workers()
{
    static thread_local HashMap<HTML::WorkerAgentParent const*, NonnullRefPtr<Registration>> registrations;
    return registrations;
}

static thread_local Registration* s_registration_updating_worker = nullptr;

static void remember_registration_of_evaluating_worker(HTML::WorkerAgentParent const& agent, Registration& registration)
{
    auto& registrations = registrations_of_evaluating_workers();
    registrations.remove_all_matching([](auto const* agent, auto const&) {
        auto worker = workers_by_agent().get(agent);
        return !worker.has_value() || !*worker || (*worker)->agent.ptr() != agent;
    });
    registrations.set(&agent, registration);
}

static HashMap<u64, ServiceWorkerImportedScripts>& imported_scripts_for_workers()
{
    static NeverDestroyed<HashMap<u64, ServiceWorkerImportedScripts>> scripts;
    return *scripts;
}

void hand_over_service_worker_imported_scripts(u64 owner_token, ServiceWorkerImportedScripts scripts)
{
    MutexLocker locker(s_script_resources_mutex);
    imported_scripts_for_workers().set(owner_token, move(scripts));
}

Optional<ServiceWorkerImportedScripts> take_service_worker_imported_scripts(u64 owner_token)
{
    MutexLocker locker(s_script_resources_mutex);
    return imported_scripts_for_workers().take(owner_token);
}

void record_imported_script(HTML::WorkerAgentParent const& agent, ServiceWorkerScriptResource resource)
{
    // NB: A worker that an update evaluates is in no registration yet, so the worker is found by its agent.
    auto found = workers_by_agent().get(&agent);
    if (!found.has_value() || !*found || (*found)->agent.ptr() != &agent)
        return;
    auto& worker = **found;
    // NB: Only a worker that is being installed adds to its scripts; one that was installed runs what it has.
    if (worker.state != ServiceWorkerState::Parsed && worker.state != ServiceWorkerState::Installing)
        return;
    worker.classic_scripts_imported = true;
    worker.imported_scripts.remove_all_matching([&](auto const& imported) { return imported.url == resource.url; });
    worker.imported_scripts.append(move(resource));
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
    GC::RootVector<GC::Ref<HTML::EnvironmentSettingsObject>> clients;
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

ServiceWorkerClientInfo client_info(HTML::EnvironmentSettingsObject& client)
{
    ServiceWorkerClientInfo info;
    info.id = Utf16String::from_utf8(client.id.to_string());
    info.url = client.creation_url;
    info.url.set_blob_url_entry({});
    info.frame_type = ServiceWorkerClientInfo::FrameType::TopLevel;
    auto document = client.responsible_document();
    if (!document)
        return info;
    // https://w3c.github.io/ServiceWorker/#get-frametype-algorithm
    if (document->navigable() && document->navigable()->parent())
        info.frame_type = ServiceWorkerClientInfo::FrameType::Nested;
    // https://w3c.github.io/ServiceWorker/#clients-getall, steps that create a window client: the visibilityState of
    // the client's document, the result of the has focus steps for it, and the list of the ancestor origins of its
    // Location object.
    info.visible = document->visibility_state() == HTML::VisibilityState::Visible;
    info.focused = document->has_focus();
    if (auto const& ancestor_origins = document->internal_ancestor_origin_objects_list(); ancestor_origins.has_value()) {
        for (auto const& origin : *ancestor_origins)
            info.ancestor_origins.append(origin.serialize());
    }
    return info;
}

// The worker of the registration that runs in the agent, and that registration; a worker whose script is evaluated for an
// update is in no slot of its registration yet.
struct WorkerOfAgent {
    Registration* registration { nullptr };
    RefPtr<ServiceWorkerRecord> worker;
};

static WorkerOfAgent worker_of_agent(HTML::WorkerAgentParent const& agent)
{
    WorkerOfAgent result;
    auto* registration = Registration::for_agent(agent);
    if (registration) {
        for (auto* candidate : { registration->installing_worker(), registration->waiting_worker(), registration->active_worker() }) {
            if (candidate && candidate->agent.ptr() == &agent)
                result.worker = candidate;
        }
    } else if (auto evaluating = workers_by_agent().get(&agent); evaluating.has_value() && *evaluating && (*evaluating)->agent.ptr() == &agent && (*evaluating)->state == ServiceWorkerState::Parsed) {
        if (auto found = registrations_of_evaluating_workers().get(&agent); found.has_value()) {
            registration = *found;
            result.worker = *evaluating;
        }
    }
    if (result.worker)
        result.registration = registration;
    return result;
}

// The window client of the storage key whose id is the given one.
static GC::Ptr<HTML::EnvironmentSettingsObject> window_client_with_id(StorageAPI::StorageKey const& storage_key, Utf16String const& id)
{
    GC::Ptr<HTML::EnvironmentSettingsObject> found;
    for_each_window_client(storage_key, [&](HTML::EnvironmentSettingsObject& client) {
        if (!found && Utf16String::from_utf8(client.id.to_string()) == id)
            found = client;
    });
    return found;
}

ServiceWorkerClientsAnswer run_clients_command(HTML::WorkerAgentParent const& agent, ServiceWorkerClientsCommand const& command)
{
    ServiceWorkerClientsAnswer answer;
    auto [registration, worker] = worker_of_agent(agent);
    if (!registration || !worker)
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
            // NB: That lets the waiting worker of the registration the client leaves activate once nothing uses it.
            if (client.active_service_worker)
                handle_client_unload(client);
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
    case ServiceWorkerClientsCommand::Operation::Update:
    case ServiceWorkerClientsCommand::Operation::Unregister:
    case ServiceWorkerClientsCommand::Operation::Navigate:
        return answer;
    // https://w3c.github.io/ServiceWorker/#client-focus
    // NB: The worker has checked that it handles a click on a notification, which is the user activation focus() needs.
    case ServiceWorkerClientsCommand::Operation::Focus: {
        auto client = window_client_with_id(registration->storage_key(), command.client_id);
        if (!client)
            return answer;
        auto document = client->responsible_document();
        if (!document || !document->navigable())
            return answer;
        // 4.1. Let browsingContext be the context object's associated service worker client's global object's browsing
        //      context.
        // 4.2. Run the focusing steps with browsingContext.
        HTML::run_focusing_steps(document);
        // NB: The browser brings the tab of the client to the front, which gives its top-level traversable system focus.
        //     It does so after this answer, so the client counts as focused, as it is once that happens.
        document->page().client().page_did_request_focus_from_service_worker();
        // 4.3-4.6. Let frameType, visibilityState, focusState and ancestorOriginsList be those of browsingContext's
        //          active document, and create a window client with them.
        auto info = client_info(*client);
        info.focused = true;
        answer.clients.append(move(info));
        answer.succeeded = true;
        return answer;
    }
    // https://w3c.github.io/ServiceWorker/#dom-serviceworkerglobalscope-skipwaiting
    case ServiceWorkerClientsCommand::Operation::SkipWaiting:
        // 1. Set service worker's skip waiting flag.
        worker->skip_waiting = true;
        // 2. Invoke Try Activate with service worker's containing service worker registration.
        try_activate(*registration);
        answer.succeeded = true;
        return answer;
    // https://w3c.github.io/ServiceWorker/#dom-client-postmessage-message-options
    case ServiceWorkerClientsCommand::Operation::PostMessage: {
        // 2. Let targetClient be null.
        // 3. For each service worker client client: if client is the context object's service worker client, set
        //    targetClient to client, and break.
        auto target_client = window_client_with_id(registration->storage_key(), command.client_id);
        // 4. If targetClient is null, return.
        if (!target_client)
            return answer;
        auto document = target_client->responsible_document();
        if (!document || !document->window())
            return answer;
        // 5. Let destination be the ServiceWorkerContainer object whose associated service worker client is targetClient.
        auto destination = GC::Ref { *document->window()->navigator()->service_worker() };
        // 6. Add a task that runs the following steps to destination's client message queue:
        struct PostedMessage {
            GC_HOLDS_NO_CELL_EDGES;
            Vector<u8> data;
            RefPtr<ServiceWorkerRecord> worker;
            URL::Origin origin;
        };
        PostedMessage posted { command.message_data, worker, worker->script_url.origin() };
        HTML::queue_a_task(HTML::Task::Source::DOMManipulation, nullptr, nullptr, GC::create_function(GC::Heap::the(), GC::captures(destination, *target_client, move(posted)), [](auto& destination, auto& client, auto& posted) {
            auto const& worker = posted.worker;
            auto const& origin = posted.origin;
            auto const& message_data = posted.data;
            auto& realm = client.realm();
            HTML::TemporaryExecutionContext const context(realm, HTML::TemporaryExecutionContext::CallbacksEnabled::Yes);
            // 1. Let origin be the serialization of incumbentSettings's origin.
            // 2. Let source be a ServiceWorker object, which represents incumbentGlobal's service worker.
            auto source = client.get_service_worker_object(worker.ptr());
            // 3. Let deserializeRecord be StructuredDeserializeWithTransfer(serializeWithTransferResult, destination's
            //    relevant realm).
            auto deserialized = HTML::structured_deserialize(realm.vm(), HTML::create_ipc_serialization_record(message_data.span(), {}), realm);
            // If this throws an exception, catch it, fire an event named messageerror at destination, using
            // MessageEvent, with the origin attribute initialized to origin and the source attribute initialized to
            // source, and then abort these steps.
            HTML::MessageEventInit init;
            init.wrapper_source = Bindings::wrap(Bindings::host_defined_wrapper_world(realm), realm, source);
            if (deserialized.is_error()) {
                destination->dispatch_event(HTML::create_message_event(realm, HTML::EventNames::messageerror, init, origin));
                return;
            }
            // 4-7. Dispatch an event named message at destination, using MessageEvent, with the origin attribute
            //      initialized to origin, the source attribute initialized to source, the data attribute initialized
            //      to messageClone, and the ports attribute initialized to newPorts.
            init.data = deserialized.release_value();
            destination->dispatch_event(HTML::create_message_event(realm, HTML::EventNames::message, init, origin));
        }));
        answer.succeeded = true;
        return answer;
    }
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

// https://w3c.github.io/ServiceWorker/#client-navigate, the steps that run on the client's event loop: a navigation of
// a window client that a worker started, which ends once the client's navigable has the document it navigated to.
class ClientNavigation final : public GC::Cell {
    GC_CELL(ClientNavigation, GC::Cell);
    GC_DECLARE_ALLOCATOR(ClientNavigation);

public:
    ClientNavigation(GC::Ref<GC::Function<void(ServiceWorkerClientsAnswer)>> on_answer, GC::Ref<HTML::LocalNavigable> navigable, GC::Ref<DOM::Document> old_document, URL::URL target_url, URL::Origin worker_origin)
        : m_on_answer(on_answer)
        , m_navigable(navigable)
        , m_old_document(old_document)
        , m_target_url(move(target_url))
        , m_worker_origin(move(worker_origin))
    {
    }

    void set_observer(GC::Ref<HTML::NavigationObserver> observer) { m_observer = observer; }
    void set_timer(GC::Ref<Platform::Timer> timer) { m_timer = timer; }

    void navigation_did_complete();
    void answer_error(Utf16String message);

private:
    virtual void visit_edges(GC::Cell::Visitor& visitor) override
    {
        Base::visit_edges(visitor);
        visitor.visit(m_on_answer);
        visitor.visit(m_navigable);
        visitor.visit(m_old_document);
        visitor.visit(m_observer);
        visitor.visit(m_timer);
    }

    void finish(ServiceWorkerClientsAnswer);

    GC::Ref<GC::Function<void(ServiceWorkerClientsAnswer)>> m_on_answer;
    GC::Ref<HTML::LocalNavigable> m_navigable;
    GC::Ref<DOM::Document> m_old_document;
    URL::URL m_target_url;
    URL::Origin m_worker_origin;
    GC::Ptr<HTML::NavigationObserver> m_observer;
    GC::Ptr<Platform::Timer> m_timer;
    bool m_answered { false };
};

GC_DEFINE_ALLOCATOR(ClientNavigation);

// The navigations of window clients that are not over yet, which keeps them alive until they are.
static Vector<GC::Root<ClientNavigation>>& pending_client_navigations()
{
    static NeverDestroyed<Vector<GC::Root<ClientNavigation>>> navigations;
    return *navigations;
}

void ClientNavigation::finish(ServiceWorkerClientsAnswer answer)
{
    if (m_answered)
        return;
    m_answered = true;
    if (m_observer)
        m_observer->set_navigation_complete({});
    if (m_timer)
        m_timer->stop();
    // NB: The stack keeps the callback alive once this navigation is no longer kept alive.
    auto on_answer = m_on_answer;
    pending_client_navigations().remove_all_matching([this](auto const& navigation) { return navigation.ptr() == this; });
    on_answer->function()(move(answer));
}

void ClientNavigation::answer_error(Utf16String message)
{
    ServiceWorkerClientsAnswer answer;
    answer.error_name = "TypeError"_utf16;
    answer.error_message = move(message);
    finish(move(answer));
}

void ClientNavigation::navigation_did_complete()
{
    auto document = m_navigable->has_been_destroyed() ? nullptr : m_navigable->active_document();
    // NB: A navigation that ends without a new document, and not at a fragment of the old one, failed, as one the user
    //     agent refused or that gave no document to show does.
    if (!document || (document == m_old_document && document->url() != m_target_url)) {
        answer_error("The navigation of the client failed"_utf16);
        return;
    }

    ServiceWorkerClientsAnswer answer;
    answer.succeeded = true;
    // 9.1. If browsingContext's Window object's environment settings object's creation URL's origin is not the same as
    //      the service worker's origin, resolve promise with null and abort these steps.
    auto& settings = document->relevant_settings_object();
    if (settings.creation_url.origin().is_same_origin(m_worker_origin)) {
        // 9.2. Let windowClient be the result of running Create Window Client algorithm with browsingContext's Window
        //      object's environment settings object, frameType, visibilityState, focusState, and ancestorOriginsList.
        answer.clients.append(client_info(settings));
    }
    finish(move(answer));
}

// https://w3c.github.io/ServiceWorker/#client-navigate
void run_navigate_command(HTML::WorkerAgentParent& agent, ServiceWorkerClientsCommand const& command, GC::Ref<GC::Function<void(ServiceWorkerClientsAnswer)>> on_answer)
{
    auto answer_type_error = [&](Utf16String message) {
        ServiceWorkerClientsAnswer answer;
        answer.error_name = "TypeError"_utf16;
        answer.error_message = move(message);
        on_answer->function()(move(answer));
    };
    auto [registration, worker] = worker_of_agent(agent);
    if (!registration || !worker || !command.url.has_value())
        return answer_type_error("The service worker cannot navigate clients"_utf16);

    // 6.1. Let browsingContext be the context object's associated service worker client's global object's browsing
    //      context.
    // 6.2. If browsingContext has discarded its Document, queue a task to reject promise with a TypeError, on
    //      serviceWorkerEventLoop, using the DOM manipulation task source, and abort these steps.
    auto client = window_client_with_id(registration->storage_key(), command.client_id);
    if (!client)
        return answer_type_error("The client is gone"_utf16);
    auto document = client->responsible_document();
    auto* navigable = document ? as_if<HTML::LocalNavigable>(document->navigable().ptr()) : nullptr;
    if (!document || !navigable || navigable->has_been_destroyed())
        return answer_type_error("The client is gone"_utf16);

    // 4. If this's associated service worker client's active service worker is not this's relevant global object's
    //    service worker, return a promise rejected with a TypeError.
    if (client->active_service_worker != worker)
        return answer_type_error("The service worker does not control the client"_utf16);

    auto navigation = GC::Heap::the().allocate<ClientNavigation>(on_answer, *navigable, *document, *command.url, worker->script_url.origin());
    pending_client_navigations().append(GC::make_root(navigation));

    auto observer = HTML::NavigationObserver::create(*navigable);
    observer->set_navigation_complete(GC::create_function(GC::Heap::the(), GC::captures(navigation), [](auto& navigation) {
        navigation->navigation_did_complete();
    }));
    navigation->set_observer(observer);
    // NB: A navigation that never ends, such as one of a navigable that goes away, rejects after a while, so that the
    //     promise of the worker settles.
    auto timer = Platform::Timer::create_single_shot(GC::Heap::the(), AK::Duration::from_seconds(60), GC::create_function(GC::Heap::the(), GC::captures(navigation), [](auto& navigation) {
        navigation->answer_error("The navigation of the client did not finish"_utf16);
    }));
    navigation->set_timer(timer);
    timer->start();

    // 6.3. Let navigateFailed be false.
    // 6.4. Navigate browsingContext to url, using browsingContext's associated Document, with exceptionsEnabled true.
    // 6.5. If this throws an exception, set navigateFailed to true.
    // 6.6. If navigateFailed is true, queue a task to reject promise with a TypeError.
    auto& realm = HTML::relevant_realm(*document);
    HTML::TemporaryExecutionContext const context(realm, HTML::TemporaryExecutionContext::CallbacksEnabled::Yes);
    if (auto result = navigable->navigate({ .url = *command.url, .source_document = document, .exceptions_enabled = true }); result.is_error())
        navigation->answer_error("The client could not be navigated"_utf16);
}

// NB: The answer goes to another thread, so its strings are copies of their own.
static Utf16String own_copy(Utf16View const& view)
{
    return Utf16String::from_utf16(view);
}

void run_registration_command(HTML::WorkerAgentParent& agent, ServiceWorkerClientsCommand const& command, GC::Ref<GC::Function<void(ServiceWorkerClientsAnswer)>> on_answer)
{
    auto answer_error = [&](Utf16String name, Utf16String message) {
        ServiceWorkerClientsAnswer answer;
        answer.error_name = move(name);
        answer.error_message = move(message);
        on_answer->function()(move(answer));
    };
    auto* registration = Registration::for_agent(agent);
    auto is_update = command.operation == ServiceWorkerClientsCommand::Operation::Update;
    if (!registration) {
        if (is_update)
            return answer_error("InvalidStateError"_utf16, "Service Worker registration has no worker to update"_utf16);
        // NB: Unregister of a registration that is gone resolves with false.
        on_answer->function()({ .succeeded = true, .clients = {}, .result = false, .error_name = {}, .error_message = {} });
        return;
    }

    auto& client = agent.outside_settings();
    auto& realm = client.realm();
    HTML::TemporaryExecutionContext const context(realm, HTML::TemporaryExecutionContext::CallbacksEnabled::Yes);
    auto promise = WebIDL::create_promise(realm);
    WebIDL::mark_promise_as_handled(*promise);

    GC::Ptr<Job> job;
    if (is_update) {
        // https://w3c.github.io/ServiceWorker/#dom-serviceworkerregistration-update
        // 2. Let newestWorker be the result of running Get Newest Worker algorithm passing registration.
        // 3. If newestWorker is null, return a promise rejected with an "InvalidStateError" DOMException.
        auto* newest_worker = registration->newest_worker();
        if (!newest_worker)
            return answer_error("InvalidStateError"_utf16, "Service Worker registration has no worker to update"_utf16);
        // 4. If this's relevant global object is a ServiceWorkerGlobalScope object, and its associated service worker's
        //    state is "installing", return a promise rejected with an "InvalidStateError" DOMException.
        if (auto const* installing = registration->installing_worker(); installing && installing->agent.ptr() == &agent)
            return answer_error("InvalidStateError"_utf16, "An installing service worker cannot update its registration"_utf16);
        // 6. Let job be the result of running Create Job with update, registration's storage key, registration's scope
        //    url, newestWorker's script url, promise, and this's relevant settings object.
        job = Job::create(Job::Type::Update, registration->storage_key(), registration->scope_url(), newest_worker->script_url, promise, client);
        // 7. Set job's worker type to newestWorker's type.
        job->worker_type = newest_worker->worker_type;
    } else {
        // https://w3c.github.io/ServiceWorker/#dom-serviceworkerregistration-unregister
        job = Job::create(Job::Type::Unregister, registration->storage_key(), registration->scope_url(), registration->scope_url(), promise, client);
        job->requesting_agent = agent;
    }

    auto on_fulfilled = GC::create_function(realm.heap(), GC::captures(on_answer), [](auto& on_answer, JS::Value value) -> WebIDL::ExceptionOr<JS::Value> {
        ServiceWorkerClientsAnswer answer;
        answer.succeeded = true;
        answer.result = value.is_boolean() ? value.as_bool() : true;
        on_answer->function()(move(answer));
        return JS::js_undefined();
    });
    auto on_rejected = GC::create_function(realm.heap(), GC::captures(on_answer), [](auto& on_answer, JS::Value reason) -> WebIDL::ExceptionOr<JS::Value> {
        ServiceWorkerClientsAnswer answer;
        if (auto* exception = reason.is_object() ? Bindings::dom_exception_from_object(reason.as_object()) : nullptr) {
            answer.error_name = own_copy(exception->name().view());
            answer.error_message = own_copy(exception->message().view());
        } else {
            answer.error_name = "TypeError"_utf16;
            answer.error_message = "Service Worker update failed"_utf16;
        }
        on_answer->function()(move(answer));
        return JS::js_undefined();
    });
    WebIDL::react_to_promise(*promise, on_fulfilled, on_rejected);

    // 8. Invoke Schedule Job with job.
    schedule_job(realm.vm(), *job);
}

void clear_registration_unregistered_by(HTML::WorkerAgentParent& agent)
{
    auto registration = Registration::take_kept_for_agent(agent);
    if (!registration)
        return;
    for (RefPtr<ServiceWorkerRecord> worker : { RefPtr { registration->installing_worker() }, RefPtr { registration->waiting_worker() }, RefPtr { registration->active_worker() } }) {
        if (!worker)
            continue;
        // NB: The agent that ends is not terminated again.
        if (worker->agent.ptr() == &agent) {
            worker->agent = nullptr;
            worker->outside_port = nullptr;
        } else {
            terminate_service_worker(*worker);
        }
        update_worker_state(*worker, ServiceWorkerState::Redundant);
    }
    update_registration_state(*registration, {}, {}, {});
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
        // NB: The worker stays the agent of the record during its grace period, so that the next client of the page
        //     can take it over; a worker that ended is started again.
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
        // NB: A client of the same page, such as the page that its client navigated to, takes the worker over, which
        //     then keeps what it holds in memory and needs not run its script again.
        if (auto document = client.responsible_document(); document && document->window() && client.execution_ready && !client.discarded()) {
            HTML::TemporaryExecutionContext const context(client.realm(), HTML::TemporaryExecutionContext::CallbacksEnabled::Yes);
            auto outside_port = HTML::MessagePort::create(client.realm());
            outside_port->set_message_event_target(document->window()->navigator()->service_worker());
            auto worker_object = client.get_service_worker_object(&worker);
            if (worker.agent->adopt_service_worker(client, worker_object, outside_port)) {
                worker.outside_port = outside_port;
                note_worker_holds_roots(worker);
                return true;
            }
        }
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
    // NB: A worker that runs for the first time is in no slot of its registration yet, see run_service_worker() below.
    if (s_registration_updating_worker) {
        options.name = Utf16String::from_utf8(s_registration_updating_worker->scope_url().serialize());
    } else if (auto storage_key = StorageAPI::obtain_a_storage_key(client); storage_key.has_value()) {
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
    note_worker_holds_roots(worker);
    ServiceWorkerImportedScripts imported_scripts;
    for (auto const& resource : worker.imported_scripts)
        imported_scripts.resources.append(isolated_copy(resource));
    imported_scripts.may_fetch_new = !worker.keeps_all_scripts || worker.state == ServiceWorkerState::Parsed || worker.state == ServiceWorkerState::Installing;
    Optional<ServiceWorkerScriptResource> script_resource;
    if (worker.script_resource.has_value())
        script_resource = isolated_copy(*worker.script_resource);
    worker.agent = HTML::WorkerAgentParent::create(worker.script_url, options, false, outside_port, client, worker_object, HTML::AgentType::ServiceWorker, move(script_resource), move(imported_scripts));
    if (worker.agent) {
        auto& workers = workers_by_agent();
        workers.remove_all_matching([](auto const& agent, auto const& record) { return !record || record->agent.ptr() != agent; });
        workers.set(worker.agent.ptr(), worker);
        if (s_registration_updating_worker)
            remember_registration_of_evaluating_worker(*worker.agent, *s_registration_updating_worker);
    }
    return true;
}

static bool run_service_worker(GC::Ref<Job> job, ServiceWorkerRecord& worker, Registration& registration)
{
    if (!job->client)
        return false;
    // NB: The worker's script runs as it starts, and may use the Clients API before the worker is in a slot of its
    //     registration: the registration is remembered for its agent.
    TemporaryChange updating { s_registration_updating_worker, &registration };
    return run_service_worker(worker, *job->client);
}

static void activate(Registration&);

// https://w3c.github.io/ServiceWorker/#dfn-use: a client uses a registration whose active worker is its active
// service worker.
static bool registration_is_used_by_a_client(ServiceWorkerRecord const& active)
{
    bool used = false;
    HTML::current_event_loop().for_each_environment_settings_object([&](HTML::EnvironmentSettingsObject& client) {
        if (used || client.discarded() || client.active_service_worker.ptr() != &active)
            return;
        if (auto document = client.responsible_document(); document && !document->is_fully_active())
            return;
        used = true;
    });
    return used;
}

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
    // NB: The clients of this thread are the ones known here; one of another tab's process does not hold the worker
    //     back.
    if (active && !waiting->skip_waiting && registration_is_used_by_a_client(*active))
        return;
    activate(registration);
}

void try_activate_registration(Registration& registration)
{
    try_activate(registration);
}

void abandon_jobs_of_destroyed_client(HTML::EnvironmentSettingsObject& client)
{
    GC::RootVector<GC::Ref<Job>> abandoned;
    for (auto& [scope, job_queue] : scope_to_job_queue_map()) {
        if (job_queue->is_empty())
            continue;
        auto job = job_queue->first();
        if (job->client.ptr() == &client && job->fetching_scripts)
            abandoned.append(job);
    }
    for (auto& job : abandoned) {
        auto& vm = JS::VM::the();
        reject_job_promise<WebIDL::AbortError>(job, "The document that started the Service Worker job is gone"_utf16);
        // NB: As for a script that could not be fetched, a registration without a worker goes.
        if (auto registration = Registration::get(job->storage_key, job->scope_url); registration.has_value() && !registration->newest_worker())
            Registration::remove(registration->storage_key(), registration->scope_url());
        finish_job(vm, job);
        job->abandoned = true;
    }
}

void handle_client_unload(HTML::EnvironmentSettingsObject& client)
{
    // https://w3c.github.io/ServiceWorker/#on-client-unload-algorithm
    // 1. Let registration be the service worker registration used by client.
    auto active = move(client.active_service_worker);
    if (!active)
        return;
    // 2. If registration is null, abort these steps.
    // 3. If any other service worker client is using registration, abort these steps.
    // 4. If registration is unregistered, invoke Try Clear Registration with registration.
    // 5. Invoke Try Activate with registration.
    // NB: The task runs once the client is gone from the event loop's list of environments.
    struct UnloadedClient {
        GC_HOLDS_NO_CELL_EDGES;
        RefPtr<ServiceWorkerRecord> active;
    };
    HTML::queue_a_task(HTML::Task::Source::DOMManipulation, nullptr, nullptr, GC::create_function(GC::Heap::the(), GC::captures(UnloadedClient { move(active) }), [](auto& unloaded) {
        auto const& active = unloaded.active;
        if (registration_is_used_by_a_client(*active))
            return;
        for (auto& registration : Registration::all_of_this_agent()) {
            if (registration->active_worker() == active.ptr())
                try_activate(*registration);
        }
    }));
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
    // NB: An abandoned job left its queue already.
    if (job->abandoned)
        return;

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
