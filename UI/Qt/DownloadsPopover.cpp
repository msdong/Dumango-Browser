/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <UI/Qt/ChromeStyle.h>
#include <UI/Qt/DownloadPresentation.h>
#include <UI/Qt/DownloadsPopover.h>
#include <UI/Qt/ElidedLabel.h>
#include <UI/Qt/Icon.h>
#include <UI/Qt/StringUtils.h>
#include <UI/Qt/SystemAppearance.h>
#include <UI/Qt/Theme.h>

#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QPainter>
#include <QProgressBar>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QStyle>
#include <QToolButton>
#include <QVBoxLayout>
#include <QVariantAnimation>

namespace Ladybird {

// A small page with the file's extension on it.
class DownloadFileIcon final : public QWidget {
public:
    AK_ALLOC_WITH_KMALLOC;

    explicit DownloadFileIcon(QWidget* parent)
        : QWidget(parent)
    {
        setFixedSize(32, 40);
    }

    void set_extension(QString extension)
    {
        m_extension = extension.toUpper().left(4);
        update();
    }

private:
    virtual void paintEvent(QPaintEvent*) override
    {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing, true);
        auto const& panel = Theme::panel();
        painter.setBrush(panel.page);
        painter.setPen(QPen(panel.separator, 1));
        painter.drawRoundedRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5), 6, 6);

        auto font = this->font();
        font.setPixelSize(9);
        font.setWeight(QFont::Bold);
        painter.setFont(font);
        painter.setPen(panel.muted);
        painter.drawText(rect().adjusted(0, 0, 0, -6), Qt::AlignHCenter | Qt::AlignBottom, m_extension);
    }

    QString m_extension;
};

class DownloadRow final : public QFrame {
public:
    AK_ALLOC_WITH_KMALLOC;

    explicit DownloadRow(WebView::FileDownloader::Download const& download, QWidget* parent)
        : QFrame(parent)
        , m_download_id(download.id)
    {
        setObjectName("LadybirdDownloadRow");
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);

        auto* row_layout = new QHBoxLayout(this);
        row_layout->setContentsMargins(12, 10, 8, 10);
        row_layout->setSpacing(12);

        m_file_icon = new DownloadFileIcon(this);
        row_layout->addWidget(m_file_icon, 0, Qt::AlignVCenter);

        auto* details_layout = new QVBoxLayout;
        details_layout->setContentsMargins(0, 0, 0, 0);
        details_layout->setSpacing(5);

        // The name of the file, with how far along it is at the end of the line while it downloads.
        auto* name_layout = new QHBoxLayout;
        name_layout->setContentsMargins(0, 0, 0, 0);
        name_layout->setSpacing(8);
        m_file_name_label = new ElidedLabel({}, Qt::ElideMiddle, this);
        m_file_name_label->setObjectName("LadybirdDownloadFileName");
        name_layout->addWidget(m_file_name_label, 1);
        m_percent_label = new QLabel(this);
        m_percent_label->setObjectName("LadybirdDownloadPercent");
        m_percent_label->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
        m_percent_label->hide();
        name_layout->addWidget(m_percent_label);
        details_layout->addLayout(name_layout);

        m_progress_bar = new QProgressBar(this);
        m_progress_bar->setObjectName("LadybirdDownloadProgress");
        m_progress_bar->setRange(0, 1000);
        m_progress_bar->setTextVisible(false);
        m_progress_bar->setAccessibleName("Fortschritt");
        details_layout->addWidget(m_progress_bar);

        // The bar glides to each new amount, so that it fills evenly rather than in steps.
        m_progress_animation.setDuration(PROGRESS_GLIDE_DURATION_MS);
        QObject::connect(&m_progress_animation, &QVariantAnimation::valueChanged, this, [this](QVariant const& value) {
            m_progress_bar->setValue(value.toInt());
        });

        // How much has arrived and how long it still takes, with the speed at the end of the line.
        auto* status_layout = new QHBoxLayout;
        status_layout->setContentsMargins(0, 0, 0, 0);
        status_layout->setSpacing(8);
        m_status_label = new ElidedLabel({}, Qt::ElideRight, this);
        m_status_label->setObjectName("LadybirdDownloadStatus");
        status_layout->addWidget(m_status_label, 1);
        m_speed_label = new QLabel(this);
        m_speed_label->setObjectName("LadybirdDownloadSpeed");
        m_speed_label->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
        m_speed_label->hide();
        status_layout->addWidget(m_speed_label);
        details_layout->addLayout(status_layout);

        row_layout->addLayout(details_layout, 1);

        auto make_action = [&](ChromeIcon icon, QString const& tooltip, auto callback) {
            auto* button = new QToolButton(this);
            button->setObjectName("LadybirdDownloadAction");
            button->setAutoRaise(true);
            button->setIcon(create_chrome_icon(icon, Theme::panel().body));
            button->setIconSize({ 16, 16 });
            button->setFixedSize(32, 32);
            button->setToolTip(tooltip);
            button->setAccessibleName(tooltip);
            button->setFocusPolicy(Qt::TabFocus);
            QObject::connect(button, &QToolButton::clicked, this, [this, callback] { callback(*this); });
            row_layout->addWidget(button, 0, Qt::AlignVCenter);
            return button;
        };

        m_pause_button = make_action(ChromeIcon::Pause, "Pausieren", [](DownloadRow& row) {
            if (row.m_is_paused) {
                if (row.on_resume_download)
                    row.on_resume_download(row.m_download_id);
            } else if (row.on_pause_download) {
                row.on_pause_download(row.m_download_id);
            }
        });
        m_cancel_button = make_action(ChromeIcon::Close, "Abbrechen", [](DownloadRow& row) {
            if (row.on_cancel_download)
                row.on_cancel_download(row.m_download_id);
        });
        m_retry_button = make_action(ChromeIcon::Reload, "Wiederholen", [](DownloadRow& row) {
            if (row.on_resume_download)
                row.on_resume_download(row.m_download_id);
        });
#if defined(AK_OS_MACOS)
        auto show_in_folder_name = "Im Finder anzeigen";
#elif defined(AK_OS_WINDOWS)
        auto show_in_folder_name = "Im Explorer anzeigen";
#else
        auto show_in_folder_name = "In Dateien anzeigen";
#endif
        m_show_in_folder_button = make_action(ChromeIcon::Folder, show_in_folder_name, [](DownloadRow& row) {
            if (row.on_show_in_folder)
                row.on_show_in_folder(row.m_download_id);
        });

        (void)update_download(download);
    }

    u64 id() const { return m_download_id; }

    bool update_download(WebView::FileDownloader::Download const& download)
    {
        VERIFY(download.id == m_download_id);

        auto basename = qstring_from_ak_string(download.destination.basename());
        m_file_name_label->setText(basename);
        m_file_name_label->setToolTip(qstring_from_ak_string(download.destination.string()));
        m_file_icon->set_extension(qstring_from_ak_string(download.destination.extension()));

        auto status_text = qstring_from_ak_string(download_status_text(download, TimeRemainingStyle::Short));
        if (m_status_label->text() != status_text)
            m_status_label->setText(status_text);
        // NB: The tooltip spells out everything the row shortens.
        auto full_status_text = qstring_from_ak_string(download_status_text(download));
        auto is_downloading = download.status == WebView::FileDownloader::DownloadStatus::InProgress && !download.is_waiting_to_retry;
        auto progress_for_text = download.progress();
        if (is_downloading && progress_for_text.has_value())
            full_status_text = QString("%1 · %2").arg(qstring_from_ak_string(download_percent_text(*progress_for_text)), full_status_text);
        if (is_downloading && download.bytes_per_second.has_value() && *download.bytes_per_second > 0)
            full_status_text += QString(" · %1").arg(qstring_from_ak_string(download_speed_text(*download.bytes_per_second)));
        if (m_status_label->toolTip() != full_status_text) {
            m_status_label->setToolTip(full_status_text);
            m_progress_bar->setAccessibleDescription(full_status_text);
        }
        auto failed = download.status == WebView::FileDownloader::DownloadStatus::Failed;
        if (m_status_label->property("failed").toBool() != failed) {
            m_status_label->setProperty("failed", failed);
            m_status_label->style()->unpolish(m_status_label);
            m_status_label->style()->polish(m_status_label);
        }

        bool geometry_changed = false;
        auto set_visible = [&](QWidget& widget, bool visible) {
            if (widget.isHidden() == visible) {
                widget.setVisible(visible);
                geometry_changed = true;
            }
        };

        auto is_active = WebView::FileDownloader::status_is_active(download.status);
        auto progress = download.progress();
        auto bar_was_hidden = m_progress_bar->isHidden();
        set_visible(*m_progress_bar, is_active && progress.has_value());
        if (progress.has_value()) {
            auto value = static_cast<int>(*progress * 1000.0);
            if (value != m_progress_target) {
                m_progress_target = value;
                m_progress_animation.stop();
                if (bar_was_hidden || !isVisible() || value < m_progress_bar->value() || SystemAppearance::prefers_reduced_motion()) {
                    m_progress_bar->setValue(value);
                } else {
                    m_progress_animation.setStartValue(m_progress_bar->value());
                    m_progress_animation.setEndValue(value);
                    m_progress_animation.start();
                }
            }
        }

        auto percent_text = is_active && progress.has_value() ? qstring_from_ak_string(download_percent_text(*progress)) : QString {};
        if (m_percent_label->text() != percent_text)
            m_percent_label->setText(percent_text);
        set_visible(*m_percent_label, !percent_text.isEmpty());

        auto speed_text = is_downloading && download.bytes_per_second.has_value() && *download.bytes_per_second > 0
            ? qstring_from_ak_string(download_speed_text(*download.bytes_per_second))
            : QString {};
        if (m_speed_label->text() != speed_text)
            m_speed_label->setText(speed_text);
        set_visible(*m_speed_label, !speed_text.isEmpty());

        m_is_paused = download.status == WebView::FileDownloader::DownloadStatus::Paused;
        m_pause_button->setIcon(create_chrome_icon(m_is_paused ? ChromeIcon::Download : ChromeIcon::Pause, Theme::chrome_palette(*this)));
        m_pause_button->setToolTip(m_is_paused ? "Fortsetzen" : "Pausieren");
        m_pause_button->setAccessibleName(m_pause_button->toolTip());

        set_visible(*m_pause_button, download.can_resume && is_active);
        set_visible(*m_cancel_button, is_active);
        set_visible(*m_retry_button, failed && download.can_resume);
        set_visible(*m_show_in_folder_button, download.status == WebView::FileDownloader::DownloadStatus::Completed);

        return geometry_changed;
    }

    Function<void(u64)> on_cancel_download;
    Function<void(u64)> on_pause_download;
    Function<void(u64)> on_resume_download;
    Function<void(u64)> on_show_in_folder;

private:
    u64 m_download_id { 0 };
    bool m_is_paused { false };
    DownloadFileIcon* m_file_icon { nullptr };
    ElidedLabel* m_file_name_label { nullptr };
    ElidedLabel* m_status_label { nullptr };
    QLabel* m_percent_label { nullptr };
    QLabel* m_speed_label { nullptr };
    QProgressBar* m_progress_bar { nullptr };
    QVariantAnimation m_progress_animation;
    int m_progress_target { -1 };
    static constexpr int PROGRESS_GLIDE_DURATION_MS = 250;
    QToolButton* m_pause_button { nullptr };
    QToolButton* m_cancel_button { nullptr };
    QToolButton* m_retry_button { nullptr };
    QToolButton* m_show_in_folder_button { nullptr };
};
DownloadsPopover::DownloadsPopover(QWidget* parent)
    : Popover(parent)
{
    card().setObjectName("LadybirdDownloadsPopover");
    card().setFixedWidth(width);

    auto* layout = new QVBoxLayout(&card());
    layout->setContentsMargins(8, 14, 8, 8);
    layout->setSpacing(0);

    auto* header = new QHBoxLayout;
    header->setContentsMargins(12, 0, 6, 10);
    header->setSpacing(8);
    auto* title = new QLabel("Downloads", this);
    title->setObjectName("LadybirdDownloadsPopoverTitle");
    header->addWidget(title);
    m_count_label = new QLabel(this);
    m_count_label->setObjectName("LadybirdDownloadsPopoverCount");
    m_count_label->setAlignment(Qt::AlignCenter);
    m_count_label->hide();
    header->addWidget(m_count_label, 0, Qt::AlignVCenter);
    header->addStretch(1);
    auto* clear_button = new QPushButton("Abgeschlossene löschen", this);
    clear_button->setObjectName("LadybirdPopoverLink");
    clear_button->setCursor(Qt::PointingHandCursor);
    QObject::connect(clear_button, &QPushButton::clicked, this, [this] {
        if (on_clear_finished)
            on_clear_finished();
    });
    header->addWidget(clear_button);
    layout->addLayout(header);

    auto add_separator = [&](int top, int bottom) {
        auto* separator = new QFrame(this);
        separator->setObjectName("LadybirdPopoverSeparator");
        separator->setFixedHeight(1);
        auto* separator_row = new QHBoxLayout;
        separator_row->setContentsMargins(12, top, 12, bottom);
        separator_row->addWidget(separator);
        layout->addLayout(separator_row);
    };
    add_separator(0, 6);

    m_empty_label = new QLabel("Keine Downloads", this);
    m_empty_label->setObjectName("LadybirdDownloadsEmpty");
    m_empty_label->setAlignment(Qt::AlignCenter);
    m_empty_label->setMinimumHeight(96);
    layout->addWidget(m_empty_label);

    m_scroll_area = new QScrollArea(this);
    m_scroll_area->setObjectName("LadybirdDownloadsPopoverScroll");
    m_scroll_area->setFrameShape(QFrame::NoFrame);
    m_scroll_area->setWidgetResizable(true);
    m_scroll_area->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_scroll_area->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    m_scroll_area->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);

    m_rows_widget = new QWidget(m_scroll_area);
    m_rows_widget->setObjectName("LadybirdDownloadsPopoverRows");
    m_rows_widget->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    m_rows_layout = new QVBoxLayout(m_rows_widget);
    m_rows_layout->setContentsMargins(0, 0, 0, 0);
    m_rows_layout->setSpacing(2);
    m_scroll_area->setWidget(m_rows_widget);
    layout->addWidget(m_scroll_area);

    add_separator(6, 4);

    auto* show_all_button = new QPushButton("Alle Downloads anzeigen", this);
    show_all_button->setObjectName("LadybirdPopoverRow");
    show_all_button->setCursor(Qt::PointingHandCursor);
    QObject::connect(show_all_button, &QPushButton::clicked, this, [this] {
        if (on_open_all_downloads)
            on_open_all_downloads();
    });
    layout->addWidget(show_all_button);
}

void DownloadsPopover::update_chrome_style(QPalette const& palette)
{
    setPalette(palette);
    setStyleSheet(ChromeStyle::downloads_popover_style_sheet(palette));
}

bool DownloadsPopover::set_downloads(ReadonlySpan<WebView::FileDownloader::Download> downloads)
{
    bool geometry_changed = false;
    auto visible_downloads = recent_downloads_for_popover(downloads);

    if (!rows_match(visible_downloads)) {
        rebuild_rows(visible_downloads);
        geometry_changed = true;
    } else {
        for (size_t i = 0; i < visible_downloads.size(); ++i) {
            if (m_download_rows[i]->update_download(*visible_downloads[i]))
                geometry_changed = true;
        }
    }

    // The number of downloads stands next to the title once the list is long enough to scroll.
    auto count_text = visible_downloads.size() > 1 ? QString::number(visible_downloads.size()) : QString {};
    if (m_count_label->text() != count_text) {
        m_count_label->setText(count_text);
        m_count_label->setVisible(!count_text.isEmpty());
        m_count_label->setAccessibleName(QString("%1 Downloads").arg(visible_downloads.size()));
    }

    auto is_empty = visible_downloads.is_empty();
    if (m_empty_label->isHidden() == is_empty) {
        m_empty_label->setVisible(is_empty);
        geometry_changed = true;
    }
    if (m_scroll_area->isHidden() != is_empty) {
        m_scroll_area->setVisible(!is_empty);
        geometry_changed = true;
    }

    return geometry_changed;
}

void DownloadsPopover::fit_list_to_height(int maximum_list_height)
{
    // NB: A scroll area's size hint does not follow its contents, so the list takes the height of its rows itself.
    m_rows_widget->adjustSize();
    auto rows_height = m_rows_layout->sizeHint().height();
    auto list_height = max(0, min(rows_height, maximum_list_height));
    if (m_scroll_area->height() != list_height || m_scroll_area->minimumHeight() != list_height)
        m_scroll_area->setFixedHeight(list_height);
}

bool DownloadsPopover::rows_match(Vector<WebView::FileDownloader::Download const*> const& downloads) const
{
    if (m_download_rows.size() != downloads.size())
        return false;

    for (size_t i = 0; i < downloads.size(); ++i) {
        if (m_download_rows[i]->id() != downloads[i]->id)
            return false;
    }

    return true;
}

void DownloadsPopover::rebuild_rows(Vector<WebView::FileDownloader::Download const*> const& downloads)
{
    clear_rows();
    m_download_rows.ensure_capacity(downloads.size());

    for (auto* download : downloads) {
        auto* row = new DownloadRow(*download, m_rows_widget);
        row->on_cancel_download = [this](u64 id) {
            if (on_cancel_download)
                on_cancel_download(id);
        };
        row->on_pause_download = [this](u64 id) {
            if (on_pause_download)
                on_pause_download(id);
        };
        row->on_resume_download = [this](u64 id) {
            if (on_resume_download)
                on_resume_download(id);
        };
        row->on_show_in_folder = [this](u64 id) {
            if (on_show_in_folder)
                on_show_in_folder(id);
        };
        m_rows_layout->addWidget(row);
        m_download_rows.append(row);
    }
}

void DownloadsPopover::clear_rows()
{
    while (auto* item = m_rows_layout->takeAt(0)) {
        if (auto* widget = item->widget())
            delete widget;
        delete item;
    }
    m_download_rows.clear();
}

}
