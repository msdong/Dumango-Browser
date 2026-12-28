/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/ConditionVariable.h>
#include <AK/Error.h>
#include <AK/Function.h>
#include <AK/HashMap.h>
#include <AK/Mutex.h>
#include <AK/NonnullOwnPtr.h>
#include <AK/NonnullRefPtr.h>
#include <AK/RefPtr.h>
#include <AK/Vector.h>
#include <LibDatabase/Forward.h>
#include <LibThreading/Forward.h>

namespace Database {

// Writes to a database on a thread of its own, over a connection of its own, in the order the writes were asked for.
// Writing waits for the disk, which can take many seconds while other programs keep it busy.
class BackgroundWriter {
    AK_MAKE_NONCOPYABLE(BackgroundWriter);
    AK_MAKE_NONMOVABLE(BackgroundWriter);

public:
    AK_ALLOC_WITH_KMALLOC;

    // May run more than once, as the writes of a transaction that failed are tried again one by one.
    using Write = Function<ErrorOr<void>(Database&, StatementID)>;

    // The callback runs on the writing thread with the number of the last write that is done.
    static ErrorOr<NonnullOwnPtr<BackgroundWriter>> create(NonnullRefPtr<Database> connection, Function<void(u64)> on_finished);

    // Finishes every write asked for.
    ~BackgroundWriter();

    // The SQL has to outlive the writer. Returns the number of the write, which counts up from one.
    u64 enqueue(char const* sql, size_t size, Write);

    void wait_until_idle();

    // Whether any writer of this process has something left to write. May be called on any thread.
    static bool any_is_busy();

private:
    struct Job {
        char const* sql { nullptr };
        size_t size { 0 };
        Write write;
    };

    BackgroundWriter(NonnullRefPtr<Database> connection, Function<void(u64)> on_finished);

    intptr_t thread_main();
    void write_batch(Vector<Job>&);
    ErrorOr<void> write_job(Job&);
    bool is_stopping();

    // Only the writing thread touches these once it runs.
    RefPtr<Database> m_connection;
    // By the address of their SQL.
    HashMap<void const*, StatementID> m_statements;
    Function<void(u64)> m_on_finished;

    Mutex m_mutex;
    ConditionVariable m_has_work { m_mutex };
    ConditionVariable m_made_progress { m_mutex };
    Vector<Job> m_jobs;
    // Of the jobs that wait and of those being written.
    size_t m_unwritten_size { 0 };
    u64 m_last_enqueued { 0 };
    u64 m_last_finished { 0 };
    bool m_stopping { false };
    RefPtr<Threading::Thread> m_thread;
};

}
