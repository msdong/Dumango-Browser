/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <QDialog>
#include <QImage>
#include <QPageLayout>
#include <QSize>
#include <QString>
#include <QVector>

class QCheckBox;
class QLabel;
class QPrintPreviewWidget;
class QPrinter;
class QPushButton;
class QTimer;

namespace Ladybird {

// The print preview of a page: the pages the page was laid out in for printing, which the user prints with the
// system's print dialog or saves as a PDF.
class PrintPreviewDialog final : public QDialog {
public:
    PrintPreviewDialog(QWidget* parent, QString const& title, QString const& url);

    // What the pages are laid out for: the size of a page's content in CSS pixels, and the scale they are drawn at.
    static QPageLayout page_layout();
    static QSize page_content_size_in_css_pixels();
    static constexpr double render_scale = 2.0;

    // A page as it was drawn, of which only the rows from content_top that are content_height rows tall are the page.
    void add_page(QImage const& bitmap, int content_top, int content_height, int page_index, int page_count);
    void finish(bool success);

private:
    void paint_pages(QPrinter&);
    void print_with_system_dialog();
    void save_as_pdf();
    void update_status();

    QString m_title;
    QString m_url;
    QVector<QImage> m_pages;
    int m_page_count { 0 };
    bool m_finished { false };
    // The width of the pages as they were drawn, which is the width of the content of a printed page.
    int m_drawn_width { 0 };
    int m_drawn_page_height { 0 };

    QLabel* m_status { nullptr };
    QCheckBox* m_headers_and_footers { nullptr };
    QPrintPreviewWidget* m_preview { nullptr };
    QPrinter* m_preview_printer { nullptr };
    QPushButton* m_print_button { nullptr };
    QPushButton* m_pdf_button { nullptr };
    QTimer* m_preview_update_timer { nullptr };
};

}
