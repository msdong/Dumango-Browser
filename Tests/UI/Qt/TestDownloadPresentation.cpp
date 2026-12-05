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

TEST_CASE(short_time_remaining_text)
{
    auto text = [](i64 seconds) {
        return Ladybird::download_short_time_remaining_text(AK::Duration::from_seconds(seconds));
    };

    EXPECT_EQ(text(0), "noch 1 Sek."_string);
    EXPECT_EQ(text(45), "noch 45 Sek."_string);
    EXPECT_EQ(text(61), "noch 2 Min."_string);
    EXPECT_EQ(text(60 * 60), "noch 1 Std."_string);
    EXPECT_EQ(text(90 * 60), "noch 1 Std. 30 Min."_string);
}

TEST_CASE(percent_and_speed_text)
{
    EXPECT_EQ(Ladybird::download_percent_text(0.0), "0 %"_string);
    EXPECT_EQ(Ladybird::download_percent_text(0.649), "64 %"_string);
    EXPECT_EQ(Ladybird::download_percent_text(0.999), "99 %"_string);
    EXPECT_EQ(Ladybird::download_percent_text(1.5), "100 %"_string);

    EXPECT_EQ(Ladybird::download_speed_text(512), "512 Bytes/s"_string);
    EXPECT_EQ(Ladybird::download_speed_text(2'100'000), "2,1 MB/s"_string);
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
    EXPECT_EQ(Ladybird::download_status_text(download), "12,4 von 19,3 MB · noch 8 Sekunden"_string);
    EXPECT_EQ(Ladybird::download_status_text(download, Ladybird::TimeRemainingStyle::Short), "12,4 von 19,3 MB · noch 8 Sek."_string);

    WebView::FileDownloader::Download downloads[] = { download };
    auto button_state = Ladybird::downloads_button_state(downloads);
    EXPECT_EQ(button_state.tooltip, "Wird heruntergeladen · 64 % · 862,5 KB/s · noch 8 Sekunden"_string);

    download.total_size = {};
    EXPECT_EQ(Ladybird::download_status_text(download), "12,4 MB heruntergeladen"_string);

    download.status = WebView::FileDownloader::DownloadStatus::Completed;
    download.downloaded_size = 4'200'000;
    EXPECT_EQ(Ladybird::download_status_text(download), "4,2 MB"_string);
    download.downloaded_size = 512;
    EXPECT_EQ(Ladybird::download_status_text(download), "512 Bytes"_string);

    download.status = WebView::FileDownloader::DownloadStatus::Failed;
    download.error = "The connection was interrupted"_string;
    EXPECT_EQ(Ladybird::download_status_text(download), "Fehlgeschlagen · The connection was interrupted"_string);
}
