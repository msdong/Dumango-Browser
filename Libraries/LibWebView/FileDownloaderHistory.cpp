/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/NumericLimits.h>
#include <LibURL/Parser.h>
#include <LibWebView/DownloadHistoryStore.h>
#include <LibWebView/FileDownloader.h>

namespace WebView {

// The history keeps its own numbers for how a download ended, so that the order of DownloadStatus may change.
static constexpr u8 HISTORY_STATUS_COMPLETED = 1;
static constexpr u8 HISTORY_STATUS_CANCELED = 2;
static constexpr u8 HISTORY_STATUS_FAILED = 3;

static Optional<u8> history_status(FileDownloader::DownloadStatus status)
{
    switch (status) {
    case FileDownloader::DownloadStatus::Completed:
        return HISTORY_STATUS_COMPLETED;
    case FileDownloader::DownloadStatus::Canceled:
        return HISTORY_STATUS_CANCELED;
    case FileDownloader::DownloadStatus::Failed:
        return HISTORY_STATUS_FAILED;
    case FileDownloader::DownloadStatus::InProgress:
    case FileDownloader::DownloadStatus::Paused:
        return {};
    }
    VERIFY_NOT_REACHED();
}

static Optional<FileDownloader::DownloadStatus> download_status(u8 status)
{
    switch (status) {
    case HISTORY_STATUS_COMPLETED:
        return FileDownloader::DownloadStatus::Completed;
    case HISTORY_STATUS_CANCELED:
        return FileDownloader::DownloadStatus::Canceled;
    case HISTORY_STATUS_FAILED:
        return FileDownloader::DownloadStatus::Failed;
    default:
        return {};
    }
}

static constexpr u64 max_history_value = static_cast<u64>(NumericLimits<i64>::max());
// NB: A download from a long data: URL would bloat the history. Such an address keeps only its scheme, which is enough
//     to list the download; downloading it again was never possible after a restart, as with a blob: URL.
static constexpr size_t max_history_url_length = 64 * KiB;

static String history_url(URL::URL const& url)
{
    auto serialized = url.serialize();
    if (serialized.bytes().size() <= max_history_url_length)
        return serialized;
    return MUST(String::formatted("{}:", url.scheme()));
}

void FileDownloader::adopt_download_history_store(Badge<Application>, DownloadHistoryStore& store)
{
    m_download_history_store = &store;
    m_next_download_id = max(m_next_download_id, static_cast<u64>(store.maximum_id()) + 1);

    for (auto& record : store.records()) {
        auto status = download_status(record.status);
        auto url = URL::Parser::basic_parse(record.url);
        auto id = static_cast<u64>(record.id);
        if (!status.has_value() || !url.has_value() || record.destination.is_empty() || mutable_download_or_null(id)) {
            store.remove(record.id);
            continue;
        }

        m_downloads.append(Download {
            .id = id,
            .is_private = IsPrivate::No,
            .url = url.release_value(),
            .destination = LexicalPath { record.destination.to_byte_string() },
            .status = *status,
            .downloaded_size = static_cast<u64>(record.downloaded_size),
            .total_size = record.total_size.map([](i64 size) { return static_cast<u64>(size); }),
            .error = move(record.error),
            .bytes_per_second = {},
            .created_time = record.created_time,
        });
    }
}

// A download of the normal session that ended is kept, so that the downloads page still lists it after a restart.
// The private session and the banking window keep none.
void FileDownloader::remember_download_in_history(Download const& download)
{
    if (!m_download_history_store || download.is_private == IsPrivate::Yes)
        return;
    auto status = history_status(download.status);
    if (!status.has_value() || download.id > max_history_value || download.downloaded_size > max_history_value)
        return;
    auto destination = String::from_byte_string(download.destination.string());
    if (destination.is_error())
        return;

    m_download_history_store->save({
        .id = static_cast<i64>(download.id),
        .url = history_url(download.url),
        .destination = destination.release_value(),
        .status = *status,
        .downloaded_size = static_cast<i64>(download.downloaded_size),
        .total_size = download.total_size.has_value() && *download.total_size <= max_history_value
            ? Optional<i64> { static_cast<i64>(*download.total_size) }
            : Optional<i64> {},
        .error = download.error,
        .created_time = download.created_time,
    });
}

void FileDownloader::forget_download_in_history(u64 id, IsPrivate is_private)
{
    if (!m_download_history_store || is_private == IsPrivate::Yes || id > max_history_value)
        return;
    m_download_history_store->remove(static_cast<i64>(id));
}

}
