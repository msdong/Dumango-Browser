/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <LibTest/TestCase.h>
#include <LibURL/URL.h>
#include <UI/Qt/DownloadPresentation.h>

TEST_CASE(time_remaining_text)
{
    auto text = [](i64 seconds) {
        return Ladybird::download_time_remaining_text(AK::Duration::from_seconds(seconds));
    };

    EXPECT_EQ(text(0), "noch 1 Sekunde"_string);
    EXPECT_EQ(text(45), "noch 45 Sekunden"_string);
    EXPECT_EQ(text(59), "noch 59 Sekunden"_string);

    EXPECT_EQ(text(60), "noch 1 Minute"_string);
    EXPECT_EQ(text(61), "noch 2 Minuten"_string);
    EXPECT_EQ(text(59 * 60), "noch 59 Minuten"_string);

    EXPECT_EQ(text(60 * 60), "noch 1 Stunde"_string);
    EXPECT_EQ(text(61 * 60), "noch 1 Stunde 1 Minute"_string);
    EXPECT_EQ(text(90 * 60), "noch 1 Stunde 30 Minuten"_string);
    EXPECT_EQ(text(7199), "noch 2 Stunden"_string);
    EXPECT_EQ(text(25 * 60 * 60), "noch 25 Stunden"_string);
}

TEST_CASE(status_text)
{
    WebView::FileDownloader::Download download {
        .id = 1,
        .is_private = WebView::IsPrivate::No,
        .url = URL::about_blank(),
        .destination = LexicalPath { "/tmp/file"sv },
        .status = WebView::FileDownloader::DownloadStatus::InProgress,
        .downloaded_size = 12'400'000,
        .total_size = 19'300'000,
        .error = {},
        .can_resume = true,
        .connection_count = 1,
        .bytes_per_second = 862'500,
        .is_waiting_to_retry = false,
        .created_time = {},
    };
    EXPECT_EQ(Ladybird::download_status_text(download), "12.4 von 19.3 MB · noch 8 Sekunden"_string);

    download.total_size = {};
    EXPECT_EQ(Ladybird::download_status_text(download), "12.4 MB heruntergeladen"_string);

    download.status = WebView::FileDownloader::DownloadStatus::Completed;
    download.downloaded_size = 4'200'000;
    EXPECT_EQ(Ladybird::download_status_text(download), "4.2 MB"_string);
    download.downloaded_size = 512;
    EXPECT_EQ(Ladybird::download_status_text(download), "512 bytes"_string);

    download.status = WebView::FileDownloader::DownloadStatus::Failed;
    download.error = "The connection was interrupted"_string;
    EXPECT_EQ(Ladybird::download_status_text(download), "Fehlgeschlagen · The connection was interrupted"_string);
}
