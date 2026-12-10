/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/Atomic.h>
#include <AK/ByteBuffer.h>
#include <AK/Mutex.h>
#include <AK/Optional.h>
#include <AK/Vector.h>
#include <LibGC/Forward.h>
#include <LibWeb/Export.h>
#include <LibWeb/Fetch/Engine/FetchByteChannel.h>

namespace Web::ServiceWorker {

// Carries the body of a response a service worker answered a fetch event with to the client's thread while the
// worker still reads it, so that the client gets the response's status and headers at once and its bytes as they
// come, as for a streamed response from the network (server-sent events, long polling, large downloads).
// https://w3c.github.io/ServiceWorker/#fetch-event-respondwith
//
// The worker's thread pushes the bytes it reads and ends the body; the client's thread grants credit as the page
// reads, and may cancel. Bytes wait here until the channel has credit for them.
class WEB_API ServiceWorkerBodyPipe final : public Fetch::Engine::FetchByteChannelProducerSink {
public:
    GC_HOLDS_NO_CELL_EDGES;

    // The channel the client's response body reads from; its producer is the returned pipe.
    static NonnullRefPtr<ServiceWorkerBodyPipe> create();
    virtual ~ServiceWorkerBodyPipe() override;

    // Null once the body ended or was cancelled.
    RefPtr<Fetch::Engine::FetchByteChannel> channel() const;

    // Client's thread: the response the body belongs to is not used.
    void cancel();

    // Worker's thread.
    void push(ByteBuffer);
    void finish();
    void fail(StringView message);
    bool is_cancelled() const { return m_cancelled.load(); }

    // FetchByteChannelProducerSink, from either thread.
    virtual void grant_credit(u64 byte_count) override;
    virtual void consumer_cancelled() override;

private:
    ServiceWorkerBodyPipe() = default;

    void flush();

    mutable Mutex m_mutex;
    RefPtr<Fetch::Engine::FetchByteChannel> m_channel;
    Vector<ByteBuffer> m_pending;
    size_t m_front_offset { 0 };
    u64 m_credit { 0 };
    enum class Ending : u8 {
        None,
        Closed,
        Errored,
    };
    Ending m_ending { Ending::None };
    ByteBuffer m_error_message;
    bool m_flushing { false };
    bool m_flush_again { false };
    Atomic<bool> m_cancelled { false };
};

}
