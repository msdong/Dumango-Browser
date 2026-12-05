/*
 * Copyright (c) 2024-2025, Shannon Booth <shannon@serenityos.org>
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/Time.h>

#include <LibWeb/HTML/WorkerGlobalScope.h>
#include <LibWeb/ServiceWorker/FetchEventData.h>

namespace Web::ServiceWorker {

// https://w3c.github.io/ServiceWorker/#serviceworkerglobalscope
class WEB_API ServiceWorkerGlobalScope : public HTML::WorkerGlobalScope {
    WEB_WRAPPABLE(ServiceWorkerGlobalScope, HTML::WorkerGlobalScope);
    GC_DECLARE_ALLOCATOR(ServiceWorkerGlobalScope);

public:
    virtual ~ServiceWorkerGlobalScope() override;

    void set_oninstall(GC::Ptr<WebIDL::CallbackType>);
    GC::Ptr<WebIDL::CallbackType> oninstall();

    void set_onactivate(GC::Ptr<WebIDL::CallbackType>);
    GC::Ptr<WebIDL::CallbackType> onactivate();

    void set_onfetch(GC::Ptr<WebIDL::CallbackType>);
    GC::Ptr<WebIDL::CallbackType> onfetch();

    void set_onnotificationclick(GC::Ptr<WebIDL::CallbackType>);
    GC::Ptr<WebIDL::CallbackType> onnotificationclick();

    // https://w3c.github.io/ServiceWorker/#dom-clients-openwindow: a window may only open while a notification click is
    // handled, through the client that runs the worker.
    using OpenWindowHandler = Function<void(URL::URL)>;
    void set_open_window_handler(OpenWindowHandler handler) { m_open_window_handler = move(handler); }
    void set_handling_notification_click(bool handling) { m_handling_notification_click = handling; }
    bool is_handling_notification_click() const { return m_handling_notification_click; }
    bool open_window(URL::URL);

    void set_onpush(GC::Ptr<WebIDL::CallbackType>);
    GC::Ptr<WebIDL::CallbackType> onpush();

    // https://w3c.github.io/ServiceWorker/#dom-serviceworkerglobalscope-registration
    // NB: The worker knows its registration by the scope it was started with, in an agent of its own.
    GC::Ref<ServiceWorkerRegistration> registration();
    void set_registration_scope(URL::URL scope) { m_registration_scope = move(scope); }

    // Shows a notification for the worker through the client that runs it, on that client's thread.
    using ShowNotificationHandler = Function<void(ServiceWorkerNotificationRequest)>;
    void set_show_notification_handler(ShowNotificationHandler handler) { m_show_notification_handler = move(handler); }
    bool show_notification(ServiceWorkerNotificationRequest);

    // https://w3c.github.io/ServiceWorker/#navigationpreloadmanager: a command of the worker's NavigationPreloadManager
    // goes to the client that runs the worker, which holds the registration, and its answer settles the promise.
    using NavigationPreloadHandler = Function<void(u64 request_id, ServiceWorkerNavigationPreloadCommand)>;
    void set_navigation_preload_handler(NavigationPreloadHandler handler) { m_navigation_preload_handler = move(handler); }
    bool request_navigation_preload(ServiceWorkerNavigationPreloadCommand, GC::Ref<WebIDL::Promise>);
    void did_answer_navigation_preload(u64 request_id, ServiceWorkerNavigationPreloadAnswer);

    // https://w3c.github.io/ServiceWorker/#clients-interface: a command of the worker's Clients object goes to the
    // client that runs the worker, which knows the clients of its registration, and its answer settles the promise.
    using ClientsHandler = Function<void(u64 request_id, ServiceWorkerClientsCommand)>;
    using ClientsAnswerSteps = GC::Ref<GC::Function<void(ServiceWorkerClientsAnswer)>>;
    void set_clients_handler(ClientsHandler handler) { m_clients_handler = move(handler); }
    bool request_clients_command(ServiceWorkerClientsCommand, ClientsAnswerSteps);
    void did_answer_clients_command(u64 request_id, ServiceWorkerClientsAnswer);

    void set_onmessage(GC::Ptr<WebIDL::CallbackType>);
    GC::Ptr<WebIDL::CallbackType> onmessage();

    void set_onmessageerror(GC::Ptr<WebIDL::CallbackType>);
    GC::Ptr<WebIDL::CallbackType> onmessageerror();

    [[nodiscard]] GC::Ref<CookieStore::CookieStore> cookie_store();

    GC::Ref<WebIDL::Promise> skip_waiting();

    [[nodiscard]] GC::Ref<Clients> clients();

    // The client that started the worker, which it reaches through its port.
    void set_client(Utf16String id, URL::URL url)
    {
        m_client_id = move(id);
        m_client_url = move(url);
    }
    bool has_client() const { return !m_client_id.is_empty(); }

    // AD-HOC: The worker's own GET fetches of the last moments. A worker that answers a navigation from its cache and
    //         refreshes the cache from the network at the same time has fetched the page already; the browser takes
    //         that response, rather than fetching the page a second time, when the cached one may not be reused.
    void note_network_fetch(URL::URL, GC::Ref<WebIDL::Promise>);
    GC::Ptr<WebIDL::Promise> network_fetch_started_since(URL::URL const&, MonotonicTime) const;
    Utf16String const& client_id() const { return m_client_id; }
    URL::URL const& client_url() const { return m_client_url; }

protected:
    explicit ServiceWorkerGlobalScope(GC::Ref<Web::Page>);

    virtual void initialize_web_interfaces_impl() override;

private:
    virtual void visit_edges(Cell::Visitor&) override;

    GC::Ptr<CookieStore::CookieStore> m_cookie_store;
    GC::Ptr<ServiceWorkerRegistration> m_registration;
    Optional<URL::URL> m_registration_scope;
    ShowNotificationHandler m_show_notification_handler;
    OpenWindowHandler m_open_window_handler;
    NavigationPreloadHandler m_navigation_preload_handler;
    struct PendingNavigationPreloadCommand {
        GC::Ref<WebIDL::Promise> promise;
        ServiceWorkerNavigationPreloadCommand::Operation operation;
    };
    HashMap<u64, PendingNavigationPreloadCommand> m_pending_navigation_preload_commands;
    u64 m_next_navigation_preload_request_id { 1 };
    ClientsHandler m_clients_handler;
    HashMap<u64, ClientsAnswerSteps> m_pending_clients_commands;
    u64 m_next_clients_request_id { 1 };
    bool m_handling_notification_click { false };
    GC::Ptr<Clients> m_clients;
    Utf16String m_client_id;
    URL::URL m_client_url;
    struct NetworkFetch {
        URL::URL url;
        GC::Ref<WebIDL::Promise> promise;
        MonotonicTime started;
    };
    Vector<NetworkFetch> m_network_fetches;
};

}
