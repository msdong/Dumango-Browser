/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/Base64.h>
#include <AK/Hex.h>
#include <AK/JsonArray.h>
#include <AK/LexicalPath.h>
#include <AK/Memory.h>
#include <AK/QuickSort.h>
#include <AK/Random.h>
#include <AK/RefCounted.h>
#include <LibCore/Directory.h>
#include <LibCore/File.h>
#include <LibCore/System.h>
#include <LibCore/Timer.h>
#include <LibCrypto/Cipher/AESGCM.h>
#include <LibFileSystem/FileSystem.h>
#include <LibURL/Parser.h>
#include <LibWebView/Application.h>
#include <LibWebView/PasswordStore.h>
#include <LibWebView/ReadingList.h>
#include <LibWebView/Settings.h>
#include <LibWebView/SyncService.h>
#include <LibWebView/Utilities.h>

namespace WebView {

using namespace Sync;

static constexpr auto CONFIG_FILE = "Sync.json"sv;
static constexpr auto SECRETS_FILE = "Sync.secrets"sv;
static constexpr auto STATE_FILE = "SyncState.json"sv;
static constexpr auto BACKUP_DIRECTORY = "SyncBackups"sv;
// The sealed files of the other devices, as last downloaded from a WebDAV server, so that one that did not change is
// not downloaded again.
static constexpr auto CACHE_DIRECTORY = "SyncCache"sv;
static constexpr size_t BACKUPS_KEPT = 10;
static constexpr auto META_FILE = "sync.json"sv;

// The settings a sync takes along. What belongs to a device, such as its window, time zone, DNS or the state of its
// passwords, stays where it is.
static constexpr Array SYNCED_SETTINGS {
    "newTabPageURL"sv,
    "restorePreviousSession"sv,
    "languages"sv,
    "translationPrefersHigherQuality"sv,
    "appearance"sv,
    "content"sv,
    "tabs"sv,
    "browsingBehavior"sv,
    "searchEngine"sv,
    "autoplay"sv,
    "geolocation"sv,
    "microphone"sv,
    "notifications"sv,
    "globalPrivacyControl"sv,
    "contentBlockers"sv,
    "newTabFavorites"sv,
    "newTabPreferences"sv,
    "bankingSites"sv,
    "bankingWindowHint"sv,
    "fingerprintingProtection"sv,
    "serviceWorkers"sv,
};

static i64 now_ms()
{
    return UnixDateTime::now().milliseconds_since_epoch();
}

static String device_file_name(StringView device_id)
{
    return MUST(String::formatted("devices/{}.dsync", device_id));
}

static String default_device_name()
{
#if defined(AK_OS_WINDOWS)
    return "Dumango Browser unter Windows"_string;
#elif defined(AK_OS_MACOS)
    return "Dumango Browser unter macOS"_string;
#else
    return "Dumango Browser unter Linux"_string;
#endif
}

struct SyncService::Run : RefCounted<Run> {
    AK_ALLOC_WITH_KMALLOC;

    ~Run()
    {
        secure_zero(keyring.data_key.data(), keyring.data_key.size());
        secure_zero(keyring.digest_key.data(), keyring.digest_key.size());
    }

    OwnPtr<Transport> transport;
    Keyring keyring;
    Config config;
    HashMap<String, String> tags;
    Vector<DeviceFile> files;
    Optional<BookmarksForSync> bookmarks;
    bool bookmarks_requested { false };
    i64 now { 0 };

    // What the merge found, which the steps after it finish.
    HashMap<String, Collection> collections;
    JsonObject seen;
    String written_digest;
    bool own_file_missing { false };
    size_t damaged_files { 0 };
    Optional<String> apply_error;
    JsonObject remote_tags;
};

NonnullOwnPtr<SyncService> SyncService::create(ByteString config_directory, ByteString data_directory)
{
    auto service = adopt_own(*new SyncService(move(config_directory), move(data_directory)));
    service->load();
    return service;
}

SyncService::SyncService(ByteString config_directory, ByteString data_directory)
    : m_config_directory(move(config_directory))
    , m_data_directory(move(data_directory))
{
}

SyncService::~SyncService() = default;

void SyncService::load()
{
    if (m_config_directory.is_empty())
        return;

    if (auto json = read_json_file(LexicalPath::join(m_config_directory, CONFIG_FILE).string()); !json.is_error()) {
        auto const& object = json.value();
        m_config.enabled = object.get_bool("enabled"sv).value_or(false);
        m_config.mode = object.get_string("mode"sv).value_or({});
        m_config.folder = object.get_string("folder"sv).value_or({}).to_byte_string();
        m_config.webdav_url = object.get_string("webdavUrl"sv).value_or({});
        m_config.webdav_username = object.get_string("webdavUsername"sv).value_or({});
        m_config.device_id = object.get_string("deviceId"sv).value_or({});
        m_config.device_name = object.get_string("deviceName"sv).value_or(default_device_name());
        m_config.meta = object.get_object("meta"sv).value_or({});
        m_config.interval_minutes = object.get_u32("intervalMinutes"sv).value_or(15);
        if (auto collections = object.get_array("collections"sv); collections.has_value()) {
            collections->for_each([&](JsonValue const& value) {
                if (value.is_string() && COLLECTIONS.contains_slow(value.as_string()))
                    m_config.collections.set(value.as_string());
            });
        }
        if (!is_valid_device_id(m_config.device_id) || !m_config.mode.is_one_of("folder"sv, "webdav"sv))
            m_config.enabled = false;
    }

    if (auto json = read_json_file(LexicalPath::join(m_data_directory, STATE_FILE).string()); !json.is_error()) {
        auto const& object = json.value();
        m_seen = object.get_object("seen"sv).value_or({});
        m_remote_tags = object.get_object("remoteTags"sv).value_or({});
        m_written_digest = object.get_string("writtenDigest"sv).value_or({});
        if (auto last_sync = object.get_i64("lastSync"sv); last_sync.has_value())
            m_last_sync = UnixDateTime::from_milliseconds_since_epoch(*last_sync);
        if (auto last_error = object.get_string("lastError"sv); last_error.has_value())
            m_last_error = *last_error;
        m_devices = object.get_array("devices"sv).value_or({});
    }
}

void SyncService::persist_config() const
{
    if (m_config_directory.is_empty())
        return;
    JsonArray collections;
    for (auto name : COLLECTIONS) {
        if (m_config.collections.contains(name))
            collections.must_append(name);
    }
    JsonObject object;
    object.set("version"sv, 1);
    object.set("enabled"sv, m_config.enabled);
    object.set("mode"sv, m_config.mode);
    object.set("folder"sv, MUST(String::from_byte_string(m_config.folder)));
    object.set("webdavUrl"sv, m_config.webdav_url);
    object.set("webdavUsername"sv, m_config.webdav_username);
    object.set("deviceId"sv, m_config.device_id);
    object.set("deviceName"sv, m_config.device_name);
    object.set("meta"sv, m_config.meta);
    object.set("collections"sv, move(collections));
    object.set("intervalMinutes"sv, m_config.interval_minutes);
    if (auto result = write_json_file(LexicalPath::join(m_config_directory, CONFIG_FILE).string(), object); result.is_error())
        warnln("Unable to save the sync settings: {}", result.error());
}

void SyncService::persist_state() const
{
    if (m_data_directory.is_empty())
        return;
    JsonObject object;
    object.set("version"sv, 1);
    object.set("seen"sv, m_seen);
    object.set("remoteTags"sv, m_remote_tags);
    object.set("writtenDigest"sv, m_written_digest);
    if (m_last_sync.has_value())
        object.set("lastSync"sv, m_last_sync->milliseconds_since_epoch());
    if (m_last_error.has_value())
        object.set("lastError"sv, *m_last_error);
    object.set("devices"sv, m_devices);
    if (auto result = write_json_file(LexicalPath::join(m_data_directory, STATE_FILE).string(), object); result.is_error())
        warnln("Unable to save the sync state: {}", result.error());
}

// NB: The sync's key and the WebDAV password are sealed with the key of the saved passwords, which the system keystore
//     or the master password guards. While the passwords are locked, the sync waits.
bool SyncService::secrets_available() const
{
    return !Application::password_store().profile_key().is_locked();
}

ErrorOr<void> SyncService::store_secrets(ReadonlyBytes data_key, StringView webdav_password) const
{
    if (!secrets_available())
        return Error::from_string_literal("The passwords are locked");
    JsonObject secrets;
    secrets.set("dataKey"sv, TRY(encode_base64url(data_key, AK::OmitPadding::Yes)));
    secrets.set("webdavPassword"sv, webdav_password);
    auto plaintext = secrets.serialized();
    auto sealed = TRY(Crypto::Cipher::aes_256_gcm_seal(Application::password_store().profile_key().key(), plaintext.bytes()));

    JsonObject file;
    file.set("version"sv, 1);
    file.set("sealed"sv, TRY(encode_base64url(sealed, AK::OmitPadding::Yes)));
    auto path = LexicalPath::join(m_data_directory, SECRETS_FILE).string();
    TRY(write_json_file(path, file));
    return {};
}

ErrorOr<Optional<JsonObject>> SyncService::load_secrets() const
{
    if (!secrets_available())
        return Optional<JsonObject> {};
    auto file = read_json_file(LexicalPath::join(m_data_directory, SECRETS_FILE).string());
    if (file.is_error())
        return Error::from_string_literal("The sync's key is missing");
    auto sealed_text = file.value().get_string("sealed"sv);
    if (!sealed_text.has_value())
        return Error::from_string_literal("The sync's key is damaged");
    auto sealed = TRY(decode_base64url(*sealed_text));
    auto plaintext = TRY(Crypto::Cipher::aes_256_gcm_open(Application::password_store().profile_key().key(), sealed));
    auto json = JsonValue::from_string(StringView { plaintext.bytes() });
    secure_zero(plaintext.data(), plaintext.size());
    if (json.is_error() || !json.value().is_object())
        return Error::from_string_literal("The sync's key is damaged");
    return Optional<JsonObject> { json.value().as_object() };
}

void SyncService::forget_secrets() const
{
    (void)FileSystem::remove(LexicalPath::join(m_data_directory, SECRETS_FILE).string(), FileSystem::RecursionMode::Disallowed);
}

OwnPtr<Transport> SyncService::make_transport(Config const& config, StringView webdav_password) const
{
    if (config.mode == "folder"sv)
        return create_folder_transport(config.folder);
    if (config.mode == "webdav"sv) {
        auto url = URL::Parser::basic_parse(config.webdav_url);
        if (!url.has_value())
            return nullptr;
        return create_webdav_transport({ url.release_value(), config.webdav_username, MUST(String::from_utf8(webdav_password)) });
    }
    return nullptr;
}

JsonObject SyncService::status() const
{
    JsonObject status;
    status.set("enabled"sv, m_config.enabled);
    status.set("mode"sv, m_config.mode);
    status.set("folder"sv, MUST(String::from_byte_string(m_config.folder)));
    status.set("webdavUrl"sv, m_config.webdav_url);
    status.set("webdavUsername"sv, m_config.webdav_username);
    status.set("deviceName"sv, m_config.device_name.is_empty() ? default_device_name() : m_config.device_name);
    JsonObject collections;
    for (auto name : COLLECTIONS)
        collections.set(name, m_config.enabled ? m_config.collections.contains(name) : true);
    status.set("collections"sv, move(collections));
    status.set("intervalMinutes"sv, m_config.interval_minutes);
    status.set("running"sv, m_running);
    status.set("locked"sv, m_config.enabled && !secrets_available());
    if (m_last_sync.has_value())
        status.set("lastSync"sv, m_last_sync->milliseconds_since_epoch());
    if (m_last_error.has_value())
        status.set("lastError"sv, *m_last_error);
    JsonArray devices;
    m_devices.for_each([&](JsonValue const& device) {
        if (!device.is_object())
            return;
        auto copy = device.as_object();
        copy.set("thisDevice"sv, device.as_object().get_string("id"sv) == m_config.device_id);
        copy.remove("id"sv);
        devices.must_append(move(copy));
    });
    status.set("devices"sv, move(devices));
    status.set("minimumPasswordLength"sv, MINIMUM_PASSWORD_LENGTH);
    return status;
}

void SyncService::notify()
{
    if (on_status_changed)
        on_status_changed();
}

void SyncService::set_error(Optional<String> error)
{
    m_last_error = move(error);
}

void SyncService::start()
{
    if (!m_config.enabled)
        return;
    // NB: The first sync waits a moment, so that it does not slow down the start of the browser.
    m_retry_timer = Core::Timer::create_single_shot(AK::Duration::from_seconds(15), [this] { sync_now(); });
    m_retry_timer->start();
    schedule();
}

void SyncService::schedule()
{
    if (m_timer)
        m_timer->stop();
    if (!m_config.enabled || m_config.interval_minutes == 0)
        return;
    auto interval = AK::Duration::from_seconds(static_cast<i64>(m_config.interval_minutes) * 60);
    m_timer = Core::Timer::create_repeating(interval, [this] { sync_now(); });
    m_timer->start();
}

static HashTable<String> parse_collections(JsonObject const& request)
{
    HashTable<String> collections;
    auto chosen = request.get_object("collections"sv);
    for (auto name : COLLECTIONS) {
        if (!chosen.has_value() || chosen->get_bool(name).value_or(false))
            collections.set(MUST(String::from_utf8(name)));
    }
    return collections;
}

static u32 parse_interval(JsonObject const& request, u32 fallback)
{
    auto interval = request.get_u32("intervalMinutes"sv).value_or(fallback);
    return min(interval, 7u * 24 * 60);
}

void SyncService::set_up(JsonObject const& request, Function<void(Optional<String> error)> on_done)
{
    if (m_running) {
        on_done("Es läuft gerade eine Synchronisierung. Bitte gleich noch einmal versuchen."_string);
        return;
    }
    if (Application::the().is_banking_profile()) {
        on_done("Das Banking-Fenster wird nicht synchronisiert."_string);
        return;
    }
    if (!secrets_available()) {
        on_done("Bitte zuerst die Passwörter mit dem Master-Passwort entsperren."_string);
        return;
    }

    Config config;
    config.enabled = true;
    config.mode = request.get_string("mode"sv).value_or({});
    config.collections = parse_collections(request);
    config.interval_minutes = parse_interval(request, 15);
    config.device_name = request.get_string("deviceName"sv).value_or({}).trim_ascii_whitespace().value_or({});
    if (config.device_name.is_empty())
        config.device_name = default_device_name();
    if (config.device_name.bytes().size() > 100)
        config.device_name = MUST(config.device_name.substring_from_byte_offset(0, 100));
    config.device_id = m_config.device_id;
    if (!is_valid_device_id(config.device_id)) {
        u8 bytes[16];
        fill_with_random({ bytes, sizeof(bytes) });
        config.device_id = MUST(String::from_byte_string(encode_hex({ bytes, sizeof(bytes) })));
    }

    String webdav_password;
    if (config.mode == "folder"sv) {
        auto folder = request.get_string("folder"sv).value_or({}).trim_ascii_whitespace().value_or({});
        if (folder.is_empty() || !LexicalPath::is_absolute_path(folder)) {
            on_done("Bitte einen vollständigen Ordnerpfad angeben."_string);
            return;
        }
        // NB: The sync never goes into the profile itself, where it would sync its own files.
        auto canonical = LexicalPath::canonicalized_path(folder.to_byte_string());
        for (auto const& directory : { m_config_directory, m_data_directory }) {
            auto profile_directory = LexicalPath::canonicalized_path(directory);
            if (!profile_directory.is_empty() && (canonical == profile_directory || canonical.starts_with(ByteString::formatted("{}/", profile_directory)) || profile_directory.starts_with(ByteString::formatted("{}/", canonical)))) {
                on_done("Der Sync-Ordner darf nicht im Profil des Browsers liegen."_string);
                return;
            }
        }
        config.folder = canonical;
    } else if (config.mode == "webdav"sv) {
        auto url = request.get_string("url"sv).value_or({}).trim_ascii_whitespace().value_or({});
        if (auto problem = check_webdav_url(url); problem.has_value()) {
            on_done(*problem);
            return;
        }
        config.webdav_url = url;
        config.webdav_username = request.get_string("username"sv).value_or({});
        webdav_password = request.get_string("password"sv).value_or({});
        // NB: A sync set up again with the same server keeps the password it has, unless a new one is entered.
        if (webdav_password.is_empty() && m_config.mode == "webdav"sv && m_config.webdav_url == config.webdav_url && m_config.webdav_username == config.webdav_username) {
            if (auto secrets = load_secrets(); !secrets.is_error() && secrets.value().has_value())
                webdav_password = secrets.value()->get_string("webdavPassword"sv).value_or({});
        }
        if (config.webdav_username.is_empty() || webdav_password.is_empty()) {
            on_done("Bitte Benutzername und Passwort des WebDAV-Kontos angeben."_string);
            return;
        }
    } else {
        on_done("Bitte einen Ordner oder einen WebDAV-Server wählen."_string);
        return;
    }

    auto sync_password = request.get_string("syncPassword"sv).value_or({});
    if (sync_password.bytes().size() < MINIMUM_PASSWORD_LENGTH) {
        on_done(MUST(String::formatted("Das Sync-Passwort braucht mindestens {} Zeichen.", MINIMUM_PASSWORD_LENGTH)));
        return;
    }
    auto create_new = request.get_bool("createNew"sv).value_or(false);

    auto transport = make_transport(config, webdav_password);
    if (!transport) {
        on_done("Die Adresse ist ungültig."_string);
        return;
    }
    m_running = true;
    notify();

    struct SetUp : RefCounted<SetUp> {
        AK_ALLOC_WITH_KMALLOC;
        OwnPtr<Transport> transport;
        Config config;
        String webdav_password;
        String sync_password;
        bool create_new { false };
        Function<void(Optional<String>)> on_done;
    };
    auto setup = adopt_ref(*new SetUp);
    setup->transport = move(transport);
    setup->config = move(config);
    setup->webdav_password = move(webdav_password);
    setup->sync_password = move(sync_password);
    setup->create_new = create_new;
    setup->on_done = move(on_done);

    auto fail = [this, setup](String message) {
        m_running = false;
        auto on_done = move(setup->on_done);
        notify();
        on_done(move(message));
    };

    setup->transport->prepare([this, setup, fail](Optional<TransportError> failure) {
        if (failure.has_value()) {
            fail(failure->message);
            return;
        }
        setup->transport->read(META_FILE, [this, setup, fail](TransportResult<Optional<ByteBuffer>> result) {
            if (auto* failure = result.get_pointer<TransportError>()) {
                fail(failure->message);
                return;
            }
            auto& existing = result.get<Optional<ByteBuffer>>();

            auto finish = [this, setup, fail](JsonObject meta, Keyring keyring) {
                if (auto stored = store_secrets(keyring.data_key, setup->webdav_password); stored.is_error()) {
                    fail(MUST(String::formatted("Der Schlüssel der Synchronisierung lässt sich nicht speichern ({}).", stored.error())));
                    return;
                }
                secure_zero(keyring.data_key.data(), keyring.data_key.size());
                // NB: A sync with another place, or another key, starts over; what this device last synced belongs
                //     to the old one.
                auto same_sync = m_config.meta.get_string("key"sv) == meta.get_string("key"sv) && m_config.device_id == setup->config.device_id;
                setup->config.meta = move(meta);
                m_config = move(setup->config);
                if (!same_sync) {
                    m_seen = {};
                    m_remote_tags = {};
                    m_written_digest = {};
                    m_devices = {};
                }
                m_last_error = {};
                persist_config();
                persist_state();
                m_running = false;
                schedule();
                auto on_done = move(setup->on_done);
                on_done({});
                sync_now();
            };

            if (existing.has_value()) {
                auto meta = JsonValue::from_string(StringView { existing->bytes() });
                if (meta.is_error() || !meta.value().is_object()) {
                    fail("Die Datei sync.json am Sync-Ort ist beschädigt."_string);
                    return;
                }
                auto keyring = open_meta(meta.value().as_object(), setup->sync_password);
                if (keyring.is_error()) {
                    fail("Die Datei sync.json am Sync-Ort ist beschädigt oder von einer neueren Version."_string);
                    return;
                }
                if (!keyring.value().has_value()) {
                    fail("Das Sync-Passwort ist falsch."_string);
                    return;
                }
                finish(meta.value().as_object(), keyring.release_value().release_value());
                return;
            }

            if (!setup->create_new) {
                fail("An diesem Ort gibt es noch keine Synchronisierung. Bitte „Neue Synchronisierung anlegen“ wählen."_string);
                return;
            }
            Keyring keyring;
            auto meta = create_meta(setup->sync_password, keyring);
            if (meta.is_error()) {
                fail("Der Schlüssel der Synchronisierung lässt sich nicht erzeugen."_string);
                return;
            }
            auto meta_object = meta.release_value();
            auto serialized_meta = meta_object.serialized();
            auto bytes = MUST(ByteBuffer::copy(serialized_meta.bytes()));
            setup->transport->write(META_FILE, move(bytes), [setup, fail, finish, meta_object, keyring = move(keyring)](Optional<TransportError> failure) mutable {
                if (failure.has_value()) {
                    fail(failure->message);
                    return;
                }
                finish(move(meta_object), move(keyring));
            });
        });
    });
}

void SyncService::change_options(JsonObject const& request)
{
    if (!m_config.enabled)
        return;
    auto collections = parse_collections(request);
    // NB: A collection that is synced again starts over, so that nothing removed while it was off goes elsewhere.
    for (auto name : COLLECTIONS) {
        if (!m_config.collections.contains(name) || !collections.contains(name))
            m_seen.remove(name);
    }
    m_config.collections = move(collections);
    m_config.interval_minutes = parse_interval(request, m_config.interval_minutes);
    if (auto name = request.get_string("deviceName"sv); name.has_value()) {
        auto trimmed = name->trim_ascii_whitespace().value_or({});
        if (!trimmed.is_empty() && trimmed.bytes().size() <= 100)
            m_config.device_name = trimmed;
    }
    persist_config();
    persist_state();
    schedule();
    notify();
    sync_now();
}

void SyncService::turn_off()
{
    if (m_timer)
        m_timer->stop();
    if (m_retry_timer)
        m_retry_timer->stop();
    m_config.enabled = false;
    m_config.meta = {};
    m_seen = {};
    m_remote_tags = {};
    m_written_digest = {};
    m_devices = {};
    m_last_error = {};
    m_last_sync = {};
    forget_secrets();
    (void)FileSystem::remove(LexicalPath::join(m_data_directory, CACHE_DIRECTORY).string(), FileSystem::RecursionMode::Allowed);
    persist_config();
    persist_state();
    notify();
}

void SyncService::sync_now()
{
    if (!m_config.enabled)
        return;
    if (m_running) {
        m_run_again = true;
        return;
    }
    begin_run();
}

void SyncService::finish_run(Optional<String> error)
{
    m_running = false;
    if (error.has_value())
        warnln("Sync failed: {}", *error);
    set_error(move(error));
    persist_state();
    notify();
    if (exchange(m_run_again, false))
        sync_now();
}

void SyncService::begin_run()
{
    if (!secrets_available()) {
        set_error("Gesperrt: Die Synchronisierung wartet, bis die Passwörter mit dem Master-Passwort entsperrt sind."_string);
        notify();
        return;
    }
    auto secrets = load_secrets();
    if (secrets.is_error() || !secrets.value().has_value()) {
        set_error("Der Schlüssel der Synchronisierung fehlt. Bitte die Synchronisierung neu einrichten."_string);
        notify();
        return;
    }
    auto data_key = decode_base64url(secrets.value()->get_string("dataKey"sv).value_or({}));
    auto keyring = data_key.is_error() ? ErrorOr<Keyring> { data_key.release_error() } : keyring_from_data_key(data_key.value());
    if (!data_key.is_error())
        secure_zero(data_key.value().data(), data_key.value().size());
    if (keyring.is_error()) {
        set_error("Der Schlüssel der Synchronisierung ist beschädigt. Bitte die Synchronisierung neu einrichten."_string);
        notify();
        return;
    }

    auto run = adopt_ref(*new Run);
    run->config = m_config;
    run->keyring = keyring.release_value();
    run->transport = make_transport(m_config, secrets.value()->get_string("webdavPassword"sv).value_or({}));
    run->now = now_ms();
    if (!run->transport) {
        set_error("Die Adresse der Synchronisierung ist ungültig."_string);
        notify();
        return;
    }
    m_running = true;
    notify();

    run->transport->prepare([this, run](Optional<TransportError> failure) {
        if (failure.has_value()) {
            finish_run(failure->message);
            return;
        }
        continue_with_meta(run);
    });
}

void SyncService::continue_with_meta(NonnullRefPtr<Run> run)
{
    run->transport->read(META_FILE, [this, run](TransportResult<Optional<ByteBuffer>> result) {
        if (auto* failure = result.get_pointer<TransportError>()) {
            finish_run(failure->message);
            return;
        }
        auto& existing = result.get<Optional<ByteBuffer>>();
        if (!existing.has_value()) {
            // NB: The place lost its sync.json, such as when a folder was cleaned up; this device still has it.
            auto serialized_meta = run->config.meta.serialized();
            auto bytes = MUST(ByteBuffer::copy(serialized_meta.bytes()));
            run->transport->write(META_FILE, move(bytes), [this, run](Optional<TransportError> failure) {
                if (failure.has_value()) {
                    finish_run(failure->message);
                    return;
                }
                continue_with_files(run);
            });
            return;
        }
        auto meta = JsonValue::from_string(StringView { existing->bytes() });
        if (meta.is_error() || !meta.value().is_object() || meta.value().as_object().get_string("key"sv) != run->config.meta.get_string("key"sv)) {
            finish_run("Die Synchronisierung wurde auf einem anderen Gerät mit einem neuen Sync-Passwort neu angelegt. Bitte hier neu einrichten."_string);
            return;
        }
        continue_with_files(run);
    });
}

void SyncService::continue_with_files(NonnullRefPtr<Run> run)
{
    run->transport->list_devices([this, run](TransportResult<HashMap<String, String>> result) {
        if (auto* failure = result.get_pointer<TransportError>()) {
            finish_run(failure->message);
            return;
        }
        run->tags = move(result.get<HashMap<String, String>>());
        run->own_file_missing = !run->tags.contains(run->config.device_id);

        // The files are read one after another, which keeps the memory a sync needs low.
        auto ids = make_ref_counted<RefCountedIds>();
        for (auto const& it : run->tags)
            ids->ids.append(it.key);
        quick_sort(ids->ids);
        read_next_file(run, ids, 0);
    });
}

void SyncService::read_next_file(NonnullRefPtr<Run> run, NonnullRefPtr<RefCountedIds> ids, size_t index)
{
    if (index >= ids->ids.size()) {
        load_bookmarks(run);
        return;
    }
    auto const& id = ids->ids[index];
    auto tag = run->tags.get(id).value_or({});
    auto cache_path = LexicalPath::join(m_data_directory, CACHE_DIRECTORY, ByteString::formatted("{}.dsync", id)).string();
    auto use_cache = run->config.mode == "webdav"sv && !tag.is_empty() && m_remote_tags.get_string(id) == tag && !m_data_directory.is_empty();

    auto process = [this, run, ids, index, tag, cache_path](Optional<ByteBuffer> const& bytes, bool from_network) {
        auto const& id = ids->ids[index];
        if (bytes.has_value()) {
            auto file = open_device_file(*bytes, run->keyring);
            if (file.is_error() || file.value().device_id != id) {
                // NB: A damaged file of one device does not hold up the others; it is left as it is.
                warnln("Sync: skipping the file of device {}", id);
                run->damaged_files++;
            } else {
                run->files.append(file.release_value());
                if (from_network && run->config.mode == "webdav"sv && !tag.is_empty()) {
                    auto cached = [&]() -> ErrorOr<void> {
                        TRY(Core::Directory::create(LexicalPath { cache_path }.parent(), Core::Directory::CreateDirectories::Yes, 0700));
                        auto cache_file = TRY(Core::File::open(cache_path, Core::File::OpenMode::Write | Core::File::OpenMode::Truncate, 0600));
                        TRY(cache_file->write_until_depleted(*bytes));
                        return {};
                    }();
                    if (!cached.is_error())
                        run->remote_tags.set(id, tag);
                }
            }
        }
        read_next_file(run, ids, index + 1);
    };

    if (use_cache) {
        auto cached = [&]() -> ErrorOr<ByteBuffer> {
            auto file = TRY(Core::File::open(cache_path, Core::File::OpenMode::Read));
            return file->read_until_eof();
        }();
        if (!cached.is_error()) {
            run->remote_tags.set(id, tag);
            process(cached.release_value(), false);
            return;
        }
    }

    run->transport->read(device_file_name(id), [this, run, process = move(process)](TransportResult<Optional<ByteBuffer>> result) mutable {
        if (auto* failure = result.get_pointer<TransportError>()) {
            finish_run(failure->message);
            return;
        }
        process(result.get<Optional<ByteBuffer>>(), true);
    });
}

void SyncService::load_bookmarks(NonnullRefPtr<Run> run)
{
    if (!run->config.collections.contains(BOOKMARKS)) {
        merge_and_apply(run);
        return;
    }
    Application::the().request_bookmarks_for_sync([this, run](Optional<BookmarksForSync> bookmarks) {
        run->bookmarks = move(bookmarks);
        merge_and_apply(run);
    });
}

// The items of each collection as this device has them; nothing for one that it cannot read now.
static HashMap<String, JsonValue> local_passwords()
{
    auto& store = Application::password_store();
    HashMap<String, JsonValue> items;
    for (auto const& login : store.logins()) {
        auto password = store.password(login.id);
        if (password.is_error())
            continue;
        JsonObject item;
        item.set("origin"sv, login.origin);
        item.set("username"sv, login.username);
        item.set("password"sv, password.release_value());
        item.set("createdAt"sv, login.created_at.milliseconds_since_epoch());
        item.set("changedAt"sv, login.changed_at.milliseconds_since_epoch());
        items.set(MUST(String::formatted("l:{}\n{}", login.origin, login.username)), move(item));
    }
    for (auto const& origin : store.never_saved_origins())
        items.set(MUST(String::formatted("n:{}", origin)), true);
    return items;
}

static HashMap<String, JsonValue> local_settings()
{
    HashMap<String, JsonValue> items;
    auto settings = Application::settings().serialize_json();
    if (!settings.is_object())
        return items;
    for (auto key : SYNCED_SETTINGS) {
        if (auto value = settings.as_object().get(key); value.has_value() && !value->is_null())
            items.set(MUST(String::from_utf8(key)), *value);
    }
    return items;
}

static HashMap<String, JsonValue> local_reading_list()
{
    HashMap<String, JsonValue> items;
    for (auto const& entry : Application::reading_list().entries()) {
        JsonObject item;
        item.set("url"sv, entry.url);
        item.set("title"sv, entry.title);
        if (entry.byline.has_value())
            item.set("byline"sv, *entry.byline);
        if (entry.site_name.has_value())
            item.set("siteName"sv, *entry.site_name);
        item.set("content"sv, entry.content_html);
        item.set("wordCount"sv, entry.word_count);
        item.set("addedAt"sv, entry.added_at.milliseconds_since_epoch());
        item.set("read"sv, entry.read);
        items.set(entry.url, move(item));
    }
    return items;
}

static i64 time_of(JsonValue const& data, StringView key)
{
    if (!data.is_object())
        return 0;
    return data.as_object().get_i64(key).value_or(0);
}

static ErrorOr<void> apply_passwords(MergeResult const& result)
{
    Vector<SyncedLoginChange> changes;
    Vector<String> never_saved_added;
    Vector<String> never_saved_removed;
    for (auto const& [id, data] : result.changed) {
        if (id.starts_with_bytes("n:"sv)) {
            never_saved_added.append(MUST(id.substring_from_byte_offset(2)));
            continue;
        }
        if (!data.is_object())
            continue;
        auto const& object = data.as_object();
        auto origin = object.get_string("origin"sv);
        auto password = object.get_string("password"sv);
        if (!origin.has_value() || !password.has_value())
            continue;
        changes.append({ *origin, object.get_string("username"sv).value_or({}), *password,
            UnixDateTime::from_milliseconds_since_epoch(object.get_i64("createdAt"sv).value_or(0)),
            UnixDateTime::from_milliseconds_since_epoch(object.get_i64("changedAt"sv).value_or(0)) });
    }
    for (auto const& id : result.removed) {
        if (id.starts_with_bytes("n:"sv)) {
            never_saved_removed.append(MUST(id.substring_from_byte_offset(2)));
            continue;
        }
        if (!id.starts_with_bytes("l:"sv))
            continue;
        auto rest = id.bytes_as_string_view().substring_view(2);
        auto newline = rest.find('\n');
        if (!newline.has_value())
            continue;
        changes.append({ MUST(String::from_utf8(rest.substring_view(0, *newline))), MUST(String::from_utf8(rest.substring_view(*newline + 1))), {}, {}, {} });
    }
    return Application::password_store().apply_sync(changes, never_saved_added, never_saved_removed);
}

static void apply_settings(MergeResult const& result)
{
    auto settings = Application::settings().serialize_json();
    if (!settings.is_object())
        return;
    auto object = settings.as_object();
    for (auto const& [key, value] : result.changed) {
        if (SYNCED_SETTINGS.contains_slow(key))
            object.set(key, value);
    }
    for (auto const& key : result.removed) {
        if (SYNCED_SETTINGS.contains_slow(key))
            object.remove(key);
    }
    Application::settings().replace_with_json(object, Settings::PersistChange::Yes);
}

static void apply_reading_list(MergeResult const& result)
{
    Vector<ReadingListEntry> entries;
    for (auto const& [url, data] : result.changed) {
        if (!data.is_object())
            continue;
        auto const& object = data.as_object();
        auto title = object.get_string("title"sv);
        auto content = object.get_string("content"sv);
        if (!title.has_value() || !content.has_value())
            continue;
        ReadingListEntry entry;
        entry.url = url;
        entry.title = *title;
        if (auto byline = object.get_string("byline"sv); byline.has_value())
            entry.byline = *byline;
        if (auto site_name = object.get_string("siteName"sv); site_name.has_value())
            entry.site_name = *site_name;
        entry.content_html = *content;
        entry.word_count = object.get_u32("wordCount"sv).value_or(0);
        entry.added_at = UnixDateTime::from_milliseconds_since_epoch(object.get_i64("addedAt"sv).value_or(0));
        entry.read = object.get_bool("read"sv).value_or(false);
        entries.append(move(entry));
    }
    Application::reading_list().apply_sync(move(entries), result.removed);
}

void SyncService::merge_and_apply(NonnullRefPtr<Run> run)
{
    Vector<Collection const*> remotes_of[COLLECTIONS.size()];
    for (auto const& file : run->files) {
        for (size_t i = 0; i < COLLECTIONS.size(); ++i) {
            if (auto collection = file.collections.get(COLLECTIONS[i]); collection.has_value())
                remotes_of[i].append(&collection.value());
        }
    }

    auto seen = m_seen;
    // NB: What this device knew of a collection it cannot read now stays as it was.
    run->seen = seen;
    Optional<MergeResult> bookmark_result;
    bool changes_here = false;

    struct Pending {
        StringView name;
        MergeResult result;
    };
    Vector<Pending> pending;

    for (size_t i = 0; i < COLLECTIONS.size(); ++i) {
        auto name = COLLECTIONS[i];
        if (!run->config.collections.contains(name))
            continue;

        Optional<HashMap<String, JsonValue>> local;
        ItemTime first_sync_time;
        if (name == BOOKMARKS) {
            if (run->bookmarks.has_value())
                local = flatten_bookmarks(run->bookmarks->items);
            first_sync_time = [](JsonValue const& data) { return time_of(data, "dateAdded"sv); };
        } else if (name == PASSWORDS) {
            if (secrets_available())
                local = local_passwords();
            first_sync_time = [](JsonValue const& data) { return data.is_object() ? time_of(data, "changedAt"sv) : 0; };
        } else if (name == SETTINGS) {
            local = local_settings();
            first_sync_time = [](JsonValue const&) { return i64 { 0 }; };
        } else if (name == READING_LIST) {
            local = local_reading_list();
            first_sync_time = [](JsonValue const& data) { return time_of(data, "addedAt"sv); };
        }

        if (!local.has_value()) {
            // NB: What this device cannot read now is passed on as the other devices have it.
            run->collections.set(MUST(String::from_utf8(name)), merge_remote_only(remotes_of[i], run->now));
            continue;
        }

        auto last_seen = parse_seen(seen.get_object(name).value_or({}));
        auto result = merge(*local, last_seen, remotes_of[i], run->keyring.digest_key, run->now, first_sync_time);
        run->collections.set(MUST(String::from_utf8(name)), result.merged);
        if (!result.changed.is_empty() || !result.removed.is_empty())
            changes_here = true;
        pending.append({ name, move(result) });
    }

    // Before anything here changes, the files it changes are copied aside.
    if (changes_here) {
        if (auto backup = back_up_profile(); backup.is_error()) {
            finish_run(MUST(String::formatted("Vor der Synchronisierung ließ sich keine Sicherungskopie anlegen ({}). Es wurde nichts geändert.", backup.error())));
            return;
        }
    }

    Optional<String> apply_error;
    for (auto& [name, result] : pending) {
        bool applied = true;
        if (!result.changed.is_empty() || !result.removed.is_empty()) {
            if (name == PASSWORDS) {
                if (auto applied_passwords = apply_passwords(result); applied_passwords.is_error()) {
                    apply_error = MUST(String::formatted("Die Passwörter ließen sich nicht übernehmen ({}).", applied_passwords.error()));
                    applied = false;
                }
            } else if (name == SETTINGS) {
                apply_settings(result);
            } else if (name == READING_LIST) {
                apply_reading_list(result);
            } else if (name == BOOKMARKS) {
                bookmark_result = move(result);
                continue;
            }
        }
        if (applied)
            run->seen.set(name, serialize_seen(result.seen));
        else if (auto previous = seen.get_object(name); previous.has_value())
            run->seen.set(name, *previous);
    }

    if (!bookmark_result.has_value()) {
        if (auto it = pending.find_if([](auto const& entry) { return entry.name == BOOKMARKS; }); it != pending.end())
            run->seen.set(BOOKMARKS, serialize_seen(it->result.seen));
        run->apply_error = move(apply_error);
        write_own_file(run);
        return;
    }

    // NB: The bookmarks live in the UI. They are only replaced if they did not change while the sync ran; otherwise this
    //     device keeps what it knew of them, and the next sync takes them along.
    auto tree = build_bookmark_tree(bookmark_result->merged);
    auto bookmark_seen = serialize_seen(bookmark_result->seen);
    Application::the().apply_synced_bookmarks(tree, run->bookmarks->revision, [this, run, bookmark_seen = move(bookmark_seen), seen, apply_error = move(apply_error)](bool applied) mutable {
        if (applied) {
            run->seen.set(BOOKMARKS, move(bookmark_seen));
        } else {
            if (auto previous = seen.get_object(BOOKMARKS); previous.has_value())
                run->seen.set(BOOKMARKS, *previous);
            m_run_again = true;
        }
        run->apply_error = move(apply_error);
        write_own_file(run);
    });
}

void SyncService::write_own_file(NonnullRefPtr<Run> run)
{
    DeviceFile file;
    file.device_id = run->config.device_id;
    file.device_name = run->config.device_name;
    file.collections = run->collections;

    // NB: The file is only written again when what it holds changed, so that an idle sync sends nothing.
    JsonObject collections;
    for (auto const& [name, collection] : file.collections)
        collections.set(name, serialize_collection(collection));
    auto content_digest = digest(run->keyring.digest_key, JsonValue { collections });

    m_seen = run->seen;
    m_remote_tags = run->remote_tags;
    auto finish = [this, run] {
        // What the devices are, for the settings to show.
        JsonArray devices;
        auto add_device = [&](String const& id, String const& name, i64 written) {
            JsonObject device;
            device.set("id"sv, id);
            device.set("name"sv, name);
            device.set("written"sv, written);
            devices.must_append(move(device));
        };
        add_device(run->config.device_id, run->config.device_name, run->now);
        for (auto const& file : run->files) {
            if (file.device_id != run->config.device_id)
                add_device(file.device_id, file.device_name, file.written);
        }
        m_devices = move(devices);
        m_last_sync = UnixDateTime::from_milliseconds_since_epoch(run->now);
        Optional<String> error = move(run->apply_error);
        if (!error.has_value() && run->damaged_files > 0)
            error = MUST(String::formatted("{} Sync-Datei(en) anderer Geräte ließen sich nicht öffnen und wurden übersprungen.", run->damaged_files));
        finish_run(move(error));
    };

    if (content_digest == m_written_digest && !run->own_file_missing) {
        finish();
        return;
    }
    file.written = run->now;
    auto sealed = seal_device_file(file, run->keyring);
    if (sealed.is_error()) {
        finish_run(MUST(String::formatted("Die Sync-Datei ließ sich nicht verschlüsseln ({}).", sealed.error())));
        return;
    }
    run->transport->write(device_file_name(run->config.device_id), sealed.release_value(), [this, run, content_digest, finish](Optional<TransportError> failure) {
        if (failure.has_value()) {
            finish_run(failure->message);
            return;
        }
        m_written_digest = content_digest;
        finish();
    });
}

static ByteString backup_timestamp()
{
    auto now = UnixDateTime::now();
    return ByteString::formatted("{}", now.milliseconds_since_epoch());
}

ErrorOr<void> SyncService::back_up_profile() const
{
    if (m_data_directory.is_empty())
        return {};
    auto root = LexicalPath::join(m_data_directory, BACKUP_DIRECTORY).string();
    auto directory = LexicalPath::join(root, backup_timestamp()).string();
    TRY(Core::Directory::create(LexicalPath { directory }, Core::Directory::CreateDirectories::Yes, 0700));

    auto copy = [&](ByteString const& source_directory, StringView name) -> ErrorOr<void> {
        auto source = LexicalPath::join(source_directory, name).string();
        if (!FileSystem::exists(source))
            return {};
        auto contents = TRY(TRY(Core::File::open(source, Core::File::OpenMode::Read))->read_until_eof());
        auto file = TRY(Core::File::open(LexicalPath::join(directory, name).string(), Core::File::OpenMode::Write | Core::File::OpenMode::Truncate, 0600));
        TRY(file->write_until_depleted(contents));
        return {};
    };
    TRY(copy(m_config_directory, "Bookmarks.json"sv));
    TRY(copy(m_config_directory, "Settings.json"sv));
    TRY(copy(m_data_directory, "Passwords.json"sv));
    TRY(copy(m_data_directory, "ReadingList.json"sv));

    // NB: Only the newest copies stay; the names are times, so they sort by age.
    Vector<ByteString> backups;
    (void)Core::Directory::for_each_entry(root, Core::DirIterator::SkipDots, [&](auto const& entry, auto const&) -> ErrorOr<IterationDecision> {
        if (entry.type == Core::DirectoryEntry::Type::Directory && entry.name.template to_number<u64>().has_value())
            backups.append(entry.name);
        return IterationDecision::Continue;
    });
    quick_sort(backups, [](auto const& a, auto const& b) { return a.template to_number<u64>().value() < b.template to_number<u64>().value(); });
    while (backups.size() > BACKUPS_KEPT) {
        (void)FileSystem::remove(LexicalPath::join(root, backups.take_first()).string(), FileSystem::RecursionMode::Allowed);
    }
    return {};
}

}
