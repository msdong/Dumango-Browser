/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <LibDatabase/Database.h>
#include <LibTest/TestCase.h>
#include <LibWebView/DownloadHistoryStore.h>
#include <LibWebView/DownloadStore.h>

static NonnullOwnPtr<WebView::DownloadHistoryStore> create_store(Database::Database& database)
{
    EXPECT_EQ(MUST(WebView::DownloadHistoryStore::migrate_schema(database)), Database::MigrationOutcome::Success);
    return MUST(WebView::DownloadHistoryStore::create(database));
}

static WebView::DownloadHistoryRecord example_record(i64 id, i64 created_seconds)
{
    return WebView::DownloadHistoryRecord {
        .id = id,
        .url = "https://example.com/datei.pdf"_string,
        .destination = "/Downloads/datei.pdf"_string,
        .status = 1,
        .downloaded_size = 4096,
        .total_size = 4096,
        .error = {},
        .created_time = UnixDateTime::from_seconds_since_epoch(created_seconds),
    };
}

TEST_CASE(history_round_trip_in_start_order)
{
    auto database = MUST(Database::Database::create_memory_backed());
    auto store = create_store(database);

    auto failed = example_record(9, 2000);
    failed.status = 3;
    failed.total_size = {};
    failed.downloaded_size = 0;
    failed.error = "Netzwerkfehler"_string;
    store->save(failed);
    store->save(example_record(4, 1000));

    auto records = store->records();
    EXPECT_EQ(records.size(), 2u);
    EXPECT_EQ(records[0].id, 4);
    EXPECT_EQ(records[0].status, 1);
    EXPECT_EQ(records[0].total_size, 4096);
    EXPECT(!records[0].error.has_value());
    EXPECT_EQ(records[1].id, 9);
    EXPECT_EQ(records[1].status, 3);
    EXPECT(!records[1].total_size.has_value());
    EXPECT_EQ(records[1].error, "Netzwerkfehler"_string);
    EXPECT_EQ(records[1].created_time, UnixDateTime::from_seconds_since_epoch(2000));
    EXPECT_EQ(store->maximum_id(), 9);

    // Saving again updates the entry in place.
    auto renamed = example_record(4, 1000);
    renamed.destination = "/Downloads/neu.pdf"_string;
    store->save(renamed);
    EXPECT_EQ(store->records().size(), 2u);
    EXPECT_EQ(store->records()[0].destination, "/Downloads/neu.pdf"_string);

    store->remove(4);
    store->remove(9);
    EXPECT(store->records().is_empty());
    EXPECT_EQ(store->maximum_id(), 0);
}

TEST_CASE(history_survives_reopening_and_other_stores)
{
    auto database = MUST(Database::Database::create_memory_backed());
    create_store(database)->save(example_record(3, 1000));

    // Migrating again, as every start does, and migrating the unfinished downloads beside it keeps the history.
    EXPECT_EQ(MUST(WebView::DownloadStore::migrate_schema(database)), Database::MigrationOutcome::Success);
    auto reopened = create_store(database);
    EXPECT_EQ(reopened->records().size(), 1u);
    EXPECT_EQ(reopened->records()[0].id, 3);
}

TEST_CASE(disabled_history_keeps_nothing)
{
    auto store = WebView::DownloadHistoryStore::create_disabled();
    store->save(example_record(1, 1000));
    EXPECT(store->records().is_empty());
    EXPECT_EQ(store->maximum_id(), 0);
}
