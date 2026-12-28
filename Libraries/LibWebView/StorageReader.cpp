/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <LibCore/EventLoop.h>
#include <LibDatabase/Database.h>
#include <LibThreading/Thread.h>
#include <LibWebView/StorageReader.h>

namespace WebView {

static constexpr size_t MAXIMUM_LENGTH_OF_ANSWER = 2 * MiB;
static constexpr size_t MAXIMUM_ITEMS_OF_ANSWER = 256;
static constexpr i32 BUSY_TIMEOUT_IN_MILLISECONDS = 5000;

StorageReader::Values StorageReader::read_what_fits(ReadonlySpan<Utf16String> keys, Function<Optional<Utf16String>(Utf16String const&)> const& read_item)
{
    Values values;
    size_t length = 0;
    for (auto const& key : keys.trim(MAXIMUM_ITEMS_OF_ANSWER)) {
        auto value = read_item(key);
        if (value.has_value())
            length += value->length_in_code_units();
        values.append(move(value));
        if (length >= MAXIMUM_LENGTH_OF_ANSWER)
            break;
    }
    return values;
}

StorageReader::StorageReader(LexicalPath database_path)
    : m_database_path(move(database_path))
    , m_thread(Threading::Thread::construct("Storage reader"sv, [this] { return thread_main(); }))
{
    m_thread->start();
}

StorageReader::~StorageReader()
{
    {
        MutexLocker locker(m_mutex);
        m_stopping = true;
        m_condition.signal();
    }
    [[maybe_unused]] auto result = m_thread->join();
}

void StorageReader::read(Web::StorageAPI::StorageEndpointType storage_endpoint, String const& storage_key, Vector<Utf16String> keys, Unwritten unwritten, Prepare prepare)
{
    Job job { storage_endpoint, storage_key, move(keys), move(unwritten), move(prepare), Core::EventLoop::current_weak() };
    MutexLocker locker(m_mutex);
    m_jobs.enqueue(move(job));
    m_condition.signal();
}

intptr_t StorageReader::thread_main()
{
    RefPtr<Database::Database> database;
    Database::StatementID get_item { 0 };

    auto open = [&] -> ErrorOr<void> {
        auto opened = TRY(Database::Database::create(m_database_path.dirname(), m_database_path.title()));
        TRY(opened->set_busy_timeout(BUSY_TIMEOUT_IN_MILLISECONDS));
        get_item = TRY(opened->prepare_statement("SELECT bottle_value FROM WebStorage WHERE storage_endpoint = ? AND storage_key = ? AND bottle_key = ?;"sv));
        database = move(opened);
        return {};
    };

    while (true) {
        Optional<Job> job;
        {
            MutexLocker locker(m_mutex);
            m_condition.wait_while([&] { return !m_stopping && m_jobs.is_empty(); });
            if (m_stopping)
                return 0;
            job = m_jobs.dequeue();
        }

        if (!database) {
            if (auto result = open(); result.is_error())
                warnln("Unable to open the web storage for reading: {}", result.error());
        }

        Optional<StorageReader::Values> values;
        if (database) {
            bool failed = false;
            values = read_what_fits(job->keys, [&](Utf16String const& key) -> Optional<Utf16String> {
                if (auto unwritten = job->unwritten.find(key); unwritten != job->unwritten.end())
                    return unwritten->value;
                Optional<Utf16String> value;
                auto result = database->try_execute_statement(
                    get_item,
                    [&](auto statement_id) -> ErrorOr<void> {
                        value = database->result_column<Utf16String>(statement_id, 0);
                        return {};
                    },
                    to_underlying(job->storage_endpoint), job->storage_key, key);
                if (result.is_error()) {
                    warnln("Unable to read from the web storage: {}", result.error());
                    failed = true;
                }
                return value;
            });
            if (failed)
                values = {};
        }

        auto finish = job->prepare(move(values));
        auto event_loop = job->event_loop->take();
        if (event_loop.is_alive())
            event_loop->deferred_invoke(move(finish));
    }
}

}
