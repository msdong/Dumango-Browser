/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/ByteBuffer.h>
#include <AK/Function.h>
#include <AK/HashMap.h>
#include <AK/OwnPtr.h>
#include <AK/String.h>
#include <AK/Time.h>
#include <AK/Vector.h>
#include <LibCore/Forward.h>
#include <LibRequests/Forward.h>
#include <LibURL/URL.h>
#include <LibWebView/Forward.h>
#include <LibWebView/ProfileKey.h>
#include <LibWebView/WebPush.h>

namespace WebView {

// A website's push subscription: the scope of its service worker registration, the address the website sends its
// messages to, and the keys they are encrypted with.
struct WEBVIEW_API PushSubscriptionRecord {
    URL::URL scope;
    String channel_id;
    URL::URL endpoint;
    ByteBuffer application_server_key;
    WebPushKeys keys;
    UnixDateTime created_at;
};

// https://w3c.github.io/push-api/
// The connection to the push service, Mozilla's, which delivers the websites' messages. The browser connects only
// while there are subscriptions, and only when it may make automatic connections. The subscriptions' keys are kept
// sealed in the profile.
class WEBVIEW_API PushService {
    AK_MAKE_NONCOPYABLE(PushService);
    AK_MAKE_NONMOVABLE(PushService);

public:
    AK_ALLOC_WITH_KMALLOC;

    static constexpr size_t maximum_subscriptions = 100;
    // A website gets at most this many messages an hour; more are acknowledged and dropped, so a site cannot keep the
    // browser busy running its worker.
    static constexpr size_t maximum_messages_per_hour = 120;

    enum class MayReachService : u8 {
        No,
        Yes,
    };
    static NonnullOwnPtr<PushService> create(ByteString directory, ProfileKey::UseSystemKeystore, MayReachService);
    ~PushService();

    Optional<PushSubscriptionRecord const&> subscription_for(URL::URL const& scope) const;
    Vector<PushSubscriptionRecord> const& subscriptions() const { return m_subscriptions; }

    using SubscribeCallback = Function<void(ErrorOr<PushSubscriptionRecord>)>;
    void subscribe(URL::URL const& scope, ByteBuffer application_server_key, SubscribeCallback);
    void unsubscribe(URL::URL const& scope);

    // A message arrived for the subscription, decrypted, or with no data.
    Function<void(PushSubscriptionRecord const&, Optional<ByteBuffer>)> on_message;

    // The browser may connect again, or may no longer, as the setting for automatic connections changed.
    void connections_allowed_changed();

    // NB: The protocol's messages, apart for tests.
    static Optional<ByteString> message_type_of(StringView json);

private:
    PushService(ByteString directory, ProfileKey, MayReachService);
    void load();
    ErrorOr<void> save() const;

    bool may_connect() const;
    void connect_if_needed();
    void disconnect();
    void did_open();
    void did_receive(StringView);
    void send_json(ByteString const&);
    void schedule_reconnect();
    void fail_pending(StringView reason);

    MayReachService m_may_reach_service { MayReachService::Yes };
    ByteString m_directory;
    ProfileKey m_key;
    Vector<PushSubscriptionRecord> m_subscriptions;
    String m_uaid;

    RefPtr<Requests::WebSocket> m_socket;
    bool m_hello_done { false };
    struct PendingSubscription {
        URL::URL scope;
        ByteBuffer application_server_key;
        WebPushKeys keys;
        SubscribeCallback callback;
    };
    HashMap<String, PendingSubscription> m_pending;
    HashMap<String, Vector<UnixDateTime>> m_recent_messages;
    Vector<ByteString> m_queued_messages;
    RefPtr<Core::Timer> m_ping_timer;
    RefPtr<Core::Timer> m_reconnect_timer;
    u32 m_reconnect_attempts { 0 };
};

}
