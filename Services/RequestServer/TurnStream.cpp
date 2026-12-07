/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <LibCore/Notifier.h>
#include <RequestServer/AIA.h>
#include <RequestServer/CURL.h>
#include <RequestServer/Resolver.h>
#include <RequestServer/TurnStream.h>

namespace RequestServer {

static constexpr long s_connect_timeout_seconds = 30L;

// A STUN message has a 20 byte header and at most 65535 bytes of attributes; a ChannelData message a 4 byte header,
// at most 65535 bytes of data and, over TCP, padding to a multiple of four bytes.
static constexpr size_t s_stun_header_size = 20;
static constexpr size_t s_channel_data_header_size = 4;
static constexpr u32 s_stun_magic_cookie = 0x2112A442;
// Bounds what an unread or unsent backlog may hold before the connection is given up.
static constexpr size_t s_max_buffered_bytes = 1 * MiB;

static size_t padded_to_four(size_t size)
{
    return (size + 3) & ~static_cast<size_t>(3);
}

enum class MessageKind {
    Stun,
    ChannelData,
};

// RFC 8489, section 5 and RFC 8656, section 12.4: the two most significant bits of a STUN message are zero, channel
// numbers are 0x4000 through 0x4FFF.
static Optional<MessageKind> kind_of_message(ReadonlyBytes bytes)
{
    if (bytes.is_empty())
        return {};
    if ((bytes[0] & 0xC0) == 0x00)
        return MessageKind::Stun;
    if ((bytes[0] & 0xF0) == 0x40)
        return MessageKind::ChannelData;
    return {};
}

static u16 read_u16(ReadonlyBytes bytes, size_t offset)
{
    return static_cast<u16>((bytes[offset] << 8) | bytes[offset + 1]);
}

NonnullRefPtr<TurnStream> TurnStream::create(CURLM* multi_handle, IsPrivate is_private)
{
    return adopt_ref(*new TurnStream(multi_handle, is_private));
}

TurnStream::TurnStream(CURLM* multi_handle, IsPrivate is_private)
    : m_multi_handle(multi_handle)
    , m_aia_collector(make_ref_counted<AIACollector>(is_private))
{
}

TurnStream::~TurnStream()
{
    on_connected = nullptr;
    on_message = nullptr;
    on_closed = nullptr;
    close();
}

void TurnStream::connect(ByteString const& host, u16 port, bool tls, DNS::LookupResult const& dns_result)
{
    VERIFY(!m_easy_handle);

    m_easy_handle = curl_easy_init();
    if (!m_easy_handle) {
        fail();
        return;
    }

    auto set_option = [this](auto option, auto value) {
        auto result = curl_easy_setopt(m_easy_handle, option, value);
        if (result != CURLE_OK)
            dbgln("TurnStream::connect: Failed to set curl option {}: {}", to_underlying(option), curl_easy_strerror(result));
        return result == CURLE_OK;
    };

    set_option(CURLOPT_PRIVATE, reinterpret_cast<uintptr_t>(this) | turn_stream_private_tag);
    // Only connect, and for TURN over TLS shake hands; the TURN messages are ours to send.
    set_option(CURLOPT_CONNECT_ONLY, 1L);
    auto url = ByteString::formatted("{}://{}:{}/", tls ? "https"sv : "http"sv, host, port);
    set_option(CURLOPT_URL, url.characters());
    set_option(CURLOPT_PROTOCOLS_STR, tls ? "https" : "http");
    set_option(CURLOPT_CONNECTTIMEOUT, s_connect_timeout_seconds);
    // A TURN server speaks no HTTP, so it is offered none.
    set_option(CURLOPT_SSL_ENABLE_ALPN, 0L);
    // The helper gets no network while a proxy is configured, so these connections never go through one.
    set_option(CURLOPT_PROXY, "");
    set_option(CURLOPT_NOSIGNAL, 1L);

    if (tls) {
        if (auto const& path = default_certificate_path(); !path.is_empty())
            set_option(CURLOPT_CAINFO, path.characters());
        m_aia_collector->host = host;
        m_aia_collector->port = port;
        if (configure_certificate_verification(m_easy_handle, *m_aia_collector) != CURLE_OK) {
            fail();
            return;
        }
    }

    // The connection goes to the addresses looked up with the browser's DNS settings.
    m_resolve_list = curl_slist_append(nullptr, build_curl_resolve_list(dns_result, host, port).characters());
    if (m_resolve_list)
        set_option(CURLOPT_RESOLVE, m_resolve_list);

    if (curl_multi_add_handle(m_multi_handle, m_easy_handle) != CURLM_OK)
        fail();
}

void TurnStream::did_finish_connecting(bool succeeded)
{
    if (m_closed)
        return;

    curl_socket_t socket_fd = CURL_SOCKET_BAD;
    if (!succeeded || curl_easy_getinfo(m_easy_handle, CURLINFO_ACTIVESOCKET, &socket_fd) != CURLE_OK || socket_fd == CURL_SOCKET_BAD) {
        fail();
        return;
    }

    m_read_notifier = Core::Notifier::construct(socket_fd, Core::Notifier::Type::Read);
    m_read_notifier->on_activation = [this] { read_from_socket(); };
    m_write_notifier = Core::Notifier::construct(socket_fd, Core::Notifier::Type::Write);
    m_write_notifier->on_activation = [this] {
        if (!flush_pending_writes())
            fail();
    };
    m_write_notifier->set_enabled(false);
    m_error_notifier = Core::Notifier::construct(socket_fd, Core::Notifier::Type::Error | Core::Notifier::Type::HangUp);
    m_error_notifier->on_activation = [this] { fail(); };

    if (on_connected)
        on_connected();

    // Messages queued while connecting go out now.
    if (!flush_pending_writes()) {
        fail();
        return;
    }
    read_from_socket();
}

bool TurnStream::send_message(ReadonlyBytes message)
{
    if (m_closed)
        return false;

    // Only whole STUN and ChannelData messages go out, so the connection can't carry anything but TURN.
    auto kind = kind_of_message(message);
    if (!kind.has_value())
        return false;
    size_t padded_size = 0;
    switch (*kind) {
    case MessageKind::Stun: {
        if (message.size() < s_stun_header_size)
            return false;
        auto attributes_size = read_u16(message, 2);
        auto cookie = (static_cast<u32>(read_u16(message, 4)) << 16) | read_u16(message, 6);
        if (cookie != s_stun_magic_cookie || attributes_size % 4 != 0 || message.size() != s_stun_header_size + attributes_size)
            return false;
        padded_size = message.size();
        break;
    }
    case MessageKind::ChannelData: {
        if (message.size() < s_channel_data_header_size)
            return false;
        auto data_size = read_u16(message, 2);
        auto size = s_channel_data_header_size + data_size;
        // Over UDP the padding may or may not be there; over TCP it has to be.
        if (message.size() != size && message.size() != padded_to_four(size))
            return false;
        padded_size = padded_to_four(size);
        message = message.trim(size);
        break;
    }
    }

    if (m_pending_writes.size() - m_pending_writes_offset + padded_size > s_max_buffered_bytes) {
        fail();
        return false;
    }
    m_pending_writes.append(message);
    for (size_t i = message.size(); i < padded_size; ++i)
        m_pending_writes.append(static_cast<u8>(0));

    // Before the connection is up, messages wait for it.
    if (!m_read_notifier)
        return true;
    if (!flush_pending_writes()) {
        fail();
        return false;
    }
    return true;
}

void TurnStream::read_from_socket()
{
    // curl or the TLS library may hold data back, so read until curl has nothing more.
    for (;;) {
        if (m_closed)
            return;
        u8 buffer[16384];
        size_t received = 0;
        auto result = curl_easy_recv(m_easy_handle, buffer, sizeof(buffer), &received);
        if (result == CURLE_AGAIN)
            break;
        if (result != CURLE_OK || received == 0) {
            fail();
            return;
        }
        if (m_read_buffer.size() + received > s_max_buffered_bytes) {
            fail();
            return;
        }
        m_read_buffer.append(buffer, received);
    }

    size_t offset = 0;
    while (!m_closed) {
        auto available = m_read_buffer.bytes().slice(offset);
        if (available.size() < s_channel_data_header_size)
            break;
        auto kind = kind_of_message(available);
        if (!kind.has_value()) {
            dbgln("TurnStream: The TURN server sent something other than a STUN or ChannelData message");
            fail();
            return;
        }
        size_t message_size = 0;
        size_t consumed_size = 0;
        if (*kind == MessageKind::Stun) {
            if (available.size() < s_stun_header_size)
                break;
            message_size = s_stun_header_size + read_u16(available, 2);
            consumed_size = message_size;
        } else {
            message_size = s_channel_data_header_size + read_u16(available, 2);
            consumed_size = padded_to_four(message_size);
        }
        if (available.size() < consumed_size)
            break;
        auto message = ByteBuffer::copy(available.trim(message_size));
        offset += consumed_size;
        if (message.is_error()) {
            fail();
            return;
        }
        if (on_message)
            on_message(message.release_value());
    }
    if (m_closed)
        return;
    if (offset > 0) {
        auto rest = ByteBuffer::copy(m_read_buffer.bytes().slice(offset));
        if (rest.is_error()) {
            fail();
            return;
        }
        m_read_buffer = rest.release_value();
    }
}

bool TurnStream::flush_pending_writes()
{
    while (m_pending_writes_offset < m_pending_writes.size()) {
        auto pending = m_pending_writes.bytes().slice(m_pending_writes_offset);
        size_t sent = 0;
        auto result = curl_easy_send(m_easy_handle, pending.data(), pending.size(), &sent);
        if (result != CURLE_OK && result != CURLE_AGAIN)
            return false;
        m_pending_writes_offset += sent;
        if (sent > 0)
            continue;
        if (result == CURLE_AGAIN) {
            m_write_notifier->set_enabled(true);
            return true;
        }
        return false;
    }
    m_pending_writes.clear();
    m_pending_writes_offset = 0;
    m_write_notifier->set_enabled(false);
    return true;
}

void TurnStream::fail()
{
    if (m_closed)
        return;
    close();
    if (on_closed)
        on_closed();
}

void TurnStream::close()
{
    m_closed = true;
    if (m_read_notifier) {
        m_read_notifier->close();
        m_read_notifier = nullptr;
    }
    if (m_write_notifier) {
        m_write_notifier->close();
        m_write_notifier = nullptr;
    }
    if (m_error_notifier) {
        m_error_notifier->close();
        m_error_notifier = nullptr;
    }
    if (m_easy_handle) {
        curl_multi_remove_handle(m_multi_handle, m_easy_handle);
        curl_easy_cleanup(m_easy_handle);
        m_easy_handle = nullptr;
    }
    if (m_resolve_list) {
        curl_slist_free_all(m_resolve_list);
        m_resolve_list = nullptr;
    }
    m_pending_writes.clear();
    m_read_buffer.clear();
}

}
