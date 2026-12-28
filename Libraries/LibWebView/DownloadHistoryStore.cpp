/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/Array.h>
#include <LibDatabase/Database.h>
#include <LibWebView/DownloadHistoryStore.h>

namespace WebView {

static constexpr u32 DOWNLOAD_HISTORY_SCHEMA_BASELINE_VERSION = 1u;

ErrorOr<Database::MigrationOutcome> DownloadHistoryStore::migrate_schema(Database::Database& database, Database::MigrationMode mode)
{
    auto migrations = to_array<Database::Migration>({
        {
            .version = DOWNLOAD_HISTORY_SCHEMA_BASELINE_VERSION,
            .sql = R"#(
                CREATE TABLE IF NOT EXISTS DownloadHistory (
                    id INTEGER PRIMARY KEY,
                    url TEXT NOT NULL,
                    destination TEXT NOT NULL,
                    status INTEGER NOT NULL,
                    downloaded_size INTEGER NOT NULL,
                    total_size INTEGER NOT NULL,
                    error TEXT NOT NULL,
                    created_time INTEGER NOT NULL
                );
            )#"sv,
        },
    });

    return database.migrate("DownloadHistory"sv, migrations, mode);
}

ErrorOr<NonnullOwnPtr<DownloadHistoryStore>> DownloadHistoryStore::create(Database::Database& database)
{
    Statements statements {};

    statements.upsert = TRY(database.prepare_statement(R"#(
        INSERT INTO DownloadHistory (id, url, destination, status, downloaded_size, total_size, error, created_time)
        VALUES (?, ?, ?, ?, ?, ?, ?, ?)
        ON CONFLICT(id) DO UPDATE SET
            url = excluded.url,
            destination = excluded.destination,
            status = excluded.status,
            downloaded_size = excluded.downloaded_size,
            total_size = excluded.total_size,
            error = excluded.error,
            created_time = excluded.created_time;
    )#"sv));
    statements.remove = TRY(database.prepare_statement("DELETE FROM DownloadHistory WHERE id = ?;"sv));
    statements.list = TRY(database.prepare_statement(R"#(
        SELECT id, url, destination, status, downloaded_size, total_size, error, created_time
        FROM DownloadHistory
        ORDER BY created_time ASC, id ASC;
    )#"sv));
    statements.maximum_id = TRY(database.prepare_statement("SELECT IFNULL(MAX(id), 0) FROM DownloadHistory;"sv));

    return adopt_own(*new DownloadHistoryStore { database, move(statements) });
}

NonnullOwnPtr<DownloadHistoryStore> DownloadHistoryStore::create_disabled()
{
    return adopt_own(*new DownloadHistoryStore {});
}

DownloadHistoryStore::DownloadHistoryStore(Database::Database& database, Statements&& statements)
    : m_database(&database)
    , m_statements(move(statements))
{
}

DownloadHistoryStore::~DownloadHistoryStore() = default;

void DownloadHistoryStore::save(DownloadHistoryRecord const& record)
{
    if (!m_database || record.id < 0 || record.downloaded_size < 0)
        return;

    m_database->execute_write(
        m_statements.upsert,
        record.id,
        record.url,
        record.destination,
        static_cast<u32>(record.status),
        record.downloaded_size,
        record.total_size.value_or(-1),
        record.error.value_or(String {}),
        record.created_time);
}

void DownloadHistoryStore::remove(i64 id)
{
    if (!m_database)
        return;
    m_database->execute_write(m_statements.remove, id);
}

Vector<DownloadHistoryRecord> DownloadHistoryStore::records()
{
    if (!m_database)
        return {};

    Vector<DownloadHistoryRecord> records;
    m_database->wait_for_writes();
    m_database->execute_statement(
        m_statements.list,
        [&](auto statement_id) -> ErrorOr<void> {
            auto id = m_database->result_i64_checked(statement_id, 0);
            auto status = m_database->result_i64_checked(statement_id, 3);
            auto downloaded_size = m_database->result_i64_checked(statement_id, 4);
            auto total_size = m_database->result_i64_checked(statement_id, 5);
            if (id.is_error() || status.is_error() || downloaded_size.is_error() || total_size.is_error())
                return {};
            if (id.value() < 0 || status.value() < 0 || status.value() > 255 || downloaded_size.value() < 0)
                return {};

            auto error = m_database->result_column<String>(statement_id, 6);
            records.append(DownloadHistoryRecord {
                .id = id.value(),
                .url = m_database->result_column<String>(statement_id, 1),
                .destination = m_database->result_column<String>(statement_id, 2),
                .status = static_cast<u8>(status.value()),
                .downloaded_size = downloaded_size.value(),
                .total_size = total_size.value() >= 0 ? Optional<i64> { total_size.value() } : Optional<i64> {},
                .error = error.is_empty() ? Optional<String> {} : Optional<String> { move(error) },
                .created_time = m_database->result_column<UnixDateTime>(statement_id, 7),
            });
            return {};
        });
    return records;
}

i64 DownloadHistoryStore::maximum_id()
{
    if (!m_database)
        return 0;

    i64 maximum_id = 0;
    m_database->wait_for_writes();
    m_database->execute_statement(
        m_statements.maximum_id,
        [&](auto statement_id) -> ErrorOr<void> {
            auto id = m_database->result_i64_checked(statement_id, 0);
            if (!id.is_error() && id.value() >= 0)
                maximum_id = id.value();
            return {};
        });
    return maximum_id;
}

}
