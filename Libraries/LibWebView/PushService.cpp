/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/Base64.h>
#include <AK/JsonArray.h>
#include <AK/JsonObject.h>
#include <AK/JsonValue.h>
#include <AK/LexicalPath.h>
#include <AK/Memory.h>
#include <AK/Random.h>
#include <LibCore/Directory.h>
#include <LibCore/File.h>
#include <LibCore/System.h>
#include <LibCore/Timer.h>
#include <LibCrypto/Cipher/AESGCM.h>
#include <LibHTTP/HeaderList.h>
#include <LibRequests/RequestClient.h>
#include <LibRequests/WebSocket.h>
#include <LibURL/Parser.h>
#include <LibWebView/Application.h>
#include <LibWebView/PushService.h>

namespace WebView {

static constexpr auto push_service_url = "wss://push.services.mozilla.com/"sv;
// NB: The service closes a connection that says nothing for a while; a ping now and then keeps it open.
static constexpr auto ping_interval = AK::Duration::from_seconds(300);
static constexpr size_t maximum_sealed_file_size = 4 * MiB;

static ByteString file_path(ByteString const& directory)
{
    return LexicalPath::join(directory, "PushSubscriptions.sealed"sv).string();
}

NonnullOwnPtr<PushService> PushService::create(ByteString directory, ProfileKey::UseSystemKeystore use_system_keystore, MayReachService may_reach_service)
{
    // NB: Messages arrive while the passwords are locked too, so the key is never sealed with the master password.
    auto no_master_password = MasterPassword::load({});
    auto key = ProfileKey::open(directory, "PushKey"sv, "Dumango Browser: Schlüssel der Push-Abos"sv, use_system_keystore, no_master_password);
    if (key.is_error()) {
        warnln("Unable to open the key of the push subscriptions: {}", key.error());
        key = MUST(ProfileKey::ephemeral());
    }
    auto service = adopt_own(*new PushService(move(directory), key.release_value(), may_reach_service));
    service->load();
    // NB: Connecting waits for the browser to have started, so the start is not slowed by it.
    service->m_reconnect_timer = Core::Timer::create_single_shot(AK::Duration::from_seconds(3), [service = service.ptr()] { service->connect_if_needed(); });
    service->m_reconnect_timer->start();
    return service;
}

PushService::PushService(ByteString directory, ProfileKey key, MayReachService may_reach_service)
    : m_may_reach_service(may_reach_service)
    , m_directory(move(directory))
    , m_key(move(key))
{
}

PushService::~PushService()
{
    disconnect();
}

static Optional<ByteBuffer> from_base64url(Optional<String const&> text)
{
    if (!text.has_value())
        return {};
    auto decoded = decode_base64url(text->bytes_as_string_view());
    if (decoded.is_error())
        return {};
    return decoded.release_value();
}

static String to_base64url(ReadonlyBytes bytes)
{
    return MUST(encode_base64url(bytes, AK::OmitPadding::Yes));
}

void PushService::load()
{
    auto file = Core::File::open(file_path(m_directory), Core::File::OpenMode::Read);
    if (file.is_error() || m_key.is_locked())
        return;
    auto sealed = file.value()->read_until_eof();
    if (sealed.is_error() || sealed.value().size() > maximum_sealed_file_size)
        return;
    auto plaintext = Crypto::Cipher::aes_256_gcm_open(m_key.key(), sealed.value());
    if (plaintext.is_error())
        return;
    ScopeGuard forget = [&] { secure_zero(plaintext.value().data(), plaintext.value().size()); };
    auto json = JsonValue::from_string(StringView { plaintext.value().bytes() });
    if (json.is_error() || !json.value().is_object())
        return;
    auto const& root = json.value().as_object();
    m_uaid = root.get_string("uaid"sv).value_or({});
    auto subscriptions = root.get_array("subscriptions"sv);
    if (!subscriptions.has_value())
        return;
    subscriptions->for_each([&](JsonValue const& value) {
        if (!value.is_object())
            return;
        auto const& entry = value.as_object();
        auto scope = URL::Parser::basic_parse(entry.get_string("scope"sv).value_or({}));
        auto endpoint = URL::Parser::basic_parse(entry.get_string("endpoint"sv).value_or({}));
        auto channel_id = entry.get_string("channelId"sv);
        auto private_key = from_base64url(entry.get_string("privateKey"sv));
        auto public_key = from_base64url(entry.get_string("publicKey"sv));
        auto auth = from_base64url(entry.get_string("auth"sv));
        auto server_key = from_base64url(entry.get_string("applicationServerKey"sv));
        if (!scope.has_value() || !endpoint.has_value() || !channel_id.has_value() || !private_key.has_value() || !public_key.has_value() || !auth.has_value())
            return;
        m_subscriptions.append({
            .scope = scope.release_value(),
            .channel_id = *channel_id,
            .endpoint = endpoint.release_value(),
            .application_server_key = server_key.value_or({}),
            .keys = { private_key.release_value(), public_key.release_value(), auth.release_value() },
            .created_at = UnixDateTime::from_milliseconds_since_epoch(entry.get_integer<i64>("createdAt"sv).value_or(0)),
        });
    });
}

ErrorOr<void> PushService::save() const
{
    if (m_key.is_locked())
        return Error::from_string_literal("The key of the push subscriptions is locked");
    JsonArray subscriptions;
    for (auto const& subscription : m_subscriptions) {
        JsonObject entry;
        entry.set("scope"sv, subscription.scope.serialize());
        entry.set("channelId"sv, subscription.channel_id);
        entry.set("endpoint"sv, subscription.endpoint.serialize());
        entry.set("applicationServerKey"sv, to_base64url(subscription.application_server_key));
        entry.set("privateKey"sv, to_base64url(subscription.keys.private_key));
        entry.set("publicKey"sv, to_base64url(subscription.keys.public_key));
        entry.set("auth"sv, to_base64url(subscription.keys.auth_secret));
        entry.set("createdAt"sv, subscription.created_at.milliseconds_since_epoch());
        TRY(subscriptions.append(move(entry)));
    }
    JsonObject root;
    root.set("uaid"sv, m_uaid);
    root.set("subscriptions"sv, move(subscriptions));
    auto plaintext = root.serialized().to_byte_string();
    auto sealed = Crypto::Cipher::aes_256_gcm_seal(m_key.key(), plaintext.bytes());
    secure_zero(const_cast<char*>(plaintext.characters()), plaintext.length());
    auto data = TRY(sealed);
    auto temporary = ByteString::formatted("{}.tmp", file_path(m_directory));
    TRY(Core::Directory::create(m_directory, Core::Directory::CreateDirectories::Yes, 0700));
    {
        auto file = TRY(Core::File::open(temporary, Core::File::OpenMode::Write | Core::File::OpenMode::Truncate, 0600));
        TRY(file->write_until_depleted(data.bytes()));
    }
#if defined(AK_OS_WINDOWS)
    // NB: Windows does not replace an existing file by renaming another onto it.
    (void)Core::System::unlink(file_path(m_directory));
#endif
    TRY(Core::System::rename(temporary, file_path(m_directory)));
    return {};
}

Optional<PushSubscriptionRecord const&> PushService::subscription_for(URL::URL const& scope) const
{
    for (auto const& subscription : m_subscriptions) {
        if (subscription.scope == scope)
            return subscription;
    }
    return {};
}

bool PushService::may_connect() const
{
    return m_may_reach_service == MayReachService::Yes && Application::settings().push_messages_enabled()
        && Application::settings().background_networking_enabled() && !m_key.is_locked();
}

void PushService::connections_allowed_changed()
{
    if (!may_connect()) {
        disconnect();
        return;
    }
    connect_if_needed();
}

void PushService::connect_if_needed()
{
    if (m_socket || (m_subscriptions.is_empty() && m_pending.is_empty()) || !may_connect())
        return;
    auto client = Application::request_server_client();
    if (client.is_error()) {
        schedule_reconnect();
        return;
    }
    auto url = URL::Parser::basic_parse(push_service_url).release_value();
    auto headers = HTTP::HeaderList::create();
    m_socket = client.value()->websocket_connect(url, {}, {}, {}, {}, *headers, 0, {});
    if (!m_socket) {
        schedule_reconnect();
        return;
    }
    m_hello_done = false;
    m_socket->on_open = [this] { did_open(); };
    m_socket->on_message = [this](Requests::WebSocket::Message message) {
        if (message.is_text)
            did_receive(StringView { message.data.bytes() });
    };
    m_socket->on_close = [this](u16, ByteString, bool) {
        m_socket = nullptr;
        m_hello_done = false;
        if (m_ping_timer)
            m_ping_timer->stop();
        schedule_reconnect();
    };
    m_socket->on_error = [this](auto) {
        if (m_socket)
            m_socket->close();
    };
}

void PushService::disconnect()
{
    if (m_reconnect_timer)
        m_reconnect_timer->stop();
    if (m_ping_timer)
        m_ping_timer->stop();
    if (auto socket = move(m_socket)) {
        socket->on_close = nullptr;
        socket->on_message = nullptr;
        socket->on_open = nullptr;
        socket->on_error = nullptr;
        socket->close(1000);
    }
    m_hello_done = false;
}

void PushService::schedule_reconnect()
{
    if (m_subscriptions.is_empty() && m_pending.is_empty()) {
        fail_pending("Der Push-Dienst ist nicht erreichbar."sv);
        return;
    }
    if (!m_reconnect_timer)
        m_reconnect_timer = Core::Timer::create_single_shot(AK::Duration::zero(), [this] { connect_if_needed(); });
    // NB: Each failed attempt waits longer, up to ten minutes, so an unreachable service is not hammered.
    auto delay = min<i64>(5'000ll << min<u32>(m_reconnect_attempts, 7), 600'000);
    ++m_reconnect_attempts;
    m_reconnect_timer->restart(AK::Duration::from_milliseconds(delay));
    // NB: A website waiting to subscribe gets an answer rather than waiting for the service to come back.
    if (m_reconnect_attempts > 2)
        fail_pending("Der Push-Dienst ist nicht erreichbar."sv);
}

void PushService::fail_pending(StringView reason)
{
    auto pending = move(m_pending);
    for (auto& [channel_id, subscription] : pending)
        subscription.callback(Error::from_string_view(reason));
}

void PushService::send_json(ByteString const& json)
{
    if (m_socket && m_hello_done) {
        m_socket->send(json);
        return;
    }
    m_queued_messages.append(json);
    connect_if_needed();
}

void PushService::did_open()
{
    JsonArray channel_ids;
    for (auto const& subscription : m_subscriptions)
        channel_ids.must_append(subscription.channel_id);
    JsonObject hello;
    hello.set("messageType"sv, "hello"sv);
    hello.set("use_webpush"sv, true);
    if (!m_uaid.is_empty())
        hello.set("uaid"sv, m_uaid);
    hello.set("channelIDs"sv, move(channel_ids));
    m_socket->send(hello.serialized().to_byte_string());
}

Optional<ByteString> PushService::message_type_of(StringView json)
{
    auto parsed = JsonValue::from_string(json);
    if (parsed.is_error() || !parsed.value().is_object())
        return {};
    auto type = parsed.value().as_object().get_string("messageType"sv);
    if (!type.has_value())
        return {};
    return type->to_byte_string();
}

void PushService::did_receive(StringView text)
{
    auto parsed = JsonValue::from_string(text);
    if (parsed.is_error() || !parsed.value().is_object())
        return;
    auto const& message = parsed.value().as_object();
    auto type = message.get_string("messageType"sv);
    if (!type.has_value())
        return;

    if (*type == "hello"sv) {
        auto uaid = message.get_string("uaid"sv).value_or({});
        // NB: The service knows this browser by another identity than before, so it lost the subscriptions.
        if (!m_uaid.is_empty() && uaid != m_uaid)
            m_subscriptions.clear();
        m_uaid = uaid;
        (void)save();
        m_hello_done = true;
        m_reconnect_attempts = 0;
        if (!m_ping_timer)
            m_ping_timer = Core::Timer::create_repeating(ping_interval, [this] {
                if (m_socket && m_hello_done)
                    m_socket->send("{}"sv);
            });
        m_ping_timer->start();
        for (auto& queued : exchange(m_queued_messages, {}))
            m_socket->send(queued);
        return;
    }

    if (*type == "register"sv) {
        auto channel_id = message.get_string("channelID"sv);
        if (!channel_id.has_value())
            return;
        auto pending = m_pending.take(*channel_id);
        if (!pending.has_value())
            return;
        auto endpoint = URL::Parser::basic_parse(message.get_string("pushEndpoint"sv).value_or({}));
        if (message.get_integer<i64>("status"sv) != 200 || !endpoint.has_value() || endpoint->scheme() != "https"sv) {
            pending->callback(Error::from_string_literal("Der Push-Dienst hat das Abo abgelehnt."));
            return;
        }
        PushSubscriptionRecord record {
            .scope = pending->scope,
            .channel_id = *channel_id,
            .endpoint = endpoint.release_value(),
            .application_server_key = move(pending->application_server_key),
            .keys = move(pending->keys),
            .created_at = UnixDateTime::now(),
        };
        m_subscriptions.remove_all_matching([&](auto const& existing) { return existing.scope == record.scope; });
        m_subscriptions.append(record);
        if (auto saved = save(); saved.is_error())
            warnln("Unable to keep the push subscriptions: {}", saved.error());
        pending->callback(move(record));
        return;
    }

    if (*type == "notification"sv) {
        auto channel_id = message.get_string("channelID"sv);
        auto version = message.get_string("version"sv);
        if (!channel_id.has_value() || !version.has_value())
            return;
        // https://github.com/mozilla-services/autopush-rs: every notification is acknowledged, or it comes again.
        JsonObject update;
        update.set("channelID"sv, *channel_id);
        update.set("version"sv, *version);
        update.set("code"sv, 100);
        JsonArray updates;
        updates.must_append(move(update));
        JsonObject ack;
        ack.set("messageType"sv, "ack"sv);
        ack.set("updates"sv, move(updates));
        m_socket->send(ack.serialized().to_byte_string());

        auto subscription = m_subscriptions.find_if([&](auto const& candidate) { return candidate.channel_id == *channel_id; });
        if (subscription == m_subscriptions.end() || !on_message)
            return;
        auto now = UnixDateTime::now();
        auto& recent = m_recent_messages.ensure(*channel_id);
        recent.remove_all_matching([&](auto const& time) { return now - time > AK::Duration::from_seconds(3600); });
        if (recent.size() >= maximum_messages_per_hour)
            return;
        recent.append(now);
        Optional<ByteBuffer> plaintext;
        if (auto data = from_base64url(message.get_string("data"sv)); data.has_value()) {
            auto decrypted = decrypt_web_push_message(*data, subscription->keys);
            // NB: A message that does not decrypt is dropped, as the website sent it to the wrong keys.
            if (decrypted.is_error())
                return;
            plaintext = decrypted.release_value();
        }
        on_message(*subscription, move(plaintext));
        return;
    }
}

void PushService::subscribe(URL::URL const& scope, ByteBuffer application_server_key, SubscribeCallback callback)
{
    if (auto existing = subscription_for(scope); existing.has_value()) {
        // https://w3c.github.io/push-api/#dom-pushmanager-subscribe: an existing subscription with another key fails.
        if (existing->application_server_key != application_server_key) {
            callback(Error::from_string_literal("Die Website hat schon ein Abo mit einem anderen Schlüssel."));
            return;
        }
        callback(PushSubscriptionRecord { *existing });
        return;
    }
    if (!may_connect()) {
        callback(Error::from_string_literal("Push-Nachrichten oder automatische Verbindungen sind in den Einstellungen ausgeschaltet."));
        return;
    }
    if (m_subscriptions.size() >= maximum_subscriptions) {
        callback(Error::from_string_literal("Es gibt schon zu viele Push-Abos."));
        return;
    }
    auto keys = WebPushKeys::generate();
    if (keys.is_error()) {
        callback(keys.release_error());
        return;
    }
    auto channel_id = generate_random_uuid();
    JsonObject request;
    request.set("messageType"sv, "register"sv);
    request.set("channelID"sv, channel_id);
    if (!application_server_key.is_empty())
        request.set("key"sv, to_base64url(application_server_key));
    m_pending.set(channel_id, { scope, move(application_server_key), keys.release_value(), move(callback) });
    send_json(request.serialized().to_byte_string());
}

void PushService::unsubscribe(URL::URL const& scope)
{
    auto subscription = m_subscriptions.find_if([&](auto const& candidate) { return candidate.scope == scope; });
    if (subscription == m_subscriptions.end())
        return;
    JsonObject request;
    request.set("messageType"sv, "unregister"sv);
    request.set("channelID"sv, subscription->channel_id);
    auto json = request.serialized().to_byte_string();
    m_recent_messages.remove(subscription->channel_id);
    m_subscriptions.remove_all_matching([&](auto const& candidate) { return candidate.scope == scope; });
    (void)save();
    if (m_socket && m_hello_done)
        m_socket->send(json);
    if (m_subscriptions.is_empty() && m_pending.is_empty())
        disconnect();
}

}
