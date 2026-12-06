/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/kmalloc.h>
#include <UI/Qt/Popover.h>

#include <QImage>
#include <QString>

class QLabel;
class QPushButton;

namespace Ladybird {

// A QR code of the page's address, for opening the page on a phone. It is made on this device; nothing is sent.
class QRCodePopover final : public Popover {
public:
    AK_ALLOC_WITH_KMALLOC;

    explicit QRCodePopover(QWidget* parent);

    // Fails for an address too long for a QR code.
    bool set_address(QString const& address, QString const& title);
    void update_chrome_style(QPalette const&);

    // The code as an image, with the light border scanners need, each module the given number of pixels wide.
    static QImage render(QString const& text, int module_pixels);

private:
    void copy_image();
    void save_image();

    QLabel* m_code { nullptr };
    QLabel* m_address { nullptr };
    QPushButton* m_copy_button { nullptr };
    QString m_text;
    QString m_title;
};

}
