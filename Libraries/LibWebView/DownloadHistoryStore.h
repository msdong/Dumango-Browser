/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/NonnullOwnPtr.h>
#include <AK/Optional.h>
#include <AK/RefPtr.h>
#include <AK/String.h>
#include <AK/Time.h>
#include <AK/Vector.h>
#include <LibDatabase/Forward.h>
#include <LibWebView/Export.h>

namespace WebView {

// A finished, failed or canceled download of the normal browsing session, as the downloads page lists it after a
// restart. Private downloads and those of the banking window are never kept.
struct DownloadHistoryRecord {
    i64 id { 0 };
    String url;
    String destination;
    u8 status { 0 };
    i64 downloaded_size { 0 };
    Optional<i64> total_size;
    Optional<String> error;
    UnixDateTime created_time;
};

class WEBVIEW_API DownloadHistoryStore {
    AK_MAKE_NONCOPYABLE(DownloadHistoryStore);
    AK_MAKE_NONMOVABLE(DownloadHistoryStore);

public:
    AK_ALLOC_WITH_KMALLOC;

    // NB: The history keeps a store name of its own in the browsing database, so that an older version, which does not
    //     know it, still opens the database and leaves the history as it is.
    static ErrorOr<Database::MigrationOutcome> migrate_schema(Database::Database&, Database::MigrationMode = Database::MigrationMode::Apply);

    static ErrorOr<NonnullOwnPtr<DownloadHistoryStore>> create(Database::Database&);
    static NonnullOwnPtr<DownloadHistoryStore> create_disabled();

    ~DownloadHistoryStore();

    void save(DownloadHistoryRecord const&);
    void remove(i64 id);
    // Oldest first, as the downloads were started.
    Vector<DownloadHistoryRecord> records();
    i64 maximum_id();

private:
    struct Statements {
        Database::StatementID upsert { 0 };
        Database::StatementID remove { 0 };
        Database::StatementID list { 0 };
        Database::StatementID maximum_id { 0 };
    };

    DownloadHistoryStore() = default;
    DownloadHistoryStore(Database::Database&, Statements&&);

    RefPtr<Database::Database> m_database;
    Statements m_statements;
};

}
