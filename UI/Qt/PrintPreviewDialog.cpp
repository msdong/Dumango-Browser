/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <QCheckBox>
#include <QDateTime>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QLabel>
#include <QLocale>
#include <QMessageBox>
#include <QPainter>
#include <QPrintDialog>
#include <QPrintPreviewWidget>
#include <QPrinter>
#include <QPrinterInfo>
#include <QPushButton>
#include <QStandardPaths>
#include <QTimer>
#include <QVBoxLayout>
#include <UI/Qt/ChromeStyle.h>
#include <UI/Qt/PrintPreviewDialog.h>
#include <UI/Qt/StringUtils.h>
#include <UI/Qt/Theme.h>

namespace Ladybird {

// The margins leave room for the title and the date above a page, and for the address and the page number below it.
static constexpr QMarginsF page_margins_in_millimeters { 12, 15, 12, 15 };
// Documents with more pages keep them at a lower resolution, so that they take less memory: a page at full resolution
// takes about 8 MiB, one at half resolution (about 150 dpi) a quarter of that.
static constexpr int pages_kept_at_full_resolution = 40;
static constexpr int pages_kept_at_three_quarters_resolution = 120;

QPageLayout PrintPreviewDialog::page_layout()
{
    // The paper of the default printer, or A4.
    auto page_size = QPageSize { QPageSize::A4 };
    if (auto printer = QPrinterInfo::defaultPrinter(); !printer.isNull()) {
        if (auto default_size = printer.defaultPageSize(); default_size.isValid())
            page_size = default_size;
    }
    return QPageLayout { page_size, QPageLayout::Portrait, page_margins_in_millimeters, QPageLayout::Millimeter };
}

QSize PrintPreviewDialog::page_content_size_in_css_pixels()
{
    // A CSS pixel is 1/96 of an inch.
    auto content = page_layout().paintRect(QPageLayout::Millimeter);
    return { qRound(content.width() * 96.0 / 25.4), qRound(content.height() * 96.0 / 25.4) };
}

PrintPreviewDialog::PrintPreviewDialog(QWidget* parent, QString const& title, QString const& url)
    : QDialog(parent)
    , m_title(title)
    , m_url(url)
{
    setWindowTitle(QStringLiteral("Drucken"));
    setModal(true);
    setAttribute(Qt::WA_DeleteOnClose);
    resize(760, 860);

    auto palette = parent ? Theme::chrome_palette(*parent) : this->palette();
    setPalette(palette);
    auto css = [](QColor const& color) { return ChromeStyle::style_sheet_color(color); };
    auto accent = ChromeStyle::chrome_accent();
    setStyleSheet(with_system_font_sizes(QStringLiteral(R"(
QDialog { background: %1; }
QLabel#PrintTitle { font-size: 17px; font-weight: 600; color: %2; }
QLabel#PrintStatus { font-size: 13px; color: %3; }
QCheckBox { font-size: 13px; color: %2; }
QPushButton { min-height: 30px; padding: 0 16px; border-radius: 8px; font-size: 13px; border: 1px solid %4; background: %1; color: %2; }
QPushButton:hover { background: %5; }
QPushButton:disabled { color: %3; }
QPushButton#PrintPrimary { border: none; background: %6; color: white; font-weight: 600; }
QPushButton#PrintPrimary:hover { background: %7; }
QPushButton#PrintPrimary:disabled { background: %4; }
)")
                      .arg(css(ChromeStyle::chrome_surface(palette)), css(ChromeStyle::chrome_text(palette)), css(ChromeStyle::chrome_muted_text(palette)),
                          css(ChromeStyle::chrome_control_border(palette)), css(ChromeStyle::chrome_surface_hover(palette)), css(accent), css(accent.darker(112)))));

    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(20, 18, 20, 18);
    layout->setSpacing(12);

    auto* heading = new QLabel(QStringLiteral("Drucken"), this);
    heading->setObjectName("PrintTitle");
    layout->addWidget(heading);

    m_status = new QLabel(this);
    m_status->setObjectName("PrintStatus");
    m_status->setTextFormat(Qt::PlainText);
    layout->addWidget(m_status);

    m_preview_printer = new QPrinter(QPrinter::HighResolution);
    m_preview_printer->setPageLayout(page_layout());
    m_preview_printer->setFullPage(true);
    m_preview = new QPrintPreviewWidget(m_preview_printer, this);
    m_preview->setViewMode(QPrintPreviewWidget::SinglePageView);
    m_preview->setZoomMode(QPrintPreviewWidget::FitToWidth);
    m_preview->setAccessibleName(QStringLiteral("Druckvorschau"));
    QObject::connect(m_preview, &QPrintPreviewWidget::paintRequested, this, [this](QPrinter* printer) {
        paint_pages(*printer);
    });
    layout->addWidget(m_preview, 1);

    m_headers_and_footers = new QCheckBox(QStringLiteral("Kopf- und Fußzeilen (Titel, Datum, Adresse und Seitenzahl)"), this);
    m_headers_and_footers->setChecked(true);
    QObject::connect(m_headers_and_footers, &QCheckBox::toggled, this, [this] {
        m_preview->updatePreview();
    });
    layout->addWidget(m_headers_and_footers);

    auto* buttons = new QHBoxLayout;
    buttons->setSpacing(8);
    buttons->addStretch(1);
    auto* cancel_button = new QPushButton(QStringLiteral("Abbrechen"), this);
    cancel_button->setAutoDefault(false);
    QObject::connect(cancel_button, &QPushButton::clicked, this, &QDialog::reject);
    buttons->addWidget(cancel_button);
    m_pdf_button = new QPushButton(QStringLiteral("Als PDF speichern …"), this);
    m_pdf_button->setAutoDefault(false);
    QObject::connect(m_pdf_button, &QPushButton::clicked, this, [this] { save_as_pdf(); });
    buttons->addWidget(m_pdf_button);
    m_print_button = new QPushButton(QStringLiteral("Drucken …"), this);
    m_print_button->setObjectName("PrintPrimary");
    m_print_button->setDefault(true);
    QObject::connect(m_print_button, &QPushButton::clicked, this, [this] { print_with_system_dialog(); });
    buttons->addWidget(m_print_button);
    layout->addLayout(buttons);

    // The preview is drawn anew as pages arrive, but not for every page.
    m_preview_update_timer = new QTimer(this);
    m_preview_update_timer->setSingleShot(true);
    m_preview_update_timer->setInterval(250);
    QObject::connect(m_preview_update_timer, &QTimer::timeout, this, [this] { m_preview->updatePreview(); });

    update_status();
}

void PrintPreviewDialog::add_page(QImage const& bitmap, int content_top, int content_height, int page_index, int page_count)
{
    if (m_finished || page_index != m_pages.size())
        return;
    m_page_count = page_count;
    if (m_drawn_width == 0) {
        m_drawn_width = bitmap.width();
        m_drawn_page_height = bitmap.height();
    }

    // The page lies on white paper, without the alpha of the drawing.
    auto factor = 1.0;
    if (page_count > pages_kept_at_three_quarters_resolution)
        factor = 0.5;
    else if (page_count > pages_kept_at_full_resolution)
        factor = 0.75;
    QImage page { qMax(1, qRound(bitmap.width() * factor)), qMax(1, qRound(content_height * factor)), QImage::Format_RGB888 };
    page.fill(Qt::white);
    if (content_height > 0) {
        QPainter painter { &page };
        painter.setRenderHint(QPainter::SmoothPixmapTransform);
        painter.drawImage(QRectF { 0, 0, static_cast<qreal>(page.width()), static_cast<qreal>(page.height()) }, bitmap, QRectF(0, content_top, bitmap.width(), content_height));
    }
    m_pages.append(std::move(page));

    update_status();
    if (!m_preview_update_timer->isActive())
        m_preview_update_timer->start();
}

void PrintPreviewDialog::finish(bool success)
{
    m_finished = true;
    if (!success)
        m_pages.clear();
    update_status();
    m_preview_update_timer->stop();
    m_preview->updatePreview();
    // Enter prints, as the button that does it is the default one.
    if (success)
        m_print_button->setFocus();
}

void PrintPreviewDialog::update_status()
{
    auto ready = m_finished && !m_pages.isEmpty();
    m_print_button->setEnabled(ready);
    m_pdf_button->setEnabled(ready);
    if (!m_finished) {
        m_status->setText(m_page_count > 0
                ? QStringLiteral("Seite %1 von %2 wird vorbereitet …").arg(m_pages.size() + 1).arg(m_page_count)
                : QStringLiteral("Die Seite wird für den Druck vorbereitet …"));
    } else if (m_pages.isEmpty()) {
        m_status->setText(QStringLiteral("Die Seite konnte nicht für den Druck vorbereitet werden."));
    } else {
        m_status->setText(m_pages.size() == 1 ? QStringLiteral("1 Seite") : QStringLiteral("%1 Seiten").arg(m_pages.size()));
    }
}

void PrintPreviewDialog::paint_pages(QPrinter& printer)
{
    if (m_pages.isEmpty() || m_drawn_width <= 0)
        return;

    QPainter painter;
    if (!painter.begin(&printer))
        return;
    painter.setRenderHint(QPainter::SmoothPixmapTransform);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setRenderHint(QPainter::TextAntialiasing);

    auto resolution = printer.resolution();
    auto layout = printer.pageLayout();
    auto paper = layout.fullRectPixels(resolution);
    // With the full page, paintRectPixels() is the whole paper, so the margins are taken off here.
    auto content = paper.marginsRemoved(layout.marginsPixels(resolution));
    // With the full page, the painter starts at the paper's corner. The pages are as wide as the content, and are made
    // smaller where the paper is too short for them, such as across.
    auto scale = qMin(static_cast<qreal>(content.width()) / m_drawn_width, static_cast<qreal>(content.height()) / m_drawn_page_height);

    auto font = painter.font();
    font.setPointSizeF(8);
    painter.setFont(font);
    auto date = QLocale().toString(QDateTime::currentDateTime(), QStringLiteral("dd.MM.yyyy, HH:mm"));
    auto header_baseline = paper.top() + (content.top() - paper.top()) / 2.0;
    auto footer_top = content.bottom() + (paper.height() - content.bottom()) / 2.0;
    auto line_height = painter.fontMetrics().height();

    for (int index = 0; index < m_pages.size(); ++index) {
        if (index > 0 && !printer.newPage())
            break;
        auto const& page = m_pages[index];
        auto page_scale = scale * m_drawn_width / page.width();
        QRectF target { static_cast<qreal>(content.left()), static_cast<qreal>(content.top()), page.width() * page_scale, page.height() * page_scale };
        painter.drawImage(target, page);

        if (m_headers_and_footers->isChecked()) {
            painter.setPen(QColor { 0x44, 0x44, 0x44 });
            auto width = content.width();
            QRectF header { static_cast<qreal>(content.left()), header_baseline - line_height / 2.0, static_cast<qreal>(width), static_cast<qreal>(line_height) };
            QRectF footer { static_cast<qreal>(content.left()), footer_top - line_height / 2.0, static_cast<qreal>(width), static_cast<qreal>(line_height) };
            painter.drawText(header, Qt::AlignLeft | Qt::AlignVCenter, date);
            auto title = painter.fontMetrics().elidedText(m_title, Qt::ElideRight, width * 6 / 10);
            painter.drawText(header, Qt::AlignHCenter | Qt::AlignVCenter, title);
            auto page_number = QStringLiteral("%1/%2").arg(index + 1).arg(m_pages.size());
            auto url = painter.fontMetrics().elidedText(m_url, Qt::ElideMiddle, width * 8 / 10);
            painter.drawText(footer, Qt::AlignLeft | Qt::AlignVCenter, url);
            painter.drawText(footer, Qt::AlignRight | Qt::AlignVCenter, page_number);
        }
    }
    painter.end();
}

void PrintPreviewDialog::print_with_system_dialog()
{
    QPrinter printer { QPrinter::HighResolution };
    printer.setPageLayout(page_layout());
    printer.setFullPage(true);
    printer.setDocName(m_title.isEmpty() ? QStringLiteral("Dumango Browser") : m_title);
    printer.setFromTo(0, 0);

    QPrintDialog dialog { &printer, this };
    dialog.setWindowTitle(QStringLiteral("Drucken"));
    dialog.setOption(QAbstractPrintDialog::PrintToFile, true);
    dialog.setOption(QAbstractPrintDialog::PrintSelection, false);
    dialog.setOption(QAbstractPrintDialog::PrintPageRange, false);
    dialog.setOption(QAbstractPrintDialog::PrintCurrentPage, false);
    if (dialog.exec() != QDialog::Accepted)
        return;
    printer.setFullPage(true);
    paint_pages(printer);
    accept();
}

// A file name from the page's title, without what file systems refuse.
static QString file_name_for_title(QString const& title)
{
    auto name = title.trimmed();
    static QString const refused = QStringLiteral("\\/:*?\"<>|");
    for (auto& character : name) {
        if (refused.contains(character) || character.unicode() < 0x20)
            character = QLatin1Char('_');
    }
    name = name.left(120).trimmed();
    if (name.isEmpty() || name.startsWith(QLatin1Char('.')))
        name = QStringLiteral("Seite");
    // The title of a PDF document is often its file name already.
    if (name.endsWith(QStringLiteral(".pdf"), Qt::CaseInsensitive))
        return name;
    return name + QStringLiteral(".pdf");
}

void PrintPreviewDialog::save_as_pdf()
{
    auto directory = QStandardPaths::writableLocation(QStandardPaths::DownloadLocation);
    if (directory.isEmpty())
        directory = QDir::homePath();
    auto path = QFileDialog::getSaveFileName(this, QStringLiteral("Als PDF speichern"), QDir(directory).filePath(file_name_for_title(m_title)), QStringLiteral("PDF-Dokumente (*.pdf)"));
    if (path.isEmpty())
        return;
    if (!path.endsWith(QStringLiteral(".pdf"), Qt::CaseInsensitive))
        path += QStringLiteral(".pdf");

    QPrinter printer { QPrinter::HighResolution };
    printer.setOutputFormat(QPrinter::PdfFormat);
    printer.setOutputFileName(path);
    printer.setPageLayout(page_layout());
    printer.setFullPage(true);
    printer.setDocName(m_title);
    printer.setCreator(QStringLiteral("Dumango Browser"));
    paint_pages(printer);

    if (!QFileInfo::exists(path)) {
        QMessageBox::warning(this, QStringLiteral("Als PDF speichern"), QStringLiteral("Die PDF-Datei konnte nicht gespeichert werden."));
        return;
    }
    accept();
}

}
