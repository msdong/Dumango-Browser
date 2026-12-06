/*
 * Copyright (c) 2024-2025, Shannon Booth <shannon@serenityos.org>
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <LibGC/Heap.h>
#include <LibURL/Parser.h>
#include <LibWeb/CookieStore/CookieStore.h>
#include <LibWeb/Page/Page.h>
#include <LibWeb/WebIDL/Promise.h>
#include <LibWeb/HTML/Scripting/Environments.h>
#include <LibWeb/ServiceWorker/Clients.h>
#include <LibWeb/HTML/Scripting/TemporaryExecutionContext.h>
#include <LibWeb/ServiceWorker/EventNames.h>
#include <LibWeb/ServiceWorker/NavigationPreloadManager.h>
#include <LibWeb/ServiceWorker/Registration.h>
#include <LibWeb/ServiceWorker/ServiceWorkerRegistration.h>
#include <LibWeb/StorageAPI/StorageKey.h>
#include <LibWeb/ServiceWorker/ServiceWorkerGlobalScope.h>

namespace Web::ServiceWorker {

GC_DEFINE_ALLOCATOR(ServiceWorkerGlobalScope);

ServiceWorkerGlobalScope::~ServiceWorkerGlobalScope() = default;

ServiceWorkerGlobalScope::ServiceWorkerGlobalScope(GC::Ref<Web::Page> page)
    : HTML::WorkerGlobalScope(page)
{
}

void ServiceWorkerGlobalScope::visit_edges(Cell::Visitor& visitor)
{
    Base::visit_edges(visitor);

    visitor.visit(m_cookie_store);
    visitor.visit(m_registration);
    visitor.visit(m_clients);
    for (auto& entry : m_pending_navigation_preload_commands)
        visitor.visit(entry.value.promise);
    for (auto& entry : m_pending_clients_commands)
        visitor.visit(entry.value);
    for (auto& fetch : m_network_fetches)
        visitor.visit(fetch.promise);
}

void ServiceWorkerGlobalScope::note_network_fetch(URL::URL url, GC::Ref<WebIDL::Promise> promise)
{
    // NB: Only what a fetch event that is still being answered could use is kept.
    static constexpr auto kept_for = AK::Duration::from_seconds(30);
    static constexpr size_t max_kept = 32;
    auto now = MonotonicTime::now();
    m_network_fetches.remove_all_matching([&](auto const& fetch) { return now - fetch.started > kept_for; });
    if (m_network_fetches.size() >= max_kept)
        m_network_fetches.remove(0);
    url.set_fragment({});
    m_network_fetches.append({ move(url), promise, now });
}

GC::Ptr<WebIDL::Promise> ServiceWorkerGlobalScope::network_fetch_started_since(URL::URL const& url, MonotonicTime since) const
{
    for (size_t i = m_network_fetches.size(); i > 0; --i) {
        auto const& fetch = m_network_fetches[i - 1];
        if (fetch.started >= since && fetch.url.equals(url, URL::ExcludeFragment::Yes))
            return fetch.promise;
    }
    return {};
}

bool ServiceWorkerGlobalScope::request_navigation_preload(ServiceWorkerNavigationPreloadCommand command, GC::Ref<WebIDL::Promise> promise)
{
    if (!m_navigation_preload_handler)
        return false;
    auto request_id = m_next_navigation_preload_request_id++;
    m_pending_navigation_preload_commands.set(request_id, { promise, command.operation });
    m_navigation_preload_handler(request_id, move(command));
    return true;
}

void ServiceWorkerGlobalScope::did_answer_navigation_preload(u64 request_id, ServiceWorkerNavigationPreloadAnswer answer)
{
    auto pending = m_pending_navigation_preload_commands.take(request_id);
    if (!pending.has_value())
        return;
    auto& realm = HTML::relevant_realm(*this);
    HTML::TemporaryExecutionContext context(realm, HTML::TemporaryExecutionContext::CallbacksEnabled::Yes);
    NavigationPreloadManager::settle(realm, pending->promise, pending->operation, answer);
}

bool ServiceWorkerGlobalScope::request_clients_command(ServiceWorkerClientsCommand command, ClientsAnswerSteps steps)
{
    if (!m_clients_handler)
        return false;
    auto request_id = m_next_clients_request_id++;
    m_pending_clients_commands.set(request_id, steps);
    m_clients_handler(request_id, move(command));
    return true;
}

void ServiceWorkerGlobalScope::did_answer_clients_command(u64 request_id, ServiceWorkerClientsAnswer answer)
{
    auto steps = m_pending_clients_commands.take(request_id);
    if (!steps.has_value())
        return;
    auto& realm = HTML::relevant_realm(*this);
    HTML::TemporaryExecutionContext context(realm, HTML::TemporaryExecutionContext::CallbacksEnabled::Yes);
    (*steps)->function()(move(answer));
}

// https://w3c.github.io/ServiceWorker/#dom-serviceworkerglobalscope-oninstall
void ServiceWorkerGlobalScope::set_oninstall(GC::Ptr<WebIDL::CallbackType> value)
{
    set_event_handler_attribute(EventNames::install, value);
}

// https://w3c.github.io/ServiceWorker/#dom-serviceworkerglobalscope-oninstall
GC::Ptr<WebIDL::CallbackType> ServiceWorkerGlobalScope::oninstall()
{
    return event_handler_attribute(EventNames::install);
}

// https://w3c.github.io/ServiceWorker/#dom-serviceworkerglobalscope-onactivate
void ServiceWorkerGlobalScope::set_onactivate(GC::Ptr<WebIDL::CallbackType> value)
{
    set_event_handler_attribute(EventNames::activate, value);
}

// https://w3c.github.io/ServiceWorker/#dom-serviceworkerglobalscope-onactivate
GC::Ptr<WebIDL::CallbackType> ServiceWorkerGlobalScope::onactivate()
{
    return event_handler_attribute(EventNames::activate);
}

// https://w3c.github.io/push-api/#dom-serviceworkerglobalscope-onpush
void ServiceWorkerGlobalScope::set_onpush(GC::Ptr<WebIDL::CallbackType> value)
{
    set_event_handler_attribute(EventNames::push, value);
}

GC::Ptr<WebIDL::CallbackType> ServiceWorkerGlobalScope::onpush()
{
    return event_handler_attribute(EventNames::push);
}

// https://w3c.github.io/ServiceWorker/#dom-serviceworkerglobalscope-registration
GC::Ref<ServiceWorkerRegistration> ServiceWorkerGlobalScope::registration()
{
    if (!m_registration) {
        auto& settings = HTML::relevant_settings_object(*this);
        auto storage_key = StorageAPI::obtain_a_storage_key(settings);
        // NB: A service worker has no name of its own; it was started with the scope of its registration as one.
        auto scope = m_registration_scope.has_value() ? *m_registration_scope : URL::Parser::basic_parse(name().to_utf8()).value_or(settings.creation_url);
        // NB: This agent has no registration of its own; one that holds the scope stands for the worker's.
        auto& registration = Registration::set(storage_key.value_or(StorageAPI::StorageKey { .origin = settings.origin() }), scope, Bindings::ServiceWorkerUpdateViaCache::Imports);
        m_registration = ServiceWorkerRegistration::create(registration);
    }
    return *m_registration;
}

void ServiceWorkerGlobalScope::set_onnotificationclick(GC::Ptr<WebIDL::CallbackType> value)
{
    set_event_handler_attribute(EventNames::notificationclick, value);
}

GC::Ptr<WebIDL::CallbackType> ServiceWorkerGlobalScope::onnotificationclick()
{
    return event_handler_attribute(EventNames::notificationclick);
}

bool ServiceWorkerGlobalScope::open_window(URL::URL url)
{
    if (!m_handling_notification_click || !m_open_window_handler)
        return false;
    m_open_window_handler(move(url));
    return true;
}

bool ServiceWorkerGlobalScope::show_notification(ServiceWorkerNotificationRequest request)
{
    if (!m_show_notification_handler)
        return false;
    m_show_notification_handler(move(request));
    return true;
}

// https://w3c.github.io/ServiceWorker/#dom-serviceworkerglobalscope-onfetch
void ServiceWorkerGlobalScope::set_onfetch(GC::Ptr<WebIDL::CallbackType> value)
{
    set_event_handler_attribute(EventNames::fetch, value);
}

// https://w3c.github.io/ServiceWorker/#dom-serviceworkerglobalscope-onfetch
GC::Ptr<WebIDL::CallbackType> ServiceWorkerGlobalScope::onfetch()
{
    return event_handler_attribute(EventNames::fetch);
}

// https://w3c.github.io/ServiceWorker/#dom-serviceworkerglobalscope-onmessage
void ServiceWorkerGlobalScope::set_onmessage(GC::Ptr<WebIDL::CallbackType> value)
{
    set_event_handler_attribute(EventNames::message, value);
}

// https://w3c.github.io/ServiceWorker/#dom-serviceworkerglobalscope-onmessage
GC::Ptr<WebIDL::CallbackType> ServiceWorkerGlobalScope::onmessage()
{
    return event_handler_attribute(EventNames::message);
}

// https://w3c.github.io/ServiceWorker/#dom-serviceworkerglobalscope-onmessageerror
void ServiceWorkerGlobalScope::set_onmessageerror(GC::Ptr<WebIDL::CallbackType> value)
{
    set_event_handler_attribute(EventNames::messageerror, value);
}

// https://w3c.github.io/ServiceWorker/#dom-serviceworkerglobalscope-onmessageerror
GC::Ptr<WebIDL::CallbackType> ServiceWorkerGlobalScope::onmessageerror()
{
    return event_handler_attribute(EventNames::messageerror);
}

// https://cookiestore.spec.whatwg.org/#ServiceWorkerGlobalScope
GC::Ref<CookieStore::CookieStore> ServiceWorkerGlobalScope::cookie_store()
{
    // The cookieStore getter steps are to return this’s associated CookieStore.
    if (!m_cookie_store)
        m_cookie_store = CookieStore::CookieStore::create(realm());
    return *m_cookie_store;
}

// https://w3c.github.io/ServiceWorker/#dom-serviceworkerglobalscope-clients
GC::Ref<Clients> ServiceWorkerGlobalScope::clients()
{
    if (!m_clients)
        m_clients = Clients::create(*this);
    return *m_clients;
}

// https://w3c.github.io/ServiceWorker/#dom-serviceworkerglobalscope-skipwaiting
GC::Ref<WebIDL::Promise> ServiceWorkerGlobalScope::skip_waiting()
{
    // 1. Let promise be a new promise.
    auto& realm = HTML::relevant_realm(*this);
    auto promise = WebIDL::create_promise(realm);

    // 2. Run the following substeps in parallel:
    //    1. Set service worker's skip waiting flag.
    //    2. Invoke Try Activate with service worker's containing service worker registration.
    //    3. Resolve promise with undefined.
    // NB: The flag lives with the registration, on the thread of the client that runs the worker.
    auto steps = GC::create_function(realm.heap(), GC::captures(GC::Ref { realm }, promise), [](auto& realm, auto& promise, ServiceWorkerClientsAnswer) {
        WebIDL::resolve_promise(realm, promise, JS::js_undefined());
    });
    if (!request_clients_command({ .operation = ServiceWorkerClientsCommand::Operation::SkipWaiting, .include_uncontrolled = false, .client_id = {}, .message_data = {}, .url = {} }, steps))
        WebIDL::resolve_promise(realm, promise, JS::js_undefined());

    // 3. Return promise.
    return promise;
}

}
