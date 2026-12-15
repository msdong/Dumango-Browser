/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/Function.h>
#include <AK/Span.h>
#include <AK/Types.h>
#include <AK/Vector.h>
#include <AK/kmalloc.h>
#include <LibWebView/FileDownloader.h>
#include <UI/Qt/Popover.h>

class QLabel;
class QScrollArea;
class QVBoxLayout;

namespace Ladybird {

class DownloadRow;

// The list of the session's recent downloads that opens from the downloads button. The newest come first, and the list
// scrolls within the card once it holds more than fit, while its title and the link to all downloads stay in place.
class DownloadsPopover final : public Popover {
public:
    AK_ALLOC_WITH_KMALLOC;

    static constexpr int width = 420;

    explicit DownloadsPopover(QWidget* parent);

    void update_chrome_style(QPalette const&);

    // Returns whether the popover needs a new size.
    bool set_downloads(ReadonlySpan<WebView::FileDownloader::Download>);

    // Lets the list take the height of its rows, up to the given height, beyond which it scrolls.
    void fit_list_to_height(int maximum_list_height);

    Function<void(u64)> on_cancel_download;
    Function<void(u64)> on_pause_download;
    Function<void(u64)> on_resume_download;
    Function<void(u64)> on_show_in_folder;
    Function<void()> on_clear_finished;
    Function<void()> on_open_all_downloads;

private:
    bool rows_match(Vector<WebView::FileDownloader::Download const*> const&) const;
    void rebuild_rows(Vector<WebView::FileDownloader::Download const*> const&);
    void clear_rows();

    QLabel* m_count_label { nullptr };
    QLabel* m_empty_label { nullptr };
    QScrollArea* m_scroll_area { nullptr };
    QWidget* m_rows_widget { nullptr };
    QVBoxLayout* m_rows_layout { nullptr };
    Vector<DownloadRow*> m_download_rows;
};

}
