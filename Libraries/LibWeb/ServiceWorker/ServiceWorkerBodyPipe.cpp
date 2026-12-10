/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <LibWeb/ServiceWorker/ServiceWorkerBodyPipe.h>

namespace Web::ServiceWorker {

// As much as the network keeps buffered for a response body before the page reads it.
static constexpr u64 body_pipe_low_watermark = 64 * KiB;
static constexpr u64 body_pipe_high_watermark = 1 * MiB;

NonnullRefPtr<ServiceWorkerBodyPipe> ServiceWorkerBodyPipe::create()
{
    auto pipe = adopt_ref(*new ServiceWorkerBodyPipe);
    auto channel = Fetch::Engine::FetchByteChannel::create({ .low = body_pipe_low_watermark, .high = body_pipe_high_watermark }, pipe);
    MutexLocker locker { pipe->m_mutex };
    pipe->m_credit = channel->initial_credit();
    pipe->m_channel = move(channel);
    return pipe;
}

ServiceWorkerBodyPipe::~ServiceWorkerBodyPipe() = default;

RefPtr<Fetch::Engine::FetchByteChannel> ServiceWorkerBodyPipe::channel() const
{
    MutexLocker locker { m_mutex };
    return m_channel;
}

void ServiceWorkerBodyPipe::cancel()
{
    if (auto channel = this->channel())
        (void)channel->cancel();
    consumer_cancelled();
}

void ServiceWorkerBodyPipe::push(ByteBuffer bytes)
{
    if (bytes.is_empty())
        return;
    {
        MutexLocker locker { m_mutex };
        if (m_ending != Ending::None || m_cancelled.load())
            return;
        m_pending.append(move(bytes));
    }
    flush();
}

void ServiceWorkerBodyPipe::finish()
{
    {
        MutexLocker locker { m_mutex };
        if (m_ending != Ending::None)
            return;
        m_ending = Ending::Closed;
    }
    flush();
}

void ServiceWorkerBodyPipe::fail(StringView message)
{
    {
        MutexLocker locker { m_mutex };
        if (m_ending != Ending::None)
            return;
        m_ending = Ending::Errored;
        // NB: A body that fails ends at once; bytes not yet read are dropped, as for a network error.
        m_pending.clear();
        m_front_offset = 0;
        m_error_message = MUST(ByteBuffer::copy(message.bytes()));
    }
    flush();
}

void ServiceWorkerBodyPipe::grant_credit(u64 byte_count)
{
    {
        MutexLocker locker { m_mutex };
        m_credit += byte_count;
    }
    flush();
}

void ServiceWorkerBodyPipe::consumer_cancelled()
{
    m_cancelled.store(true);
    NonnullRefPtr protect = *this;
    RefPtr<Fetch::Engine::FetchByteChannel> channel;
    {
        MutexLocker locker { m_mutex };
        m_pending.clear();
        m_front_offset = 0;
        // NB: The channel holds this pipe as its producer; letting go of it breaks the cycle.
        channel = move(m_channel);
    }
}

// Writes what the channel has credit for, in order, outside the lock: a write may wake the client, which may grant
// credit at once. Whoever flushes while another thread does leaves the work to it.
void ServiceWorkerBodyPipe::flush()
{
    NonnullRefPtr protect = *this;
    RefPtr<Fetch::Engine::FetchByteChannel> channel;
    MutexLocker locker { m_mutex };
    if (m_flushing) {
        m_flush_again = true;
        return;
    }
    m_flushing = true;

    for (;;) {
        m_flush_again = false;
        channel = m_channel;
        if (!channel) {
            m_pending.clear();
            break;
        }

        Vector<ByteBuffer> batch;
        while (!m_pending.is_empty() && m_credit > 0) {
            auto& front = m_pending.first();
            auto available = front.size() - m_front_offset;
            auto size = min<u64>(available, m_credit);
            batch.append(MUST(ByteBuffer::copy(front.bytes().slice(m_front_offset, size))));
            m_credit -= size;
            m_front_offset += size;
            if (m_front_offset == front.size()) {
                m_pending.take_first();
                m_front_offset = 0;
            }
        }
        auto ending = m_pending.is_empty() ? m_ending : Ending::None;
        auto error_message = ending == Ending::Errored ? move(m_error_message) : ByteBuffer {};
        if (ending != Ending::None)
            m_channel = nullptr;

        locker.unlock();
        for (auto& bytes : batch)
            (void)channel->write_copy(bytes);
        if (ending == Ending::Closed)
            (void)channel->close();
        else if (ending == Ending::Errored)
            (void)channel->error({ .message = move(error_message) });
        locker.lock();

        if (!m_flush_again)
            break;
    }
    m_flushing = false;
    // NB: The locker unlocks before the channel and this pipe may go.
}

}
