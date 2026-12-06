/*
 * Copyright (c) 2024, Andrew Kaster <andrew@ladybird.org>
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/Base64.h>
#include <AK/HashMap.h>
#include <AK/Hex.h>
#include <AK/MemoryStream.h>
#include <LibCrypto/Hash/Hash.h>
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

static Vector<NonnullRefPtr<Registration>>& registrations_kept_until_cleared()
{
    static thread_local NeverDestroyed<Vector<NonnullRefPtr<Registration>>> registrations;
    return *registrations;
}

void Registration::forget_registrations_of_this_agent()
{
    registration_map().clear();
    registrations_kept_until_cleared().clear();
}

// Where the browser process keeps the registrations of each storage key this thread loaded, by the key's string.
static HashMap<String, StorageAPI::StorageAreaId>& persisted_areas()
{
    static thread_local NeverDestroyed<HashMap<String, StorageAPI::StorageAreaId>> areas;
    return *areas;
}

// The storage key of each area of persisted_areas(), so that a change another process made finds its registrations.
static HashMap<u64, StorageAPI::StorageKey>& persisted_keys()
{
    static thread_local NeverDestroyed<HashMap<u64, StorageAPI::StorageKey>> keys;
    return *keys;
}

static constexpr auto PERSISTED_FORMAT = "1"sv;

// NB: The scripts of a registration's active worker are kept under their own name, which is not a URL, so that a
//     version of the browser that keeps no scripts skips it. A worker whose scripts take more than this fetches them.
static constexpr auto SCRIPTS_NAME_PREFIX = "scripts "sv;
static constexpr u32 SCRIPTS_FORMAT_VERSION = 1;
static constexpr size_t MAXIMUM_STORED_SCRIPTS_SIZE = 32 * MiB;

static Utf16String scripts_name(URL::URL const& scope)
{
    return Utf16String::formatted("{}{}", SCRIPTS_NAME_PREFIX, scope.serialize(URL::ExcludeFragment::Yes));
}

static ErrorOr<void> write_string(Stream& stream, StringView string)
{
    TRY(stream.write_value<u32>(static_cast<u32>(string.length())));
    TRY(stream.write_until_depleted(string.bytes()));
    return {};
}

static ErrorOr<ByteString> read_string(FixedMemoryStream& stream)
{
    auto length = TRY(stream.read_value<u32>());
    if (length > stream.remaining())
        return Error::from_string_literal("Truncated string");
    auto buffer = TRY(ByteBuffer::create_uninitialized(length));
    TRY(stream.read_until_filled(buffer));
    return ByteString { buffer.bytes() };
}

static ErrorOr<void> write_resource(Stream& stream, ServiceWorkerScriptResource const& resource)
{
    TRY(write_string(stream, resource.url.serialize()));
    TRY(stream.write_value<u16>(resource.status));
    TRY(write_string(stream, resource.status_message));
    TRY(stream.write_value<u32>(static_cast<u32>(resource.headers.size())));
    for (auto const& header : resource.headers) {
        TRY(write_string(stream, header.name));
        TRY(write_string(stream, header.value));
    }
    TRY(stream.write_value<u64>(resource.body.size()));
    TRY(stream.write_until_depleted(resource.body.bytes()));
    return {};
}

static ErrorOr<ServiceWorkerScriptResource> read_resource(FixedMemoryStream& stream)
{
    ServiceWorkerScriptResource resource;
    auto url = URL::Parser::basic_parse(TRY(read_string(stream)));
    if (!url.has_value() || !url->scheme().is_one_of("http"sv, "https"sv))
        return Error::from_string_literal("Not a script URL");
    resource.url = url.release_value();
    resource.status = TRY(stream.read_value<u16>());
    resource.status_message = TRY(read_string(stream));
    auto header_count = TRY(stream.read_value<u32>());
    if (header_count > stream.remaining() / 8)
        return Error::from_string_literal("Truncated headers");
    for (u32 i = 0; i < header_count; ++i) {
        auto name = TRY(read_string(stream));
        auto value = TRY(read_string(stream));
        resource.headers.append({ move(name), move(value) });
    }
    auto body_size = TRY(stream.read_value<u64>());
    if (body_size > stream.remaining())
        return Error::from_string_literal("Truncated body");
    auto body = TRY(ByteBuffer::create_uninitialized(body_size));
    TRY(stream.read_until_filled(body));
    resource.body = Core::ImmutableBytes::adopt(move(body));
    return resource;
}

static Optional<Utf16String> serialize_scripts(ServiceWorkerRecord const& worker)
{
    if (!worker.keeps_all_scripts || !worker.script_resource.has_value())
        return {};
    size_t size = worker.script_resource->body.size();
    for (auto const& resource : worker.imported_scripts)
        size += resource.body.size();
    if (size > MAXIMUM_STORED_SCRIPTS_SIZE)
        return {};
    auto bytes = [&]() -> ErrorOr<ByteBuffer> {
        AllocatingMemoryStream stream;
        TRY(stream.write_value<u32>(SCRIPTS_FORMAT_VERSION));
        TRY(write_resource(stream, *worker.script_resource));
        TRY(stream.write_value<u32>(static_cast<u32>(worker.imported_scripts.size())));
        for (auto const& resource : worker.imported_scripts)
            TRY(write_resource(stream, resource));
        return stream.read_until_eof();
    }();
    if (bytes.is_error())
        return {};
    auto text = encode_base64(bytes.value());
    if (text.is_error())
        return {};
    return Utf16String::from_utf8(text.value());
}

// NB: The scripts are only taken for the worker whose script they are, by its URL and the digest kept with it.
static void load_scripts(ServiceWorkerRecord& worker, Utf16String const& text)
{
    auto bytes = decode_base64(text.to_utf8());
    if (bytes.is_error())
        return;
    auto result = [&]() -> ErrorOr<void> {
        FixedMemoryStream stream { bytes.value().bytes() };
        if (TRY(stream.read_value<u32>()) != SCRIPTS_FORMAT_VERSION)
            return Error::from_string_literal("Unknown format");
        auto main = TRY(read_resource(stream));
        auto count = TRY(stream.read_value<u32>());
        Vector<ServiceWorkerScriptResource> imported;
        for (u32 i = 0; i < count; ++i)
            imported.append(TRY(read_resource(stream)));
        if (main.url != worker.script_url || !main.url.origin().is_same_origin(worker.script_url.origin()))
            return Error::from_string_literal("Script of another worker");
        for (auto const& resource : imported) {
            if (!resource.url.scheme().is_one_of("http"sv, "https"sv))
                return Error::from_string_literal("Not a script URL");
        }
        auto digest = ::Crypto::Hash::digest(::Crypto::Hash::HashKind::SHA256, main.body.bytes());
        if (!worker.script_digest.has_value() || encode_hex(digest.bytes()) != worker.script_digest->bytes_as_string_view())
            return Error::from_string_literal("Script does not match its digest");
        worker.script_resource = move(main);
        worker.imported_scripts = move(imported);
        worker.keeps_all_scripts = true;
        worker.classic_scripts_imported = !worker.imported_scripts.is_empty();
        return {};
    }();
    if (result.is_error())
        dbgln("ServiceWorker: the kept scripts of {} could not be used: {}", worker.script_url, result.error());
}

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
    persisted_keys().set(stored->area_id.value(), storage_key);

    for (size_t i = 0; i < stored->names.size() && i < stored->values.size(); ++i) {
        auto entry = parse_entry(stored->names[i], stored->values[i]);
        if (!entry.has_value() || get(storage_key, entry->scope).has_value())
            continue;
        set(storage_key, entry->scope, entry->update_via_cache).apply_entry(*entry);
    }

    // NB: A worker whose scripts the profile keeps runs them as it starts, also without a network.
    for (size_t i = 0; i < stored->names.size() && i < stored->values.size(); ++i) {
        auto name = stored->names[i].to_utf8();
        if (!name.starts_with_bytes(SCRIPTS_NAME_PREFIX))
            continue;
        auto scope = URL::Parser::basic_parse(name.bytes_as_string_view().substring_view(SCRIPTS_NAME_PREFIX.length()));
        if (!scope.has_value())
            continue;
        auto registration = get(storage_key, *scope);
        if (!registration.has_value() || !registration->active_worker())
            continue;
        load_scripts(*registration->active_worker(), stored->values[i]);
    }
}

// The value is the format, the script's URL, the worker's type, the update via cache mode and, since it is stored, the
// script's digest, one per line. A registration that changed its navigation preload has two more: whether it is enabled,
// and the header value in hex.
Optional<Registration::PersistedEntry> Registration::parse_entry(Utf16String const& name, Utf16String const& stored_value)
{
    auto scope = URL::Parser::basic_parse(name.to_utf8());
    auto value = stored_value.to_utf8();
    auto lines = value.bytes_as_string_view().split_view('\n', SplitBehavior::KeepEmpty);
    if (!scope.has_value() || (lines.size() != 4 && lines.size() != 5 && lines.size() != 7) || lines[0] != PERSISTED_FORMAT)
        return {};
    auto script_url = URL::Parser::basic_parse(lines[1]);
    auto worker_type = lines[2].to_number<u8>();
    auto update_via_cache = lines[3].to_number<u8>();
    if (!script_url.has_value() || !worker_type.has_value() || *worker_type > 1 || !update_via_cache.has_value() || *update_via_cache > 2)
        return {};
    // NB: The origins must agree, as a registration may only serve its own origin.
    if (!scope->origin().is_same_origin(script_url->origin()))
        return {};

    PersistedEntry entry {
        .scope = scope.release_value(),
        .script_url = script_url.release_value(),
        .worker_type = *worker_type == 1 ? WorkerType::Module : WorkerType::Classic,
        .update_via_cache = static_cast<ServiceWorkerUpdateViaCache>(*update_via_cache),
        .script_digest = {},
        .navigation_preload_enabled = false,
        .navigation_preload_header_value = {},
    };
    if (lines.size() >= 5 && lines[4].length() == 64)
        entry.script_digest = MUST(String::from_utf8(lines[4]));
    if (lines.size() == 7) {
        entry.navigation_preload_enabled = lines[5] == "1"sv;
        auto header_value = decode_hex(lines[6]);
        if (!header_value.is_error() && HTTP::is_header_value(StringView { header_value.value().bytes() }))
            entry.navigation_preload_header_value = ByteString { header_value.value().bytes() };
    }
    return entry;
}

void Registration::apply_entry(PersistedEntry const& entry)
{
    set_update_via_cache(entry.update_via_cache);
    // NB: A worker that runs the same script stays, so that its clients keep it; another one becomes the active worker
    //     the next client starts, while the old one serves the clients it controls until they go.
    auto const* active = active_worker();
    if (!active || active->script_url != entry.script_url || active->script_digest != entry.script_digest || active->worker_type != entry.worker_type) {
        auto worker = adopt_ref(*new ServiceWorkerRecord);
        worker->script_url = entry.script_url;
        worker->worker_type = entry.worker_type;
        worker->script_digest = entry.script_digest;
        worker->state = ServiceWorkerState::Activated;
        set_active_worker(move(worker));
    }
    set_navigation_preload_enabled(entry.navigation_preload_enabled);
    set_navigation_preload_header_value(entry.navigation_preload_header_value.value_or("true"));
}

// NB: Another process registered, updated or unregistered a worker of a storage key this thread knows: its registrations
//     follow, unless this thread runs a job of its own on the registration, whose result is stored once it is done.
void Registration::apply_stored_change(StorageAPI::StorageAreaId area_id, Optional<Utf16String> const& name, Optional<Utf16String> const& value)
{
    auto storage_key = persisted_keys().get(area_id.value());
    if (!storage_key.has_value())
        return;
    if (!name.has_value()) {
        registration_map().remove_all_matching([&](auto const& registration_key, auto const& registration) {
            return registration_key.key == *storage_key && !registration->installing_worker() && !registration->waiting_worker();
        });
        return;
    }

    auto name_string = name->to_utf8();
    if (name_string.starts_with_bytes(SCRIPTS_NAME_PREFIX)) {
        if (!value.has_value())
            return;
        auto scope = URL::Parser::basic_parse(name_string.bytes_as_string_view().substring_view(SCRIPTS_NAME_PREFIX.length()));
        if (!scope.has_value())
            return;
        auto registration = get(*storage_key, *scope);
        if (registration.has_value() && registration->active_worker() && !registration->active_worker()->keeps_all_scripts && !registration->active_worker()->agent)
            load_scripts(*registration->active_worker(), *value);
        return;
    }

    auto scope = URL::Parser::basic_parse(name_string);
    if (!scope.has_value())
        return;
    auto existing = get(*storage_key, *scope);
    if (existing.has_value() && (existing->installing_worker() || existing->waiting_worker()))
        return;
    if (!value.has_value()) {
        if (existing.has_value())
            (void)registration_map().remove({ *storage_key, scope->serialize(URL::ExcludeFragment::Yes).to_byte_string() });
        return;
    }
    auto entry = parse_entry(*name, *value);
    if (!entry.has_value())
        return;
    if (existing.has_value())
        existing->apply_entry(*entry);
    else
        set(*storage_key, entry->scope, entry->update_via_cache).apply_entry(*entry);
}

void Registration::apply_stored_reset(StorageAPI::StorageAreaId area_id, Vector<Utf16String> const& names, Vector<Utf16String> const& values)
{
    auto storage_key = persisted_keys().get(area_id.value());
    if (!storage_key.has_value())
        return;
    HashTable<ByteString> kept_scopes;
    for (size_t i = 0; i < names.size() && i < values.size(); ++i) {
        if (!names[i].to_utf8().starts_with_bytes(SCRIPTS_NAME_PREFIX))
            kept_scopes.set(names[i].to_utf8().to_byte_string());
    }
    registration_map().remove_all_matching([&](auto const& registration_key, auto const& registration) {
        return registration_key.key == *storage_key && !kept_scopes.contains(registration_key.serialized_scope_url) && !registration->installing_worker() && !registration->waiting_worker();
    });
    for (size_t i = 0; i < names.size() && i < values.size(); ++i) {
        if (!names[i].to_utf8().starts_with_bytes(SCRIPTS_NAME_PREFIX))
            apply_stored_change(area_id, names[i], values[i]);
    }
    for (size_t i = 0; i < names.size() && i < values.size(); ++i) {
        if (names[i].to_utf8().starts_with_bytes(SCRIPTS_NAME_PREFIX))
            apply_stored_change(area_id, names[i], values[i]);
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
    if (auto scripts = serialize_scripts(*worker); scripts.has_value())
        client->store_cache(*area, scripts_name(registration.scope_url()), scripts.release_value());
    else
        client->remove_cache(*area, scripts_name(registration.scope_url()));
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

static bool runs_in(Registration const& registration, HTML::WorkerAgentParent const& agent)
{
    for (auto const* worker : { registration.installing_worker(), registration.waiting_worker(), registration.active_worker() }) {
        if (worker && worker->agent.ptr() == &agent)
            return true;
    }
    return false;
}

Registration* Registration::for_agent(HTML::WorkerAgentParent const& agent)
{
    for (auto& [registration_key, registration] : registration_map()) {
        if (runs_in(*registration, agent))
            return registration.ptr();
    }
    for (auto& registration : registrations_kept_until_cleared()) {
        if (runs_in(*registration, agent))
            return registration.ptr();
    }
    return nullptr;
}

Vector<NonnullRefPtr<Registration>> Registration::all_of_this_agent()
{
    Vector<NonnullRefPtr<Registration>> registrations;
    for (auto& [registration_key, registration] : registration_map())
        registrations.append(registration);
    return registrations;
}

void Registration::keep_until_cleared(NonnullRefPtr<Registration> registration)
{
    registrations_kept_until_cleared().append(move(registration));
}

RefPtr<Registration> Registration::take_kept_for_agent(HTML::WorkerAgentParent const& agent)
{
    auto& registrations = registrations_kept_until_cleared();
    for (size_t i = 0; i < registrations.size(); ++i) {
        if (runs_in(*registrations[i], agent))
            return registrations.take(i);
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
        if (auto area = persisted_areas().get(key.to_string()); area.has_value()) {
            client->remove_cache(*area, Utf16String::from_utf8(scope.serialize(URL::ExcludeFragment::Yes)));
            client->remove_cache(*area, scripts_name(scope));
        }
    }
}

void Registration::forget_deleted(StorageAPI::StorageKey const& key)
{
    registration_map().remove_all_matching([&](auto const& registration_key, auto const&) {
        return registration_key.key == key;
    });
    if (auto area = persisted_areas().take(key.to_string()); area.has_value())
        persisted_keys().remove(area->value());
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
