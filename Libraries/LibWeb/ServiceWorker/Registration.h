/*
 * Copyright (c) 2024, Andrew Kaster <andrew@ladybird.org>
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/Optional.h>
#include <AK/RefCounted.h>
#include <AK/Time.h>
#include <AK/Traits.h>
#include <AK/Vector.h>
#include <LibURL/URL.h>
#include <LibWeb/Bindings/ServiceWorkerRegistration.h>
#include <LibWeb/Forward.h>
#include <LibWeb/ServiceWorker/ServiceWorkerRecord.h>
#include <LibWeb/StorageAPI/StorageKey.h>
#include <LibWebCommon/StorageAPI/StorageAreaId.h>

namespace Web::ServiceWorker {

// https://w3c.github.io/ServiceWorker/#dfn-service-worker-registration
// This class corresponds to "service worker registration", not "ServiceWorkerRegistration"
// FIXME: This object needs to live at the user-agent level, in LibWebView, not in LibWeb
//        .. And it will need some way to synchronize updates to each 'client' (aka process aka ESO)
class Registration : public RefCounted<Registration> {
public:
    GC_HOLDS_NO_CELL_EDGES;

    static void forget_registrations_of_this_agent();

    // The registrations the profile keeps for the storage key of the environment come in once, with their active
    // workers, which start when a client needs them. A registration whose worker activated is kept, and one that is
    // removed is forgotten.
    static void load_persisted(HTML::EnvironmentSettingsObject&, StorageAPI::StorageKey const&);
    static void persist(Registration const&);

    // A registration another process stored or removed reaches the other processes of the profile, which follow it.
    WEB_API static void apply_stored_change(StorageAPI::StorageAreaId, Optional<Utf16String> const& name, Optional<Utf16String> const& value);
    WEB_API static void apply_stored_reset(StorageAPI::StorageAreaId, Vector<Utf16String> const& names, Vector<Utf16String> const& values);

    // https://w3c.github.io/ServiceWorker/#get-registration-algorithm
    static Optional<Registration&> get(StorageAPI::StorageKey const&, Optional<URL::URL> scope);

    // https://w3c.github.io/ServiceWorker/#set-registration-algorithm
    static Registration& set(StorageAPI::StorageKey const&, URL::URL const&, ServiceWorkerUpdateViaCache);

    // https://w3c.github.io/ServiceWorker/#scope-match-algorithm
    static Optional<Registration&> match(StorageAPI::StorageKey const&, URL::URL const&);

    static Vector<Registration*> for_storage_key(StorageAPI::StorageKey const&);

    static void remove(StorageAPI::StorageKey const&, URL::URL const&);

    // Forgets what this thread knows of the registrations of the storage key, once the browser deleted them with the
    // other data of their site, so that they are read anew when a page of the site needs them.
    static void forget_deleted(StorageAPI::StorageKey const&);

    StorageAPI::StorageKey const& storage_key() const { return m_storage_key; }
    URL::URL const& scope_url() const { return m_scope_url; }
    ServiceWorkerUpdateViaCache update_via_cache() const { return m_update_via_cache_mode; }
    void set_update_via_cache(ServiceWorkerUpdateViaCache update_via_cache_mode) { m_update_via_cache_mode = update_via_cache_mode; }

    void set_last_update_check_time(MonotonicTime time) { m_last_update_check_time = time; }
    Optional<MonotonicTime> const& last_update_check_time() const { return m_last_update_check_time; }
    // When this thread last started a soft update of the registration, so that reloads in a row check only once.
    Optional<MonotonicTime> m_last_soft_update_time;

    ServiceWorkerRecord* newest_worker() const;
    ServiceWorkerRecord* installing_worker() const { return m_installing_worker.ptr(); }
    ServiceWorkerRecord* waiting_worker() const { return m_waiting_worker.ptr(); }
    ServiceWorkerRecord* active_worker() const { return m_active_worker.ptr(); }
    void set_installing_worker(RefPtr<ServiceWorkerRecord> worker) { m_installing_worker = move(worker); }
    void set_waiting_worker(RefPtr<ServiceWorkerRecord> worker) { m_waiting_worker = move(worker); }
    void set_active_worker(RefPtr<ServiceWorkerRecord> worker) { m_active_worker = move(worker); }

    bool is_stale() const;

    // https://w3c.github.io/ServiceWorker/#service-worker-registration-navigation-preload-enabled-flag
    bool navigation_preload_enabled() const { return m_navigation_preload_enabled; }
    void set_navigation_preload_enabled(bool enabled) { m_navigation_preload_enabled = enabled; }
    // https://w3c.github.io/ServiceWorker/#service-worker-registration-navigation-preload-header-value
    ByteString const& navigation_preload_header_value() const { return m_navigation_preload_header_value; }
    void set_navigation_preload_header_value(ByteString value) { m_navigation_preload_header_value = move(value); }

    // The registration of this thread whose installing, waiting or active worker runs in the agent.
    static Registration* for_agent(HTML::WorkerAgentParent const&);
    static Vector<NonnullRefPtr<Registration>> all_of_this_agent();

    // https://w3c.github.io/ServiceWorker/#try-clear-registration-algorithm: a registration that was removed from the
    // map but whose worker still runs, as that worker unregistered it, is kept until the worker ends.
    static void keep_until_cleared(NonnullRefPtr<Registration>);
    static RefPtr<Registration> take_kept_for_agent(HTML::WorkerAgentParent const&);

private:
    struct PersistedEntry {
        URL::URL scope;
        URL::URL script_url;
        WorkerType worker_type;
        ServiceWorkerUpdateViaCache update_via_cache;
        Optional<String> script_digest;
        bool navigation_preload_enabled { false };
        Optional<ByteString> navigation_preload_header_value;
    };
    static Optional<PersistedEntry> parse_entry(Utf16String const& name, Utf16String const& value);
    void apply_entry(PersistedEntry const&);

    Registration(StorageAPI::StorageKey, URL::URL, ServiceWorkerUpdateViaCache);

    StorageAPI::StorageKey m_storage_key; // https://w3c.github.io/ServiceWorker/#service-worker-registration-storage-key
    URL::URL m_scope_url;                 // https://w3c.github.io/ServiceWorker/#dfn-scope-url

    // NOTE: These are "service workers", not "ServiceWorker"s - (i.e, not what is exposed over JS)
    RefPtr<ServiceWorkerRecord> m_installing_worker; // https://w3c.github.io/ServiceWorker/#dfn-installing-worker
    RefPtr<ServiceWorkerRecord> m_waiting_worker;    // https://w3c.github.io/ServiceWorker/#dfn-waiting-worker
    RefPtr<ServiceWorkerRecord> m_active_worker;     // https://w3c.github.io/ServiceWorker/#dfn-active-worker

    Optional<MonotonicTime> m_last_update_check_time;                                           // https://w3c.github.io/ServiceWorker/#dfn-last-update-check-time
    ServiceWorkerUpdateViaCache m_update_via_cache_mode = ServiceWorkerUpdateViaCache::Imports; // https://w3c.github.io/ServiceWorker/#dfn-update-via-cache
    // FIXME: A service worker registration has one or more task queues... https://w3c.github.io/ServiceWorker/#dfn-service-worker-registration-task-queue

    bool m_navigation_preload_enabled { false };                // https://w3c.github.io/ServiceWorker/#service-worker-registration-navigation-preload-enabled-flag
    ByteString m_navigation_preload_header_value { "true"sv }; // https://w3c.github.io/ServiceWorker/#service-worker-registration-navigation-preload-header-value
};

struct RegistrationKey {
    StorageAPI::StorageKey key;
    ByteString serialized_scope_url;

    bool operator==(RegistrationKey const&) const = default;
};

}

namespace AK {

template<>
struct Traits<Web::ServiceWorker::RegistrationKey> : public DefaultTraits<Web::ServiceWorker::RegistrationKey> {
    static unsigned hash(Web::ServiceWorker::RegistrationKey const& key)
    {
        return pair_int_hash(Traits<Web::StorageAPI::StorageKey>::hash(key.key), Traits<ByteString>::hash(key.serialized_scope_url));
    }
};

}
