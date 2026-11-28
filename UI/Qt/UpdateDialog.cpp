/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <UI/Qt/ChromeStyle.h>
#include <UI/Qt/Theme.h>
#include <UI/Qt/UpdateDialog.h>

#include <QHBoxLayout>
#include <QLabel>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QVBoxLayout>

namespace Ladybird {

static QColor color_for(UpdateDialog::Kind kind)
{
    switch (kind) {
    case UpdateDialog::Kind::UpToDate:
        return QColor(0x1e, 0x9e, 0x5a);
    case UpdateDialog::Kind::UpdateAvailable:
        return QColor(0x25, 0x6e, 0xf4);
    case UpdateDialog::Kind::Information:
        return QColor(0x6b, 0x72, 0x80);
    case UpdateDialog::Kind::Failed:
        return QColor(0xd9, 0x3a, 0x3a);
    }
    VERIFY_NOT_REACHED();
}

// The symbol is drawn rather than taken from an icon theme, so that it looks the same on every system.
class UpdateSymbol final : public QWidget {
public:
    UpdateSymbol(UpdateDialog::Kind kind, QWidget* parent)
        : QWidget(parent)
        , m_kind(kind)
    {
        setFixedSize(56, 56);
    }

private:
    virtual void paintEvent(QPaintEvent*) override
    {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        auto color = color_for(m_kind);
        auto tint = color;
        tint.setAlphaF(ChromeStyle::is_dark(palette()) ? 0.24 : 0.13);
        painter.setPen(Qt::NoPen);
        painter.setBrush(tint);
        painter.drawEllipse(rect());

        QPen pen(color, 3.2, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
        painter.setPen(pen);
        painter.setBrush(Qt::NoBrush);
        QPointF center = QRectF(rect()).center();
        switch (m_kind) {
        case UpdateDialog::Kind::UpToDate: {
            QPainterPath check;
            check.moveTo(center + QPointF(-10, 1));
            check.lineTo(center + QPointF(-3, 8));
            check.lineTo(center + QPointF(11, -7));
            painter.drawPath(check);
            break;
        }
        case UpdateDialog::Kind::UpdateAvailable: {
            painter.drawLine(center + QPointF(0, -11), center + QPointF(0, 6));
            QPainterPath head;
            head.moveTo(center + QPointF(-7, -1));
            head.lineTo(center + QPointF(0, 6));
            head.lineTo(center + QPointF(7, -1));
            painter.drawPath(head);
            painter.drawLine(center + QPointF(-10, 12), center + QPointF(10, 12));
            break;
        }
        case UpdateDialog::Kind::Information:
            painter.drawLine(center + QPointF(0, -2), center + QPointF(0, 10));
            painter.setPen(Qt::NoPen);
            painter.setBrush(color);
            painter.drawEllipse(center + QPointF(0, -9), 2.2, 2.2);
            break;
        case UpdateDialog::Kind::Failed:
            painter.drawLine(center + QPointF(0, -10), center + QPointF(0, 3));
            painter.setPen(Qt::NoPen);
            painter.setBrush(color);
            painter.drawEllipse(center + QPointF(0, 10), 2.2, 2.2);
            break;
        }
    }

    UpdateDialog::Kind m_kind;
};

void UpdateDialog::show(QWidget* parent, Kind kind, QString const& title, QString const& text, QString const& versions, Vector<Button> buttons)
{
    auto* dialog = new UpdateDialog(parent, kind, title, text, versions, AK::move(buttons));
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->open();
}

UpdateDialog::UpdateDialog(QWidget* parent, Kind kind, QString const& title, QString const& text, QString const& versions, Vector<Button> buttons)
    : QDialog(parent)
{
    setWindowTitle(QStringLiteral("Dumango Browser"));
    setModal(true);
    setObjectName("LadybirdUpdateDialog");

    auto palette = parent ? Theme::chrome_palette(*parent) : this->palette();
    setPalette(palette);
    auto accent = color_for(kind);
    auto chip = accent;
    chip.setAlphaF(ChromeStyle::is_dark(palette) ? 0.22 : 0.10);
    auto primary = kind == Kind::Failed || kind == Kind::Information ? ChromeStyle::chrome_accent() : accent;
    setStyleSheet(QStringLiteral(R"(
QDialog#LadybirdUpdateDialog { background: %1; }
QLabel#LadybirdUpdateTitle { font-size: 17px; font-weight: 600; color: %2; }
QLabel#LadybirdUpdateText { font-size: 13px; color: %3; }
QLabel#LadybirdUpdateVersions { font-size: 12px; font-weight: 600; color: %4; background: %5; border-radius: 10px; padding: 3px 10px; }
QPushButton { min-height: 30px; padding: 0 16px; border-radius: 8px; font-size: 13px; border: 1px solid %6; background: %7; color: %2; }
QPushButton:hover { background: %8; }
QPushButton#LadybirdUpdatePrimary { border: none; background: %9; color: white; font-weight: 600; }
QPushButton#LadybirdUpdatePrimary:hover { background: %10; }
)")
                      .arg(ChromeStyle::style_sheet_color(ChromeStyle::chrome_surface(palette)),
                          ChromeStyle::style_sheet_color(ChromeStyle::chrome_text(palette)),
                          ChromeStyle::style_sheet_color(ChromeStyle::chrome_muted_text(palette)),
                          ChromeStyle::style_sheet_color(accent),
                          ChromeStyle::style_sheet_color(chip),
                          ChromeStyle::style_sheet_color(ChromeStyle::chrome_control_border(palette)),
                          ChromeStyle::style_sheet_color(ChromeStyle::chrome_surface(palette)),
                          ChromeStyle::style_sheet_color(ChromeStyle::chrome_surface_hover(palette)),
                          ChromeStyle::style_sheet_color(primary))
                      .arg(ChromeStyle::style_sheet_color(primary.darker(112))));

    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(28, 26, 28, 20);
    layout->setSpacing(0);

    auto* symbol = new UpdateSymbol(kind, this);
    layout->addWidget(symbol, 0, Qt::AlignHCenter);
    layout->addSpacing(14);

    auto* title_label = new QLabel(title, this);
    title_label->setObjectName("LadybirdUpdateTitle");
    title_label->setAlignment(Qt::AlignHCenter);
    title_label->setTextFormat(Qt::PlainText);
    layout->addWidget(title_label);
    layout->addSpacing(6);

    auto* text_label = new QLabel(text, this);
    text_label->setObjectName("LadybirdUpdateText");
    text_label->setAlignment(Qt::AlignHCenter);
    text_label->setTextFormat(Qt::PlainText);
    text_label->setWordWrap(true);
    text_label->setMinimumWidth(380);
    layout->addWidget(text_label);

    if (!versions.isEmpty()) {
        layout->addSpacing(12);
        auto* versions_label = new QLabel(versions, this);
        versions_label->setObjectName("LadybirdUpdateVersions");
        versions_label->setTextFormat(Qt::PlainText);
        layout->addWidget(versions_label, 0, Qt::AlignHCenter);
    }

    layout->addSpacing(22);
    auto* button_row = new QHBoxLayout;
    button_row->setSpacing(8);
    button_row->addStretch(1);
    for (auto& button : buttons) {
        auto* push_button = new QPushButton(button.text, this);
        push_button->setCursor(Qt::PointingHandCursor);
        if (button.primary) {
            push_button->setObjectName("LadybirdUpdatePrimary");
            push_button->setDefault(true);
        }
        QObject::connect(push_button, &QPushButton::clicked, this, [this, on_click = AK::move(button.on_click)] {
            accept();
            if (on_click)
                on_click();
        });
        button_row->addWidget(push_button);
    }
    button_row->addStretch(1);
    layout->addLayout(button_row);
    layout->setSizeConstraint(QLayout::SetFixedSize);
}

}
