/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/ByteBuffer.h>
#include <AK/ByteString.h>
#include <AK/NonnullOwnPtr.h>
#include <AK/NonnullRefPtr.h>
#include <AK/kmalloc.h>
#include <LibCore/Socket.h>
#include <LibThreading/Forward.h>

namespace RequestServer {

// DNS over HTTPS (RFC 8484) to the resolver, as a stream of DNS over TCP: each query the resolver writes, with its
// length in front, goes to the server as a POST, and each answer comes back the same way. curl does the HTTP, over
// HTTP/2 where the server offers it, as some only do, on a thread of its own, and checks the server's certificate.
class DNSOverHTTPSSocket final : public Core::Socket {
public:
    AK_ALLOC_WITH_KMALLOC;

    static ErrorOr<NonnullOwnPtr<DNSOverHTTPSSocket>> connect(Core::SocketAddress const&, ByteString host, u16 port, ByteString path, ByteString certificate_path);
    virtual ~DNSOverHTTPSSocket() override;

    virtual ErrorOr<Bytes> read_some(Bytes) override;
    virtual ErrorOr<size_t> write_some(ReadonlyBytes) override;
    virtual bool is_eof() const override;
    virtual bool is_open() const override { return !m_closed; }
    virtual void close() override;
    virtual ErrorOr<size_t> pending_bytes() const override { return m_answers.size(); }
    virtual ErrorOr<bool> can_read_without_blocking(int = 0) const override { return !m_answers.is_empty() || m_closed; }
    virtual ErrorOr<void> set_blocking(bool) override { return {}; }
    virtual ErrorOr<void> set_close_on_exec(bool) override { return {}; }
    virtual void set_notifications_enabled(bool enabled) override { m_notifications_enabled = enabled; }

    struct Worker;

private:
    explicit DNSOverHTTPSSocket(NonnullRefPtr<Worker>);
    void receive_answer(Optional<ByteBuffer>);

    NonnullRefPtr<Worker> m_worker;
    RefPtr<Threading::Thread> m_thread;
    // What the resolver wrote that is not yet a whole query.
    ByteBuffer m_queries;
    // The answers, framed for the resolver.
    ByteBuffer m_answers;
    bool m_closed { false };
    bool m_notifications_enabled { true };
};

}
