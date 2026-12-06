/*
 * Copyright (c) 2023, Andrew Kaster <akaster@serenityos.org>
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/RefCounted.h>
#include <AK/Utf16String.h>
#include <AK/Vector.h>
#include <LibURL/URL.h>
#include <LibWeb/Bindings/MainThreadVM.h>
#include <LibWeb/Forward.h>
#include <LibWeb/HTML/Scripting/WorkerEnvironmentSettingsObject.h>
#include <LibWeb/HTML/StructuredSerialize.h>
#include <LibWeb/HTML/WorkerGlobalScope.h>
#include <LibWeb/ServiceWorker/FetchEventData.h>
#include <LibWebCommon/HTML/Scripting/SerializedEnvironmentSettingsObject.h>

namespace Web::HTML {

class WorkerGlobalScope;

}

namespace WebWorker {

class WorkerHost : public RefCounted<WorkerHost> {
public:
    GC_HOLDS_NO_CELL_EDGES;

    explicit WorkerHost(URL::URL url, Web::HTML::WorkerType type, String name);
    ~WorkerHost();

    void run(GC::Ref<Web::Page>, Web::HTML::TransferDataEncoder message_port_data, Web::HTML::SerializedEnvironmentSettingsObject const&, Web::HTML::RequestCredentials, bool is_shared, URL::Origin origin, Web::HTML::EnvironmentId environment_id, bool has_process_to_itself);
    void connect_shared_worker(Web::HTML::TransferDataEncoder message_port_data, Web::HTML::SerializedEnvironmentSettingsObject);
    void replace_service_worker_port(Web::HTML::TransferDataEncoder message_port_data, Utf16String client_id, String client_url);

    // A service worker runs like a dedicated worker of the document that registered it, in a ServiceWorkerGlobalScope.
    void set_is_service_worker(bool is_service_worker) { m_is_service_worker = is_service_worker; }
    bool is_service_worker() const { return m_is_service_worker; }
    // https://w3c.github.io/ServiceWorker/#dfn-script-resource: the script the service worker runs instead of fetching it.
    void set_service_worker_script_resource(Optional<Web::ServiceWorker::ServiceWorkerScriptResource> resource) { m_service_worker_script_resource = move(resource); }
    void set_service_worker_imported_scripts(Optional<Web::ServiceWorker::ServiceWorkerImportedScripts> scripts) { m_service_worker_imported_scripts = move(scripts); }

    void terminate();
    void run_closing_steps();

    GC::Ptr<Web::HTML::WorkerGlobalScope> global_scope() { return m_worker_global_scope.cell(); }

    // Runs once the global scope exists, before the worker's script runs: what the script may use from its first line on
    // is set up here.
    Function<void(Web::HTML::WorkerGlobalScope&)> on_global_scope_created;

    bool script_has_run() const { return m_script_has_run; }
    void set_on_script_ready(GC::Ref<GC::Function<void()>> callback) { m_on_script_ready = callback; }

    // Called from WorkerHost::run's on_complete callback once the initial script has executed.
    void notify_script_ran();

private:
    struct ServiceWorkerImports : public RefCounted<ServiceWorkerImports> {
        GC_HOLDS_NO_CELL_EDGES;
        HashMap<String, Web::ServiceWorker::ServiceWorkerScriptResource> resources;
        bool may_fetch_new { true };
    };
    static Web::HTML::PerformTheFetchHook make_service_worker_import_hook(GC::Ref<Web::Page>, GC::Ref<Web::HTML::EnvironmentSettingsObject> inside_settings, ServiceWorkerImports&);

    struct PendingSharedWorkerConnection {
        Web::HTML::TransferDataEncoder message_port_data;
        Web::HTML::SerializedEnvironmentSettingsObject outside_settings;
    };

    enum class ShouldAppendOwner {
        No,
        Yes,
    };

    void connect_shared_worker_impl(Web::HTML::TransferDataEncoder message_port_data, Web::HTML::SerializedEnvironmentSettingsObject const&, ShouldAppendOwner);
    void flush_pending_shared_worker_connections();

    GC::Root<Web::HTML::WorkerDebugConsoleClient> m_console;
    GC::Root<Web::HTML::WorkerGlobalScope> m_worker_global_scope;
    GC::Root<Web::HTML::WorkerEnvironmentSettingsObject> m_inside_settings;

    URL::URL m_url;
    Web::HTML::WorkerType m_type;
    Utf16String m_name;
    bool m_is_shared { false };
    bool m_is_service_worker { false };
    Optional<Web::ServiceWorker::ServiceWorkerScriptResource> m_service_worker_script_resource;
    Optional<Web::ServiceWorker::ServiceWorkerImportedScripts> m_service_worker_imported_scripts;
    bool m_accepting_shared_worker_connections { false };
    // WorkerHost is only touched on the worker's thread.
    Vector<PendingSharedWorkerConnection> m_pending_shared_worker_connections;

    bool m_script_has_run { false };
    GC::Root<GC::Function<void()>> m_on_script_ready;
};

}
