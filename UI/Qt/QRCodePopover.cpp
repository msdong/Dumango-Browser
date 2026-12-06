/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <LibWebView/QRCode.h>
#include <UI/Qt/ChromeStyle.h>
#include <UI/Qt/QRCodePopover.h>

#include <QClipboard>
#include <QDir>
#include <QFileDialog>
#include <QFrame>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QLabel>
#include <QPainter>
#include <QPointer>
#include <QPushButton>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QTimer>
#include <QVBoxLayout>

namespace Ladybird {

static constexpr int POPOVER_WIDTH = 280;
static constexpr int CODE_SIZE = 216;
// Scanners need a light border of four modules around the code.
static constexpr int QUIET_ZONE_MODULES = 4;

QImage QRCodePopover::render(QString const& text, int module_pixels)
{
    auto bytes = text.toUtf8();
    auto code = WebView::QRCode::encode(ReadonlyBytes { reinterpret_cast<u8 const*>(bytes.constData()), static_cast<size_t>(bytes.size()) });
    if (!code.has_value())
        return {};

    auto modules = code->size() + 2 * QUIET_ZONE_MODULES;
    QImage image(modules * module_pixels, modules * module_pixels, QImage::Format_RGB32);
    // NB: Dark modules on a white ground, whatever the theme: scanners read that best.
    image.fill(Qt::white);
    QPainter painter(&image);
    painter.setPen(Qt::NoPen);
    painter.setBrush(Qt::black);
    for (int y = 0; y < code->size(); ++y) {
        for (int x = 0; x < code->size(); ++x) {
            if (code->module(x, y))
                painter.drawRect((x + QUIET_ZONE_MODULES) * module_pixels, (y + QUIET_ZONE_MODULES) * module_pixels, module_pixels, module_pixels);
        }
    }
    return image;
}

QRCodePopover::QRCodePopover(QWidget* parent)
    : Popover(parent)
{
    card().setObjectName("LadybirdMessagePopover");
    card().setFixedWidth(POPOVER_WIDTH);

    auto* layout = new QVBoxLayout(&card());
    layout->setContentsMargins(16, 16, 16, 16);
    layout->setSpacing(10);

    auto* title = new QLabel(QStringLiteral("Seite auf dem Smartphone öffnen"), &card());
    title->setObjectName("LadybirdMessagePopoverTitle");
    title->setWordWrap(true);
    layout->addWidget(title);

    auto* hint = new QLabel(QStringLiteral("Scanne den Code mit der Kamera."), &card());
    hint->setObjectName("LadybirdMessagePopoverBody");
    hint->setWordWrap(true);
    layout->addWidget(hint);

    m_code = new QLabel(&card());
    m_code->setObjectName("LadybirdQRCodeImage");
    m_code->setFixedSize(CODE_SIZE, CODE_SIZE);
    m_code->setAlignment(Qt::AlignCenter);
    m_code->setAccessibleName(QStringLiteral("QR-Code der Seitenadresse"));
    layout->addWidget(m_code, 0, Qt::AlignHCenter);

    m_address = new QLabel(&card());
    m_address->setObjectName("LadybirdMessagePopoverBody");
    m_address->setAlignment(Qt::AlignHCenter);
    m_address->setTextInteractionFlags(Qt::TextSelectableByMouse);
    layout->addWidget(m_address);

    auto* buttons = new QHBoxLayout;
    buttons->setSpacing(8);
    buttons->addStretch();
    m_copy_button = new QPushButton(QStringLiteral("Bild kopieren"), &card());
    m_copy_button->setObjectName("LadybirdMessagePopoverDismissButton");
    m_copy_button->setAttribute(Qt::WA_LayoutUsesWidgetRect);
    m_copy_button->setFocusPolicy(Qt::NoFocus);
    connect(m_copy_button, &QPushButton::clicked, this, [this] { copy_image(); });
    buttons->addWidget(m_copy_button);

    auto* save_button = new QPushButton(QStringLiteral("Speichern…"), &card());
    save_button->setObjectName("LadybirdMessagePopoverAcceptButton");
    save_button->setAttribute(Qt::WA_LayoutUsesWidgetRect);
    save_button->setDefault(true);
    connect(save_button, &QPushButton::clicked, this, [this] { save_image(); });
    buttons->addWidget(save_button);
    layout->addLayout(buttons);
}

bool QRCodePopover::set_address(QString const& address, QString const& title)
{
    auto image = render(address, 8);
    if (image.isNull())
        return false;
    m_text = address;
    m_title = title;
    auto ratio = devicePixelRatioF();
    auto pixmap = QPixmap::fromImage(image.scaled(QSize(CODE_SIZE, CODE_SIZE) * ratio, Qt::KeepAspectRatio, Qt::FastTransformation));
    pixmap.setDevicePixelRatio(ratio);
    m_code->setPixmap(pixmap);
    m_address->setText(m_address->fontMetrics().elidedText(address, Qt::ElideMiddle, POPOVER_WIDTH - 32));
    m_address->setToolTip(address);
    m_copy_button->setText(QStringLiteral("Bild kopieren"));
    return true;
}

void QRCodePopover::update_chrome_style(QPalette const& palette)
{
    setPalette(palette);
    setStyleSheet(ChromeStyle::message_popover_style_sheet(palette) + QStringLiteral("QLabel#LadybirdQRCodeImage { background: #ffffff; border-radius: 8px; }"));
}

void QRCodePopover::copy_image()
{
    QGuiApplication::clipboard()->setImage(render(m_text, 8));
    m_copy_button->setText(QStringLiteral("Kopiert"));
    QTimer::singleShot(1500, m_copy_button, [button = QPointer<QPushButton>(m_copy_button)] {
        if (button)
            button->setText(QStringLiteral("Bild kopieren"));
    });
}

void QRCodePopover::save_image()
{
    // NB: The file is named after the page, without characters that file systems refuse.
    auto name = m_title.trimmed();
    name.replace(QRegularExpression(QStringLiteral("[\\\\/:*?\"<>|\\x00-\\x1f]")), QStringLiteral(" "));
    name = name.simplified().left(80);
    if (name.isEmpty())
        name = QStringLiteral("QR-Code");
    auto directory = QStandardPaths::writableLocation(QStandardPaths::PicturesLocation);
    auto suggested = QDir(directory).filePath(QStringLiteral("%1 QR-Code.png").arg(name));
    QPointer<QRCodePopover> self = this;
    hide();
    auto path = QFileDialog::getSaveFileName(parentWidget(), QStringLiteral("QR-Code speichern"), suggested, QStringLiteral("PNG-Bild (*.png)"));
    if (!self || path.isEmpty())
        return;
    if (!path.endsWith(QStringLiteral(".png"), Qt::CaseInsensitive))
        path += QStringLiteral(".png");
    render(m_text, 12).save(path, "PNG");
}

}
