/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/Error.h>
#include <AK/StdLibExtras.h>
#include <AK/StringBuilder.h>
#include <AK/StringView.h>
#include <UI/Qt/DownloadPresentation.h>

namespace Ladybird {

static constexpr auto max_visible_downloads_in_popover = 30uz;

static String download_count_text(u64 count, StringView singular, StringView plural)
{
    return MUST(String::formatted("{} {}", count, count == 1 ? singular : plural));
}

// Percentages are rounded down, so that a download only reads 100 % once all of it is there. They are written the
// German way, with a space before the sign.
String download_percent_text(double progress)
{
    if (progress < 0.0)
        progress = 0.0;
    if (progress > 1.0)
        progress = 1.0;

    return MUST(String::formatted("{} %", static_cast<int>(progress * 100.0)));
}

struct SizeUnit {
    u64 divisor;
    StringView suffix;
};

// Sizes are given in the decimal units the system's file browser shows them in.
static SizeUnit unit_for_download_size(u64 size)
{
    static constexpr u64 kilobyte = 1000;
    static constexpr u64 megabyte = kilobyte * 1000;
    static constexpr u64 gigabyte = megabyte * 1000;
    static constexpr u64 terabyte = gigabyte * 1000;

    if (size < kilobyte)
        return { 1, "Bytes"sv };
    if (size < megabyte)
        return { kilobyte, "KB"sv };
    if (size < gigabyte)
        return { megabyte, "MB"sv };
    if (size < terabyte)
        return { gigabyte, "GB"sv };
    return { terabyte, "TB"sv };
}

static String unitless_download_size_text(u64 size, SizeUnit unit)
{
    if (unit.divisor == 1)
        return MUST(String::formatted("{}", size));

    // NB: German writes a decimal comma.
    auto text = MUST(String::formatted("{:.1f}", static_cast<double>(size) / static_cast<double>(unit.divisor)));
    return MUST(text.replace("."sv, ","sv, ReplaceMode::FirstOnly));
}

static String download_size_text(u64 size)
{
    auto unit = unit_for_download_size(size);
    return MUST(String::formatted("{} {}", unitless_download_size_text(size, unit), unit.suffix));
}

String download_speed_text(u64 bytes_per_second)
{
    return MUST(String::formatted("{}/s", download_size_text(bytes_per_second)));
}

String download_short_time_remaining_text(AK::Duration time_remaining)
{
    auto seconds = time_remaining.to_seconds();

    if (seconds < 60)
        return MUST(String::formatted("noch {} Sek.", max(seconds, static_cast<i64>(1))));

    auto total_minutes = (seconds + 59) / 60;
    if (total_minutes < 60)
        return MUST(String::formatted("noch {} Min.", total_minutes));

    auto hours = total_minutes / 60;
    auto minutes = total_minutes % 60;
    if (minutes == 0)
        return MUST(String::formatted("noch {} Std.", hours));
    return MUST(String::formatted("noch {} Std. {} Min.", hours, minutes));
}

String download_time_remaining_text(AK::Duration time_remaining)
{
    auto seconds = time_remaining.to_seconds();

    if (seconds < 60)
        return MUST(String::formatted("noch {}", download_count_text(max(seconds, static_cast<i64>(1)), "Sekunde"sv, "Sekunden"sv)));

    auto total_minutes = (seconds + 59) / 60;
    if (total_minutes < 60)
        return MUST(String::formatted("noch {}", download_count_text(total_minutes, "Minute"sv, "Minuten"sv)));

    auto hours = total_minutes / 60;
    auto minutes = total_minutes % 60;
    if (minutes == 0)
        return MUST(String::formatted("noch {}", download_count_text(hours, "Stunde"sv, "Stunden"sv)));
    return MUST(String::formatted("noch {} {}", download_count_text(hours, "Stunde"sv, "Stunden"sv), download_count_text(minutes, "Minute"sv, "Minuten"sv)));
}

String download_status_text(WebView::FileDownloader::Download const& download, TimeRemainingStyle time_style)
{
    using DownloadStatus = WebView::FileDownloader::DownloadStatus;

    // The progress bar beside the status shows how far along a download is, so the status says only how much of
    // it has arrived, such as "12.4 of 19.3 MB".
    auto downloaded_size_text = [&]() {
        if (download.total_size.has_value() && *download.total_size > 0) {
            auto unit = unit_for_download_size(*download.total_size);
            return MUST(String::formatted("{} von {} {}",
                unitless_download_size_text(min(download.downloaded_size, *download.total_size), unit),
                unitless_download_size_text(*download.total_size, unit),
                unit.suffix));
        }
        return MUST(String::formatted("{} heruntergeladen", download_size_text(download.downloaded_size)));
    };

    switch (download.status) {
    case DownloadStatus::InProgress: {
        if (download.is_waiting_to_retry)
            return MUST(String::formatted("Warte auf neuen Versuch · {}", downloaded_size_text()));

        StringBuilder builder;
        builder.append(downloaded_size_text());
        if (auto time_remaining = download.estimated_time_remaining(); time_remaining.has_value())
            builder.appendff(" · {}", time_style == TimeRemainingStyle::Short ? download_short_time_remaining_text(*time_remaining) : download_time_remaining_text(*time_remaining));

        return MUST(builder.to_string());
    }
    case DownloadStatus::Paused:
        if (download.error.has_value() && !download.error->is_empty())
            return MUST(String::formatted("Pausiert · {}", *download.error));
        return MUST(String::formatted("Pausiert · {}", downloaded_size_text()));
    case DownloadStatus::Completed:
        // NB: A finished download is the one with nothing else to say, so its status is just its size.
        return download_size_text(download.downloaded_size);
    case DownloadStatus::Canceled:
        return "Abgebrochen"_string;
    case DownloadStatus::Failed:
        if (download.error.has_value() && !download.error->is_empty())
            return MUST(String::formatted("Fehlgeschlagen · {}", *download.error));
        return "Fehlgeschlagen"_string;
    }
    VERIFY_NOT_REACHED();
}

Vector<WebView::FileDownloader::Download const*> recent_downloads_for_popover(ReadonlySpan<WebView::FileDownloader::Download> downloads)
{
    Vector<WebView::FileDownloader::Download const*> visible_downloads;
    visible_downloads.ensure_capacity(AK::min(downloads.size(), max_visible_downloads_in_popover));

    for (size_t i = downloads.size(); i > 0 && visible_downloads.size() < max_visible_downloads_in_popover; --i)
        visible_downloads.append(&downloads[i - 1]);

    return visible_downloads;
}

DownloadsButtonState downloads_button_state(ReadonlySpan<WebView::FileDownloader::Download> downloads)
{
    DownloadsButtonState state;
    state.has_downloads = !downloads.is_empty();

    size_t unknown_active_download_count = 0;
    double known_downloaded_size = 0.0;
    double known_total_size = 0.0;
    u64 total_bytes_per_second = 0;

    for (auto const& download : downloads) {
        switch (download.status) {
        case WebView::FileDownloader::DownloadStatus::InProgress:
            ++state.active_download_count;
            if (download.bytes_per_second.has_value() && !download.is_waiting_to_retry)
                total_bytes_per_second += *download.bytes_per_second;
            if (download.total_size.has_value() && *download.total_size > 0) {
                known_downloaded_size += AK::min(download.downloaded_size, *download.total_size);
                known_total_size += *download.total_size;
            } else {
                ++unknown_active_download_count;
            }
            break;
        case WebView::FileDownloader::DownloadStatus::Paused:
            ++state.paused_download_count;
            break;
        case WebView::FileDownloader::DownloadStatus::Completed:
            ++state.completed_download_count;
            break;
        case WebView::FileDownloader::DownloadStatus::Canceled:
            break;
        case WebView::FileDownloader::DownloadStatus::Failed:
            ++state.failed_download_count;
            break;
        }
    }

    if (known_total_size > 0.0)
        state.active_download_progress = known_downloaded_size / known_total_size;
    if (total_bytes_per_second > 0)
        state.active_bytes_per_second = total_bytes_per_second;
    if (total_bytes_per_second > 0 && known_total_size > 0.0 && unknown_active_download_count == 0) {
        auto remaining_size = known_total_size - known_downloaded_size;
        state.active_time_remaining = AK::Duration::from_seconds(static_cast<i64>(remaining_size / static_cast<double>(total_bytes_per_second)));
    }

    if (state.active_download_count > 0) {
        // The tooltip tells how far along, how fast and how long still, such as
        // "Wird heruntergeladen · 64 % · 2,1 MB/s · noch 8 Sekunden".
        StringBuilder builder;
        if (state.active_download_progress.has_value() && unknown_active_download_count == 0) {
            if (state.active_download_count == 1)
                builder.append("Wird heruntergeladen"sv);
            else
                builder.appendff("{} Downloads", state.active_download_count);
            builder.appendff(" · {}", download_percent_text(*state.active_download_progress));
        } else {
            builder.append(download_count_text(state.active_download_count, "Download läuft"sv, "Downloads laufen"sv));
        }
        if (state.active_bytes_per_second.has_value())
            builder.appendff(" · {}", download_speed_text(*state.active_bytes_per_second));
        if (state.active_time_remaining.has_value())
            builder.appendff(" · {}", download_time_remaining_text(*state.active_time_remaining));
        state.tooltip = MUST(builder.to_string());
    } else if (state.failed_download_count > 0) {
        state.tooltip = download_count_text(state.failed_download_count, "Download fehlgeschlagen"sv, "Downloads fehlgeschlagen"sv);
    } else if (state.paused_download_count > 0) {
        state.tooltip = download_count_text(state.paused_download_count, "Download pausiert"sv, "Downloads pausiert"sv);
    } else {
        state.tooltip = "Downloads"_string;
    }

    return state;
}

}
