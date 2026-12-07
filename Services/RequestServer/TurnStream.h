/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/ByteBuffer.h>
#include <AK/ByteString.h>
#include <AK/Function.h>
#include <AK/RefCounted.h>
#include <AK/Vector.h>
#include <LibCore/Forward.h>
#include <LibDNS/Resolver.h>
#include <RequestServer/IsPrivate.h>

typedef void CURL;
typedef void CURLM;
struct curl_slist;

namespace RequestServer {

class AIACollector;

// The TCP or TLS connection to a TURN server that a WebRTC helper relays its candidates through (RFC 8656, section
// 3.1), for networks that let no UDP through to the server. The connection carries STUN messages and ChannelData
// messages back to back; this class sends and receives them one at a time, so the helper can treat them as the
// datagrams they are over UDP, and it carries nothing else.
class TurnStream final : public RefCounted<TurnStream> {
public:
    static NonnullRefPtr<TurnStream> create(CURLM*, IsPrivate);
    ~TurnStream();

    void connect(ByteString const& host, u16 port, bool tls, DNS::LookupResult const&);

    // Sends one STUN or ChannelData message, as it would go out over UDP. Returns false for anything else, or when
    // the connection failed.
    bool send_message(ReadonlyBytes);

    // Called once curl has finished connecting, or has failed to.
    void did_finish_connecting(bool succeeded);

    void close();

    Function<void()> on_connected;
    Function<void(ByteBuffer)> on_message;
    Function<void()> on_closed;

private:
    TurnStream(CURLM*, IsPrivate);

    void read_from_socket();
    bool flush_pending_writes();
    void fail();

    CURLM* m_multi_handle { nullptr };
    CURL* m_easy_handle { nullptr };
    NonnullRefPtr<AIACollector> m_aia_collector;
    curl_slist* m_resolve_list { nullptr };
    RefPtr<Core::Notifier> m_read_notifier;
    RefPtr<Core::Notifier> m_write_notifier;
    RefPtr<Core::Notifier> m_error_notifier;
    ByteBuffer m_read_buffer;
    ByteBuffer m_pending_writes;
    size_t m_pending_writes_offset { 0 };
    bool m_closed { false };
};

constexpr inline uintptr_t turn_stream_private_tag = 0x4;

}
