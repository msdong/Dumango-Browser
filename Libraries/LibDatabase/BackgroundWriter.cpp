/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/Atomic.h>
#include <LibDatabase/BackgroundWriter.h>
#include <LibDatabase/Database.h>
#include <LibThreading/Thread.h>

namespace Database {

static constexpr i32 BUSY_TIMEOUT_IN_MILLISECONDS = 5000;
static constexpr size_t ATTEMPTS_WHILE_STOPPING = Database::PREVIOUS_WRITER_TIMEOUT_IN_MILLISECONDS / BUSY_TIMEOUT_IN_MILLISECONDS;

// NB: What waits for the disk is kept in memory, so whoever writes more than this has to wait after all.
static constexpr size_t MAXIMUM_UNWRITTEN_SIZE = 256 * MiB;

static Atomic<u64> s_unwritten_changes { 0 };

bool BackgroundWriter::any_is_busy()
{
    return s_unwritten_changes.load() > 0;
}

ErrorOr<NonnullOwnPtr<BackgroundWriter>> BackgroundWriter::create(NonnullRefPtr<Database> connection, Function<void(u64)> on_finished)
{
    TRY(connection->set_busy_timeout(BUSY_TIMEOUT_IN_MILLISECONDS));
    auto writer = adopt_own(*new BackgroundWriter(move(connection), move(on_finished)));
    auto thread = TRY(Threading::Thread::try_create("Database writer"sv, [writer = writer.ptr()] { return writer->thread_main(); }));
    TRY(thread->try_start());
    writer->m_thread = move(thread);
    return writer;
}

BackgroundWriter::BackgroundWriter(NonnullRefPtr<Database> connection, Function<void(u64)> on_finished)
    : m_connection(move(connection))
    , m_on_finished(move(on_finished))
{
}

BackgroundWriter::~BackgroundWriter()
{
    if (!m_thread)
        return;
    {
        MutexLocker locker(m_mutex);
        m_stopping = true;
        m_has_work.signal();
    }
    [[maybe_unused]] auto result = m_thread->join();
}

u64 BackgroundWriter::enqueue(char const* sql, size_t size, Write write)
{
    MutexLocker locker(m_mutex);
    m_made_progress.wait_while([&] { return m_unwritten_size > MAXIMUM_UNWRITTEN_SIZE; });
    m_jobs.append({ sql, size, move(write) });
    m_unwritten_size += size;
    ++s_unwritten_changes;
    m_has_work.signal();
    return ++m_last_enqueued;
}

void BackgroundWriter::wait_until_idle()
{
    MutexLocker locker(m_mutex);
    m_made_progress.wait_while([&] { return m_last_finished != m_last_enqueued; });
}

bool BackgroundWriter::is_stopping()
{
    MutexLocker locker(m_mutex);
    return m_stopping;
}

intptr_t BackgroundWriter::thread_main()
{
    while (true) {
        Vector<Job> batch;
        {
            MutexLocker locker(m_mutex);
            m_has_work.wait_while([&] { return !m_stopping && m_jobs.is_empty(); });
            if (m_jobs.is_empty())
                break;
            batch = move(m_jobs);
        }

        write_batch(batch);

        size_t written_size = 0;
        for (auto const& job : batch)
            written_size += job.size;
        auto count = batch.size();
        // The values go before anyone hears that they are written, as they may take up much memory.
        batch.clear();

        u64 last_finished = 0;
        {
            MutexLocker locker(m_mutex);
            m_unwritten_size -= written_size;
            m_last_finished += count;
            last_finished = m_last_finished;
            m_made_progress.broadcast();
            s_unwritten_changes -= count;
        }
        if (m_on_finished)
            m_on_finished(last_finished);
    }

    m_connection = nullptr;
    return 0;
}

ErrorOr<void> BackgroundWriter::write_job(Job& job)
{
    if (auto statement = m_statements.get(job.sql); statement.has_value())
        return job.write(*m_connection, *statement);
    auto statement = TRY(m_connection->prepare_statement({ job.sql, __builtin_strlen(job.sql) }));
    m_statements.set(job.sql, statement);
    return job.write(*m_connection, statement);
}

void BackgroundWriter::write_batch(Vector<Job>& batch)
{
    // NB: One transaction for everything that waits, so that a slow disk is asked less often the slower it gets.
    for (size_t attempt = 1;; ++attempt) {
        auto result = m_connection->transaction([&] -> ErrorOr<void> {
            for (auto& job : batch)
                TRY(write_job(job));
            return {};
        });
        if (!result.is_error())
            return;

        // NB: Another process may hold the database for longer than the timeout. The writes wait for it, though not
        //     without end once the browser closes.
        if (!m_connection->last_error_was_busy() || (attempt >= ATTEMPTS_WHILE_STOPPING && is_stopping())) {
            warnln("Unable to write {} changes to the database at once: {}", batch.size(), result.error());
            break;
        }
    }

    for (auto& job : batch) {
        if (auto result = write_job(job); result.is_error()) {
            warnln("Unable to write a change to the database, which is lost: {}", result.error());
            if (m_connection->last_error_was_busy())
                return;
        }
    }
}

}
