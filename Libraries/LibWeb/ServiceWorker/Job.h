/*
 * Copyright (c) 2024, Andrew Kaster <andrew@ladybird.org>
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/Types.h>
#include <LibURL/URL.h>
#include <LibWeb/Bindings/ServiceWorkerRegistration.h>
#include <LibWeb/Bindings/Worker.h>
#include <LibWeb/Forward.h>
#include <LibWeb/StorageAPI/StorageKey.h>

namespace Web::ServiceWorker {

struct Job;
using JobQueue = GC::RootVector<GC::Ref<Job>>;

// https://w3c.github.io/ServiceWorker/#dfn-job
// FIXME: Consider not making this GC allocated, and give a special JobQueue class responsibility for its referenced GC objects
struct Job : public JS::Cell {
    GC_CELL(Job, JS::Cell)
    GC_DECLARE_ALLOCATOR(Job);

public:
    enum class Type : u8 {
        Register,
        Update,
        Unregister,
    };

    // https://w3c.github.io/ServiceWorker/#create-job
    static GC::Ref<Job> create(Type, StorageAPI::StorageKey, URL::URL scope_url, URL::URL script_url, GC::Ptr<WebIDL::Promise>, GC::Ptr<HTML::EnvironmentSettingsObject> client);

    virtual ~Job() override;

    Type job_type;                      // https://w3c.github.io/ServiceWorker/#dfn-job-type
    StorageAPI::StorageKey storage_key; // https://w3c.github.io/ServiceWorker/#job-storage-key
    URL::URL scope_url;
    URL::URL script_url;
    WorkerType worker_type = WorkerType::Classic;
    // FIXME: The spec sometimes omits setting update_via_cache after CreateJob. Default to the default value for ServiceWorkerRegistrations
    ServiceWorkerUpdateViaCache update_via_cache = ServiceWorkerUpdateViaCache::Imports;
    GC::Ptr<HTML::EnvironmentSettingsObject> client = nullptr;

    // NB: The agent of the service worker that unregisters its own registration, which keeps running until it ends.
    GC::Ptr<HTML::WorkerAgentParent> requesting_agent = nullptr;
    Optional<URL::URL> referrer;
    // FIXME: Spec just references this as an ECMAScript promise https://github.com/w3c/ServiceWorker/issues/1731
    GC::Ptr<WebIDL::Promise> job_promise = nullptr;
    RawPtr<JobQueue> containing_job_queue = nullptr;
    Vector<GC::Ref<Job>> list_of_equivalent_jobs;
    bool force_cache_bypass = false;
    // NB: Set while the scripts of an update are fetched; a job whose client goes away then is abandoned, as the fetch
    //     would wait for tasks of the client that never run. An abandoned job has left its job queue.
    bool fetching_scripts = false;
    bool abandoned = false;

    // https://w3c.github.io/ServiceWorker/#dfn-job-equivalent
    friend bool operator==(Job const& a, Job const& b)
    {
        if (a.job_type != b.job_type)
            return false;
        switch (a.job_type) {
        case Type::Register:
        case Type::Update:
            return a.scope_url == b.scope_url
                && a.script_url == b.script_url
                && a.worker_type == b.worker_type
                && a.update_via_cache == b.update_via_cache;
        case Type::Unregister:
            return a.scope_url == b.scope_url;
        }
    }

private:
    virtual void visit_edges(JS::Cell::Visitor& visitor) override;

    Job(Type, StorageAPI::StorageKey, URL::URL scope_url, URL::URL script_url, GC::Ptr<WebIDL::Promise>, GC::Ptr<HTML::EnvironmentSettingsObject> client);
};

// https://w3c.github.io/ServiceWorker/#schedule-job-algorithm
void schedule_job(JS::VM&, GC::Ref<Job>);

// The queues of an agent hold roots, which have to go before its heap does.
void forget_job_queues_of_this_agent();

// https://w3c.github.io/ServiceWorker/#run-service-worker-algorithm
// Starts the worker for a client of it, unless it runs already.
struct ServiceWorkerRecord;
bool run_service_worker(ServiceWorkerRecord&, HTML::EnvironmentSettingsObject& client);
// Lets go of the agent that runs the active worker of a registration for a client that goes away, so that the next
// client runs the worker anew. Returns whether the agent was such a one.
bool release_active_worker_agent(HTML::WorkerAgentParent&, HTML::EnvironmentSettingsObject& client);
// Stops the workers of the site of the client and forgets its registrations at once, as the user deleted the data of the
// site: the client is no longer controlled, and no worker answers from a cache that is gone.
WEB_API void forget_service_workers_for_deleted_site_data(HTML::EnvironmentSettingsObject& client);
// https://w3c.github.io/ServiceWorker/#clients-interface
// Runs a command of the Clients object of the worker that the agent runs, for the clients of this thread: claim(),
// matchAll() and get(). The clients are the windows of this process; workers are not listed as clients.
struct ServiceWorkerClientsCommand;
struct ServiceWorkerClientsAnswer;
ServiceWorkerClientsAnswer run_clients_command(HTML::WorkerAgentParent const&, ServiceWorkerClientsCommand const&);

// What a service worker learns of a window client, as Client objects in its global show it.
ServiceWorkerClientInfo client_info(HTML::EnvironmentSettingsObject&);
// The update() and unregister() of a service worker's own registration, answered once their job is done.
void run_registration_command(HTML::WorkerAgentParent&, ServiceWorkerClientsCommand const&, GC::Ref<GC::Function<void(ServiceWorkerClientsAnswer)>> on_answer);
// https://w3c.github.io/ServiceWorker/#client-navigate, which answers once the client has navigated.
void run_navigate_command(HTML::WorkerAgentParent&, ServiceWorkerClientsCommand const&, GC::Ref<GC::Function<void(ServiceWorkerClientsAnswer)>> on_answer);
// A registration its worker unregistered is cleared once that worker's agent ends.
WEB_API void clear_registration_unregistered_by(HTML::WorkerAgentParent&);
// https://w3c.github.io/ServiceWorker/#on-client-unload-algorithm
void handle_client_unload(HTML::EnvironmentSettingsObject&);
// The jobs whose scripts are fetched for the client of a document that is destroyed are abandoned.
void abandon_jobs_of_destroyed_client(HTML::EnvironmentSettingsObject&);
// https://w3c.github.io/ServiceWorker/#try-activate-algorithm
void try_activate_registration(Registration&);
// Adds a script that the worker the agent runs imported while it was installed to the worker's script resource map.
void record_imported_script(HTML::WorkerAgentParent const&, ServiceWorkerScriptResource);

// https://w3c.github.io/ServiceWorker/#soft-update
// Checks whether the site has a new script for the worker of the registration, as a page it controls loads.
void soft_update(Registration&, HTML::EnvironmentSettingsObject& client);

}
