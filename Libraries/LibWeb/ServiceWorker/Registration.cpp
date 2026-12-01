/*
 * Copyright (c) 2024, Andrew Kaster <andrew@ladybird.org>
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/HashMap.h>
#include <AK/Hex.h>
#include <AK/NeverDestroyed.h>
#include <AK/NonnullRefPtr.h>
#include <LibWeb/Crypto/Crypto.h>
#include <LibWeb/DOMURL/DOMURL.h>
#include <LibHTTP/Header.h>
#include <LibURL/Parser.h>
#include <LibWeb/ServiceWorker/CacheStorageClient.h>
#include <LibWeb/ServiceWorker/Registration.h>
#include <LibWeb/ServiceWorker/ServiceWorkerRecord.h>

namespace Web::ServiceWorker {

// FIXME: Surely this needs hooks to be cleared and manipulated at the UA level
//        Does this need to be serialized to disk as well?
static OrderedHashMap<RegistrationKey, NonnullRefPtr<Registration>>& registration_map()
{
    static thread_local NeverDestroyed<OrderedHashMap<RegistrationKey, NonnullRefPtr<Registration>>> registrations;
    return *registrations;
}

void Registration::forget_registrations_of_this_agent()
{
    registration_map().clear();
}

// Where the browser process keeps the registrations of each storage key this thread loaded, by the key's string.
static HashMap<String, StorageAPI::StorageAreaId>& persisted_areas()
{
    static thread_local NeverDestroyed<HashMap<String, StorageAPI::StorageAreaId>> areas;
    return *areas;
}

static constexpr auto PERSISTED_FORMAT = "1"sv;

void Registration::load_persisted(HTML::EnvironmentSettingsObject& settings, StorageAPI::StorageKey const& storage_key)
{
    auto key_string = storage_key.to_string();
    if (persisted_areas().contains(key_string))
        return;
    auto* client = cache_storage_client_for_this_thread();
    if (!client)
        return;
    auto stored = client->load_registrations(settings);
    if (!stored.has_value())
        return;
    persisted_areas().set(key_string, stored->area_id);

    for (size_t i = 0; i < stored->names.size() && i < stored->values.size(); ++i) {
        auto scope = URL::Parser::basic_parse(stored->names[i].to_utf8());
        // The value is the format, the script's URL, the worker's type, the update via cache mode and, since it is stored,
        // the script's digest, one per line. A registration that changed its navigation preload has two more: whether it
        // is enabled, and the header value in hex.
        auto value = stored->values[i].to_utf8();
        auto lines = value.bytes_as_string_view().split_view('\n', SplitBehavior::KeepEmpty);
        if (!scope.has_value() || (lines.size() != 4 && lines.size() != 5 && lines.size() != 7) || lines[0] != PERSISTED_FORMAT)
            continue;
        auto script_url = URL::Parser::basic_parse(lines[1]);
        auto worker_type = lines[2].to_number<u8>();
        auto update_via_cache = lines[3].to_number<u8>();
        if (!script_url.has_value() || !worker_type.has_value() || *worker_type > 1 || !update_via_cache.has_value() || *update_via_cache > 2)
            continue;
        // NB: The origins must agree, as a registration may only serve its own origin.
        if (!scope->origin().is_same_origin(script_url->origin()) || get(storage_key, *scope).has_value())
            continue;

        auto& registration = set(storage_key, *scope, static_cast<ServiceWorkerUpdateViaCache>(*update_via_cache));
        auto worker = adopt_ref(*new ServiceWorkerRecord);
        worker->script_url = script_url.release_value();
        worker->worker_type = *worker_type == 1 ? WorkerType::Module : WorkerType::Classic;
        if (lines.size() == 5 && lines[4].length() == 64)
            worker->script_digest = MUST(String::from_utf8(lines[4]));
        worker->state = ServiceWorkerState::Activated;
        registration.set_active_worker(move(worker));

        if (lines.size() == 7) {
            registration.set_navigation_preload_enabled(lines[5] == "1"sv);
            auto header_value = decode_hex(lines[6]);
            if (!header_value.is_error() && HTTP::is_header_value(StringView { header_value.value().bytes() }))
                registration.set_navigation_preload_header_value(ByteString { header_value.value().bytes() });
        }
    }
}

void Registration::persist(Registration const& registration)
{
    auto* client = cache_storage_client_for_this_thread();
    auto area = persisted_areas().get(registration.storage_key().to_string());
    auto const* worker = registration.active_worker();
    if (!client || !area.has_value() || !worker)
        return;
    auto value = MUST(String::formatted("{}\n{}\n{}\n{}\n{}", PERSISTED_FORMAT, worker->script_url.serialize(), worker->worker_type == WorkerType::Module ? 1 : 0, static_cast<u8>(registration.update_via_cache()), worker->script_digest.value_or({})));
    // NB: The navigation preload state is only written once it differs from the default, so that a registration that
    //     never used it stays readable by an older version of the browser.
    if (registration.navigation_preload_enabled() || registration.navigation_preload_header_value() != "true"sv)
        value = MUST(String::formatted("{}\n{}\n{}", value, registration.navigation_preload_enabled() ? 1 : 0, encode_hex(registration.navigation_preload_header_value().bytes())));
    client->store_cache(*area, Utf16String::from_utf8(registration.scope_url().serialize(URL::ExcludeFragment::Yes)), Utf16String::from_utf8(value));
}

Registration::Registration(StorageAPI::StorageKey storage_key, URL::URL scope, ServiceWorkerUpdateViaCache update_via_cache)
    : m_storage_key(move(storage_key))
    , m_scope_url(move(scope))
    , m_update_via_cache_mode(update_via_cache)
{
}

// https://w3c.github.io/ServiceWorker/#service-worker-registration-stale
bool Registration::is_stale() const
{
    using namespace AK::TimeLiterals;

    // A service worker registration is said to be stale if the registration’s last update check time is non-null
    // and the time difference in seconds calculated by the current time minus the registration’s last update check time is greater than 86400.
    if (!m_last_update_check_time.has_value())
        return false;

    return (MonotonicTime::now() - m_last_update_check_time.value()) > 86400_sec;
}

// https://w3c.github.io/ServiceWorker/#get-registration-algorithm
Optional<Registration&> Registration::get(StorageAPI::StorageKey const& key, Optional<URL::URL> scope)
{
    // 1. Run the following steps atomically.
    // FIXME: What does this mean? Do we need a mutex? does it need to be 'locked' at the UA level?

    // 2. Let scopeString be the empty string.
    ByteString scope_string;

    // 3. If scope is not null, set scopeString to serialized scope with the exclude fragment flag set.
    if (scope.has_value())
        scope_string = scope.value().serialize(URL::ExcludeFragment::Yes).to_byte_string();

    // 4. For each (entry storage key, entry scope) → registration of registration map:
    //   1. If storage key equals entry storage key and scopeString matches entry scope, then return registration.
    // 5. Return null.
    auto maybe_registration = registration_map().get({ key, scope_string });
    if (!maybe_registration.has_value())
        return {};
    return *maybe_registration.value();
}

// https://w3c.github.io/ServiceWorker/#set-registration-algorithm
Registration& Registration::set(StorageAPI::StorageKey const& storage_key, URL::URL const& scope, ServiceWorkerUpdateViaCache update_via_cache)
{
    // FIXME: 1. Run the following steps atomically.

    // 2. Let scopeString be serialized scope with the exclude fragment flag set.
    // 3. Let registration be a new service worker registration whose storage key is set to storage key, scope url is set to scope, and update via cache mode is set to updateViaCache.
    // 4. Set registration map[(storage key, scopeString)] to registration.
    // 5. Return registration.

    // FIXME: Is there a way to "ensure but always replace?"
    auto key = RegistrationKey { storage_key, scope.serialize(URL::ExcludeFragment::Yes).to_byte_string() };
    (void)registration_map().set(key, adopt_ref(*new Registration(storage_key, scope, update_via_cache)));
    return *registration_map().get(key).value();
}

// https://w3c.github.io/ServiceWorker/#scope-match-algorithm
Optional<Registration&> Registration::match(StorageAPI::StorageKey const& storage_key, URL::URL const& client_url)
{
    // FIXME: 1. Run the following steps atomically.

    // 2. Let clientURLString be serialized clientURL.
    auto client_url_string = client_url.serialize();

    // 3. Let matchingScopeString be the empty string.
    ByteString matching_scope_string;

    // 4. Let scopeStringSet be an empty list.
    Vector<ByteString> scope_string_set;

    // 5. For each (entry storage key, entry scope) of registration map's keys:
    for (auto& [entry_storage_key, entry_scope] : registration_map().keys()) {
        // 1. If storage key equals entry storage key, then append entry scope to the end of scopeStringSet.
        if (entry_storage_key == storage_key)
            scope_string_set.append(entry_scope);
    }

    // 6. Set matchingScopeString to the longest value in scopeStringSet which the value of clientURLString starts with, if it exists.
    // NOTE: The URL string matching in this step is prefix-based rather than path-structural. E.g. a client
    //       URL string with "https://example.com/prefix-of/resource.html" will match a registration for a
    //       scope with "https://example.com/prefix". The URL string comparison is safe for the same-origin
    //       security as HTTP(S) URLs are always serialized with a trailing slash at the end of the origin
    //       part of the URLs.
    for (auto& scope_string : scope_string_set) {
        if (client_url_string.starts_with_bytes(scope_string) && scope_string.length() > matching_scope_string.length())
            matching_scope_string = scope_string;
    }

    // 7. Let matchingScope be null.
    Optional<URL::URL> matching_scope;

    // 8. If matchingScopeString is not the empty string, then:
    if (!matching_scope_string.is_empty()) {
        // 1. Let matchingScope be the result of parsing matchingScopeString.
        matching_scope = DOMURL::parse_from_byte_string(matching_scope_string);
        // 2. Assert: matchingScope’s origin and clientURL’s origin are same origin.
        VERIFY(matching_scope.value().origin().is_same_origin(client_url.origin()));
    }

    // 9. Return the result of running Get Registration given storage key and matchingScope.
    return get(storage_key, matching_scope);
}

Registration* Registration::for_agent(HTML::WorkerAgentParent const& agent)
{
    auto runs_in = [&](ServiceWorkerRecord const* worker) {
        return worker && worker->agent.ptr() == &agent;
    };
    for (auto& [registration_key, registration] : registration_map()) {
        if (runs_in(registration->installing_worker()) || runs_in(registration->waiting_worker()) || runs_in(registration->active_worker()))
            return registration.ptr();
    }
    return nullptr;
}

Vector<Registration*> Registration::for_storage_key(StorageAPI::StorageKey const& storage_key)
{
    Vector<Registration*> registrations;

    for (auto& [registration_key, registration] : registration_map()) {
        if (registration_key.key == storage_key)
            registrations.append(registration.ptr());
    }

    return registrations;
}

void Registration::remove(StorageAPI::StorageKey const& key, URL::URL const& scope)
{
    (void)registration_map().remove({ key, scope.serialize(URL::ExcludeFragment::Yes).to_byte_string() });
    if (auto* client = cache_storage_client_for_this_thread()) {
        if (auto area = persisted_areas().get(key.to_string()); area.has_value())
            client->remove_cache(*area, Utf16String::from_utf8(scope.serialize(URL::ExcludeFragment::Yes)));
    }
}

void Registration::forget_deleted(StorageAPI::StorageKey const& key)
{
    registration_map().remove_all_matching([&](auto const& registration_key, auto const&) {
        return registration_key.key == key;
    });
    persisted_areas().remove(key.to_string());
}

// https://w3c.github.io/ServiceWorker/#get-newest-worker
ServiceWorkerRecord* Registration::newest_worker() const
{
    //  FIXME: 1. Run the following steps atomically.

    // 2. Let newestWorker be null.
    // 3. If registration’s installing worker is not null, set newestWorker to registration’s installing worker.
    // 4. If registration’s waiting worker is not null, set newestWorker to registration’s waiting worker.
    // 5. If registration’s active worker is not null, set newestWorker to registration’s active worker.
    // 6. Return newestWorker.
    if (m_installing_worker)
        return m_installing_worker.ptr();
    return m_waiting_worker ? m_waiting_worker.ptr() : m_active_worker.ptr();
}

}
