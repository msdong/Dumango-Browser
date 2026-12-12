/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <UI/Qt/ChromeStyle.h>
#include <UI/Qt/ModernDialog.h>
#include <UI/Qt/StringUtils.h>
#include <UI/Qt/SystemAppearance.h>
#include <UI/Qt/Theme.h>

#include <QAbstractButton>
#include <QFontMetricsF>
#include <QPixmap>
#include <QAction>
#include <QApplication>
#include <QLineEdit>
#include <QLinearGradient>
#include <QIcon>
#include <QHBoxLayout>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPen>
#include <QProgressBar>
#include <QPushButton>
#include <QVBoxLayout>
#include <QVariantAnimation>
#include <QWindow>

namespace Ladybird {

static QColor color_for(ModernDialog::Symbol symbol)
{
    switch (symbol) {
    case ModernDialog::Symbol::Success:
        return QColor(0x1e, 0x9e, 0x5a);
    case ModernDialog::Symbol::Download:
        return QColor(0x25, 0x6e, 0xf4);
    case ModernDialog::Symbol::Information:
        return QColor(0x6b, 0x72, 0x80);
    case ModernDialog::Symbol::Failed:
        return QColor(0xd9, 0x3a, 0x3a);
    case ModernDialog::Symbol::Passkey:
        return QColor(0x7c, 0x4d, 0xdb);
    case ModernDialog::Symbol::Lock:
        return QColor(0x5b, 0x5b, 0xd6);
    case ModernDialog::Symbol::Bank:
    case ModernDialog::Symbol::BankingWindow:
        return QColor(0x16, 0x9a, 0x5a);
    case ModernDialog::Symbol::PrivateWindow:
        return QColor(0x7c, 0x4d, 0xdb);
    case ModernDialog::Symbol::Continue:
    case ModernDialog::Symbol::Clock:
        return QColor(0x6b, 0x72, 0x80);
    case ModernDialog::Symbol::SecurityKey:
        return QColor(0x0f, 0x92, 0x8c);
    case ModernDialog::Symbol::Phishing:
        return QColor(0xe0, 0x5a, 0x2b);
    }
    VERIFY_NOT_REACHED();
}

// NB: The symbols are drawn rather than taken from an icon theme, so that they look the same on every system.
// The title bar of a dialog about the browser itself, which draws it instead of the window manager: the browser's logo
// and name in its middle, and a button that closes the dialog. Dragging it moves the dialog.
class DialogTitleBar final : public QWidget {
public:
    using QWidget::QWidget;

private:
    virtual void mousePressEvent(QMouseEvent* event) override
    {
        if (event->button() == Qt::LeftButton && window()->windowHandle())
            window()->windowHandle()->startSystemMove();
        QWidget::mousePressEvent(event);
    }
};

// A soft ring that turns while the browser waits on something, in the accent color. With reduced motion, three dots stand
// still in its place.
class BusySpinner final : public QWidget {
public:
    explicit BusySpinner(QWidget* parent)
        : QWidget(parent)
    {
        setFixedSize(30, 30);
        setAccessibleName(QStringLiteral("Wird geladen"));
        m_animation = new QVariantAnimation(this);
        m_animation->setStartValue(0.0);
        m_animation->setEndValue(360.0);
        m_animation->setDuration(1100);
        m_animation->setLoopCount(-1);
        QObject::connect(m_animation, &QVariantAnimation::valueChanged, this, [this](QVariant const& value) {
            m_angle = value.toDouble();
            update();
        });
        update_animation();
        QObject::connect(&SystemAppearance::the(), &SystemAppearance::reduced_motion_changed, this, [this] { update_animation(); });
    }

private:
    void update_animation()
    {
        if (SystemAppearance::prefers_reduced_motion())
            m_animation->stop();
        else if (m_animation->state() != QAbstractAnimation::Running)
            m_animation->start();
        update();
    }

    virtual void paintEvent(QPaintEvent*) override
    {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        auto accent = ChromeStyle::chrome_accent();
        if (SystemAppearance::prefers_reduced_motion()) {
            painter.setPen(Qt::NoPen);
            for (int i = 0; i < 3; ++i) {
                auto dot = accent;
                dot.setAlphaF(0.45 + 0.2 * i);
                painter.setBrush(dot);
                painter.drawEllipse(QPointF(7 + 8 * i, 15), 2.6, 2.6);
            }
            return;
        }
        auto track = accent;
        track.setAlphaF(0.16);
        QRectF ring(4, 4, 22, 22);
        painter.setPen(QPen(track, 3));
        painter.drawEllipse(ring);
        QPen arc(accent, 3);
        arc.setCapStyle(Qt::RoundCap);
        painter.setPen(arc);
        // Qt counts angles in sixteenths of a degree, counterclockwise from three o'clock.
        painter.drawArc(ring, static_cast<int>(-m_angle * 16), 100 * 16);
    }

    QVariantAnimation* m_animation { nullptr };
    double m_angle { 0 };
};

// Draws the line symbol of a dialog or of one of its options, centered on center, scaled from its size in a 56 pixel
// circle.
static void draw_glyph(QPainter& painter, ModernDialog::Symbol symbol, QPointF center, qreal scale, QColor const& color)
{
    painter.save();
    painter.translate(center);
    painter.scale(scale, scale);
    center = QPointF(0, 0);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(QPen(color, 3.2, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    painter.setBrush(Qt::NoBrush);
    auto dot = [&](QPointF position, qreal radius) {
        painter.save();
        painter.setPen(Qt::NoPen);
        painter.setBrush(color);
        painter.drawEllipse(position, radius, radius);
        painter.restore();
    };
    switch (symbol) {
    case ModernDialog::Symbol::Success: {
        QPainterPath check;
        check.moveTo(center + QPointF(-10, 1));
        check.lineTo(center + QPointF(-3, 8));
        check.lineTo(center + QPointF(11, -7));
        painter.drawPath(check);
        break;
    }
    case ModernDialog::Symbol::Download: {
        painter.drawLine(center + QPointF(0, -11), center + QPointF(0, 6));
        QPainterPath head;
        head.moveTo(center + QPointF(-7, -1));
        head.lineTo(center + QPointF(0, 6));
        head.lineTo(center + QPointF(7, -1));
        painter.drawPath(head);
        painter.drawLine(center + QPointF(-10, 12), center + QPointF(10, 12));
        break;
    }
    case ModernDialog::Symbol::Information:
        painter.drawLine(center + QPointF(0, -2), center + QPointF(0, 10));
        dot(center + QPointF(0, -9), 2.2);
        break;
    case ModernDialog::Symbol::Failed:
        painter.drawLine(center + QPointF(0, -10), center + QPointF(0, 3));
        dot(center + QPointF(0, 10), 2.2);
        break;
    case ModernDialog::Symbol::Passkey: {
        // A key: a ring and a shaft with two teeth.
        painter.drawEllipse(center + QPointF(-6, -5), 6.5, 6.5);
        painter.drawLine(center + QPointF(-1.5, -0.5), center + QPointF(11, 12));
        painter.drawLine(center + QPointF(5, 6), center + QPointF(8.5, 2.5));
        painter.drawLine(center + QPointF(8.5, 9.5), center + QPointF(12, 6));
        break;
    }
    case ModernDialog::Symbol::Lock: {
        QPainterPath shackle;
        shackle.moveTo(center + QPointF(-7, -2));
        shackle.lineTo(center + QPointF(-7, -6));
        shackle.arcTo(QRectF(center + QPointF(-7, -13), QSizeF(14, 14)), 180, -180);
        shackle.lineTo(center + QPointF(7, -2));
        painter.drawPath(shackle);
        painter.drawRoundedRect(QRectF(center + QPointF(-11, -2), QSizeF(22, 16)), 4, 4);
        dot(center + QPointF(0, 6), 2.2);
        break;
    }
    case ModernDialog::Symbol::SecurityKey: {
        // A USB security key with its touch spot.
        painter.drawRoundedRect(QRectF(center + QPointF(-7, -12), QSizeF(14, 20)), 4, 4);
        painter.drawRect(QRectF(center + QPointF(-4, 8), QSizeF(8, 5)));
        dot(center + QPointF(0, -3), 3);
        break;
    }
    case ModernDialog::Symbol::Phishing: {
        // A shield with an exclamation mark.
        QPainterPath shield;
        shield.moveTo(center + QPointF(0, -13));
        shield.lineTo(center + QPointF(11, -9));
        shield.cubicTo(center + QPointF(11, 3), center + QPointF(6, 10), center + QPointF(0, 14));
        shield.cubicTo(center + QPointF(-6, 10), center + QPointF(-11, 3), center + QPointF(-11, -9));
        shield.closeSubpath();
        painter.drawPath(shield);
        painter.setPen(QPen(color, 2.8, Qt::SolidLine, Qt::RoundCap));
        painter.drawLine(center + QPointF(0, -6), center + QPointF(0, 2));
        dot(center + QPointF(0, 7), 1.9);
        break;
    }
    case ModernDialog::Symbol::Bank: {
        // A bank: a pediment over three columns on a base.
        QPainterPath roof;
        roof.moveTo(center + QPointF(-13, -5));
        roof.lineTo(center + QPointF(0, -13));
        roof.lineTo(center + QPointF(13, -5));
        roof.closeSubpath();
        painter.drawPath(roof);
        for (qreal x : { -8.0, 0.0, 8.0 })
            painter.drawLine(center + QPointF(x, -1), center + QPointF(x, 8));
        painter.drawLine(center + QPointF(-13, 12), center + QPointF(13, 12));
        break;
    }
    case ModernDialog::Symbol::BankingWindow: {
        // A shield with a check mark: the walled-off banking window.
        QPainterPath shield;
        shield.moveTo(center + QPointF(0, -13));
        shield.lineTo(center + QPointF(11, -9));
        shield.cubicTo(center + QPointF(11, 3), center + QPointF(6, 10), center + QPointF(0, 14));
        shield.cubicTo(center + QPointF(-6, 10), center + QPointF(-11, 3), center + QPointF(-11, -9));
        shield.closeSubpath();
        painter.drawPath(shield);
        QPainterPath check;
        check.moveTo(center + QPointF(-5, 0));
        check.lineTo(center + QPointF(-1, 4));
        check.lineTo(center + QPointF(6, -4));
        painter.drawPath(check);
        break;
    }
    case ModernDialog::Symbol::PrivateWindow: {
        // A hat and glasses, as private windows are drawn.
        QPainterPath hat;
        hat.moveTo(center + QPointF(-9, -3));
        hat.lineTo(center + QPointF(-6, -12));
        hat.lineTo(center + QPointF(6, -12));
        hat.lineTo(center + QPointF(9, -3));
        painter.drawPath(hat);
        painter.drawLine(center + QPointF(-14, -3), center + QPointF(14, -3));
        painter.drawEllipse(center + QPointF(-6, 7), 4.5, 4.5);
        painter.drawEllipse(center + QPointF(6, 7), 4.5, 4.5);
        painter.drawLine(center + QPointF(-1.5, 6), center + QPointF(1.5, 6));
        break;
    }
    case ModernDialog::Symbol::Continue: {
        painter.drawLine(center + QPointF(-11, 0), center + QPointF(10, 0));
        QPainterPath head;
        head.moveTo(center + QPointF(3, -7));
        head.lineTo(center + QPointF(10, 0));
        head.lineTo(center + QPointF(3, 7));
        painter.drawPath(head);
        break;
    }
    case ModernDialog::Symbol::Clock: {
        painter.drawEllipse(center, 12, 12);
        painter.drawLine(center, center + QPointF(0, -7));
        painter.drawLine(center, center + QPointF(5, 3));
        break;
    }
    }
    painter.restore();
}

// An icon of a glyph in the given color, drawn at the screen's density.
static QIcon glyph_icon(ModernDialog::Symbol symbol, QColor const& color, int size, qreal device_pixel_ratio)
{
    QPixmap pixmap(QSize(size, size) * device_pixel_ratio);
    pixmap.setDevicePixelRatio(device_pixel_ratio);
    pixmap.fill(Qt::transparent);
    QPainter painter(&pixmap);
    draw_glyph(painter, symbol, QPointF(size / 2.0, size / 2.0), size / 34.0, color);
    return QIcon(pixmap);
}

// The eye of the button that shows a password, crossed out while the password shows.
static QIcon eye_icon(QColor const& color, bool crossed, int size, qreal device_pixel_ratio)
{
    QPixmap pixmap(QSize(size, size) * device_pixel_ratio);
    pixmap.setDevicePixelRatio(device_pixel_ratio);
    pixmap.fill(Qt::transparent);
    QPainter painter(&pixmap);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(QPen(color, 1.5, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    qreal s = size;
    QPainterPath eye;
    eye.moveTo(s * 0.08, s * 0.5);
    eye.quadTo(s * 0.5, s * 0.08, s * 0.92, s * 0.5);
    eye.quadTo(s * 0.5, s * 0.92, s * 0.08, s * 0.5);
    painter.drawPath(eye);
    painter.drawEllipse(QPointF(s * 0.5, s * 0.5), s * 0.14, s * 0.14);
    if (crossed)
        painter.drawLine(QPointF(s * 0.18, s * 0.82), QPointF(s * 0.82, s * 0.18));
    return QIcon(pixmap);
}

// One of the choices of a dialog: a tinted tile with the choice's symbol, its title and a line about it.
class OptionCard final : public QAbstractButton {
public:
    OptionCard(ModernDialog::Symbol symbol, QString const& title, QString const& description, bool recommended, QColor accent, QWidget* parent)
        : QAbstractButton(parent)
        , m_symbol(symbol)
        , m_description(description)
        , m_recommended(recommended)
        , m_accent(accent)
    {
        setText(title);
        setAccessibleName(title);
        setAccessibleDescription(recommended ? QStringLiteral("Empfohlen. %1").arg(description) : description);
        setCursor(Qt::PointingHandCursor);
        setFocusPolicy(Qt::StrongFocus);
        setAttribute(Qt::WA_Hover);
        setMinimumWidth(460);
    }

    virtual QSize sizeHint() const override { return { 460, 60 }; }

private:
    virtual void paintEvent(QPaintEvent*) override
    {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        auto palette = this->palette();
        auto is_dark = ChromeStyle::is_dark(palette);
        auto bounds = QRectF(rect()).adjusted(1, 1, -1, -1);

        auto background = ChromeStyle::chrome_surface(palette);
        if (isDown())
            background = ChromeStyle::chrome_surface_hover(palette).darker(104);
        else if (underMouse())
            background = ChromeStyle::chrome_surface_hover(palette);
        auto border = ChromeStyle::chrome_control_border(palette);
        qreal border_width = 1;
        if (m_recommended) {
            auto tint = m_accent;
            tint.setAlphaF(is_dark ? 0.14 : 0.06);
            painter.setPen(Qt::NoPen);
            painter.setBrush(background);
            painter.drawRoundedRect(bounds, 10, 10);
            background = tint;
            border = m_accent;
            border.setAlphaF(0.75);
            border_width = 1.5;
        }
        if (hasFocus()) {
            border = m_accent;
            border_width = 2;
        }
        painter.setPen(QPen(border, border_width));
        painter.setBrush(background);
        painter.drawRoundedRect(bounds, 10, 10);

        // NB: The symbol keeps its own color, so that each choice is told apart at a glance.
        auto color = color_for(m_symbol);
        QRectF tile(14, (height() - 36) / 2.0, 36, 36);
        auto tile_color = color;
        tile_color.setAlphaF(is_dark ? 0.24 : 0.12);
        painter.setPen(Qt::NoPen);
        painter.setBrush(tile_color);
        painter.drawRoundedRect(tile, 9, 9);
        draw_glyph(painter, m_symbol, tile.center(), 0.6, color);

        qreal text_left = tile.right() + 14;
        qreal badge_width = 0;
        auto title_font = font();
        title_font.setWeight(QFont::DemiBold);
        if (m_recommended) {
            auto badge_font = font();
            badge_font.setPointSizeF(badge_font.pointSizeF() * 0.82);
            badge_font.setWeight(QFont::DemiBold);
            QFontMetricsF metrics(badge_font);
            auto badge_text = QStringLiteral("Empfohlen");
            badge_width = metrics.horizontalAdvance(badge_text) + 16;
            QRectF badge(width() - 14 - badge_width, 12, badge_width, metrics.height() + 4);
            auto badge_background = m_accent;
            badge_background.setAlphaF(is_dark ? 0.30 : 0.14);
            painter.setBrush(badge_background);
            painter.drawRoundedRect(badge, badge.height() / 2, badge.height() / 2);
            painter.setFont(badge_font);
            painter.setPen(is_dark ? m_accent.lighter(135) : m_accent.darker(115));
            painter.drawText(badge, Qt::AlignCenter, badge_text);
            badge_width += 8;
        }

        QFontMetricsF title_metrics(title_font);
        auto description_font = font();
        description_font.setPointSizeF(description_font.pointSizeF() * 0.92);
        QFontMetricsF description_metrics(description_font);
        qreal text_height = title_metrics.height() + 2 + description_metrics.height();
        qreal top = (height() - text_height) / 2.0;
        qreal text_width = width() - text_left - 14;

        painter.setFont(title_font);
        painter.setPen(ChromeStyle::chrome_text(palette));
        painter.drawText(QRectF(text_left, top, text_width - badge_width, title_metrics.height()), Qt::AlignLeft | Qt::AlignVCenter,
            title_metrics.elidedText(text(), Qt::ElideRight, text_width - badge_width));
        painter.setFont(description_font);
        painter.setPen(ChromeStyle::chrome_muted_text(palette));
        painter.drawText(QRectF(text_left, top + title_metrics.height() + 2, text_width, description_metrics.height()), Qt::AlignLeft | Qt::AlignVCenter,
            description_metrics.elidedText(m_description, Qt::ElideRight, text_width));
    }

    ModernDialog::Symbol m_symbol;
    QString m_description;
    bool m_recommended { false };
    QColor m_accent;
};

class DialogSymbol final : public QWidget {
public:
    DialogSymbol(ModernDialog::Symbol symbol, QWidget* parent)
        : QWidget(parent)
        , m_symbol(symbol)
    {
        setFixedSize(56, 56);
    }

private:
    virtual void paintEvent(QPaintEvent*) override
    {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        auto color = color_for(m_symbol);
        auto is_dark = ChromeStyle::is_dark(palette());
        // NB: A soft gradient from the top left and a faint ring give the symbol some depth without drawing attention.
        auto light = color;
        light.setAlphaF(is_dark ? 0.32 : 0.20);
        auto deep = color;
        deep.setAlphaF(is_dark ? 0.16 : 0.07);
        QLinearGradient gradient(QPointF(0, 0), QPointF(width(), height()));
        gradient.setColorAt(0, light);
        gradient.setColorAt(1, deep);
        auto ring = color;
        ring.setAlphaF(is_dark ? 0.35 : 0.22);
        painter.setPen(QPen(ring, 1));
        painter.setBrush(gradient);
        painter.drawEllipse(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5));
        draw_glyph(painter, m_symbol, QRectF(rect()).center(), 1.0, color);
    }

    ModernDialog::Symbol m_symbol;
};

ModernDialog::ModernDialog(QWidget* parent, Symbol symbol, QString const& title, QString const& text)
    : QDialog(parent)
{
    setWindowTitle(title);
    setModal(true);
    setObjectName("LadybirdModernDialog");

    auto palette = parent ? Theme::chrome_palette(*parent) : this->palette();
    setPalette(palette);
    auto accent = color_for(symbol);
    m_accent = accent;
    auto chip = accent;
    chip.setAlphaF(ChromeStyle::is_dark(palette) ? 0.22 : 0.10);
    auto primary = symbol == Symbol::Information ? ChromeStyle::chrome_accent() : accent;
    auto css = [](QColor const& color) { return ChromeStyle::style_sheet_color(color); };
    setStyleSheet(with_system_font_sizes(QStringLiteral(R"(
QDialog#LadybirdModernDialog { background: %1; }
QLabel#LadybirdDialogTitle { font-size: 17px; font-weight: 600; color: %2; }
QLabel#LadybirdDialogBrand { font-size: 13px; font-weight: 600; color: %2; }
QLabel#LadybirdDialogText { font-size: 13px; color: %3; }
QLabel#LadybirdDialogDetail { font-size: 12px; color: %3; }
QLabel#LadybirdDialogError { font-size: 12px; font-weight: 600; color: #d93a3a; }
QLabel#LadybirdDialogChip { font-size: 12px; font-weight: 600; color: %4; background: %5; border-radius: 10px; padding: 3px 10px; }
QLineEdit { min-height: 32px; padding: 0 10px; border-radius: 8px; border: 1px solid %6; background: %7; color: %2; font-size: 13px; }
QLineEdit:focus { border: 2px solid %4; padding: 0 9px; }
QListWidget { border-radius: 8px; border: 1px solid %6; background: %7; color: %2; padding: 4px; font-size: 13px; }
QListWidget::item { padding: 6px 8px; border-radius: 6px; }
QListWidget::item:selected { background: %5; color: %2; }
QComboBox { min-height: 32px; padding: 0 10px; border-radius: 8px; border: 1px solid %6; background: %7; color: %2; font-size: 13px; }
QComboBox:focus { border: 2px solid %4; padding: 0 9px; }
QComboBox::drop-down { border: none; width: 26px; subcontrol-origin: padding; subcontrol-position: center right; }
QComboBox::down-arrow { image: url(:/Icons/dialog-chevron-down.png); width: 12px; height: 12px; }
QComboBox QAbstractItemView { border: 1px solid %6; border-radius: 8px; background: %7; color: %2; padding: 4px; selection-background-color: %5; selection-color: %2; outline: none; }
QLabel#LadybirdDialogSection { font-size: 12px; font-weight: 600; color: %2; }
QPushButton { min-height: 30px; padding: 0 16px; border-radius: 8px; font-size: 13px; border: 1px solid %6; background: %7; color: %2; }
QPushButton:hover { background: %8; }
QPushButton#LadybirdDialogPrimary { border: none; background: %9; color: white; font-weight: 600; }
QPushButton#LadybirdDialogPrimary:hover { background: %10; }
QPushButton#LadybirdDialogDestructive { color: #d93a3a; }
QPushButton#LadybirdDialogLink { border: none; background: transparent; color: %3; padding: 0 6px; }
QPushButton#LadybirdDialogLink:hover { color: %2; text-decoration: underline; background: transparent; }
QLineEdit#LadybirdDialogSecret { min-height: 38px; border-radius: 10px; font-size: 14px; }
)")
                      .arg(css(ChromeStyle::chrome_surface(palette)), css(ChromeStyle::chrome_text(palette)), css(ChromeStyle::chrome_muted_text(palette)),
                          css(accent), css(chip), css(ChromeStyle::chrome_control_border(palette)), css(ChromeStyle::chrome_surface(palette)),
                          css(ChromeStyle::chrome_surface_hover(palette)), css(primary))
                      .arg(css(primary.darker(112)))));

    // NB: The outer layout holds the body, and above it the header with the browser's name where a dialog shows one,
    //     which reaches closer to the dialog's edge than the body does.
    m_outer = new QVBoxLayout(this);
    m_outer->setContentsMargins(0, 0, 0, 0);
    m_outer->setSpacing(0);
    m_outer->setSizeConstraint(QLayout::SetFixedSize);
    auto* layout = new QVBoxLayout;
    layout->setContentsMargins(28, 26, 28, 26);
    layout->setSpacing(0);
    m_outer->addLayout(layout);
    m_body = layout;

    layout->addWidget(new DialogSymbol(symbol, this), 0, Qt::AlignHCenter);
    layout->addSpacing(14);

    auto* title_label = new QLabel(title, this);
    title_label->setObjectName("LadybirdDialogTitle");
    title_label->setAlignment(Qt::AlignHCenter);
    title_label->setTextFormat(Qt::PlainText);
    layout->addWidget(title_label);
    layout->addSpacing(6);

    auto* text_label = new QLabel(text, this);
    text_label->setObjectName("LadybirdDialogText");
    text_label->setAlignment(Qt::AlignHCenter);
    text_label->setTextFormat(Qt::RichText);
    text_label->setWordWrap(true);
    text_label->setMinimumWidth(380);
    layout->addWidget(text_label);

    m_content = new QVBoxLayout;
    m_content->setSpacing(8);
    m_content->setContentsMargins(0, 12, 0, 0);
    layout->addLayout(m_content);

    layout->addSpacing(22);
    m_buttons = new QHBoxLayout;
    m_buttons->setSpacing(8);
    m_buttons->addStretch(1);
    m_buttons->addStretch(1);
    layout->addLayout(m_buttons);
}

void ModernDialog::paintEvent(QPaintEvent* event)
{
    if (!m_rounded) {
        QDialog::paintEvent(event);
        return;
    }
    static constexpr qreal radius = 14;
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing, true);
    auto bounds = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);
    QPainterPath surface;
    surface.addRoundedRect(bounds, radius, radius);
    painter.fillPath(surface, ChromeStyle::chrome_surface(palette()));
    auto border = ChromeStyle::chrome_control_border(palette());
    border.setAlphaF(border.alphaF() * 0.9);
    painter.setPen(QPen(border, 1));
    painter.drawPath(surface);
}

void ModernDialog::show_browser_header()
{
    static constexpr int logo_size = 18;
    static constexpr int close_size = 26;

    // NB: The dialog draws its own title bar, so the browser's name shows once, with the logo right before it.
    // NB: Its corners are rounded, so the window itself is transparent and the dialog paints its rounded surface.
    setWindowFlag(Qt::FramelessWindowHint, true);
    setAttribute(Qt::WA_TranslucentBackground, true);
    m_rounded = true;
    setStyleSheet(styleSheet() + with_system_font_sizes(QStringLiteral("QDialog#LadybirdModernDialog { background: transparent; border: none; } QPushButton#LadybirdDialogClose { min-height: 0; padding: 0; border: none; border-radius: 8px; background: transparent; font-size: 16px; }")));

    auto* title_bar = new DialogTitleBar(this);
    auto* header = new QHBoxLayout(title_bar);
    header->setContentsMargins(8, 6, 8, 0);
    header->setSpacing(8);
    // NB: A spacer as wide as the close button keeps the name in the middle.
    header->addSpacing(close_size);
    header->addStretch(1);

    // NB: The window the dialog belongs to shows the browser's logo, which the application may not have set for itself.
    auto icon = parentWidget() ? parentWidget()->window()->windowIcon() : QApplication::windowIcon();
    if (icon.isNull())
        icon = QIcon(QStringLiteral(":/Icons/ladybird.png"));
    if (!icon.isNull()) {
        auto* logo = new QLabel(title_bar);
        logo->setAccessibleName(QStringLiteral("Dumango Browser"));
        // NB: The pixmap is drawn at the screen's density, so the logo stays sharp on HiDPI screens.
        auto ratio = devicePixelRatioF();
        auto pixmap = icon.pixmap(QSize(logo_size, logo_size), ratio);
        pixmap.setDevicePixelRatio(ratio);
        logo->setPixmap(pixmap);
        logo->setFixedSize(logo_size, logo_size);
        header->addWidget(logo, 0, Qt::AlignVCenter);
        setWindowIcon(icon);
    }

    auto* name = new QLabel(QStringLiteral("Dumango Browser"), title_bar);
    name->setObjectName("LadybirdDialogBrand");
    name->setTextFormat(Qt::PlainText);
    name->setWordWrap(false);
    header->addWidget(name, 0, Qt::AlignVCenter);
    header->addStretch(1);

    auto* close = new QPushButton(QStringLiteral("×"), title_bar);
    close->setObjectName("LadybirdDialogClose");
    close->setAccessibleName(QStringLiteral("Schließen"));
    close->setToolTip(QStringLiteral("Schließen"));
    close->setFixedSize(close_size, close_size);
    close->setAutoDefault(false);
    close->setFocusPolicy(Qt::NoFocus);
    QObject::connect(close, &QPushButton::clicked, this, &QDialog::reject);
    header->addWidget(close, 0, Qt::AlignVCenter);

    m_outer->insertWidget(0, title_bar);
    // NB: The title bar takes the room above the symbol.
    m_body->setContentsMargins(28, 8, 28, 26);
}

void ModernDialog::add_chip(QString const& text)
{
    auto* label = new QLabel(text, this);
    label->setObjectName("LadybirdDialogChip");
    label->setTextFormat(Qt::PlainText);
    m_content->addWidget(label, 0, Qt::AlignHCenter);
}

void ModernDialog::add_detail(QString const& rich_text)
{
    auto* label = new QLabel(rich_text, this);
    label->setObjectName("LadybirdDialogDetail");
    label->setTextFormat(Qt::RichText);
    label->setWordWrap(true);
    label->setAlignment(Qt::AlignHCenter);
    m_content->addWidget(label);
}

void ModernDialog::add_busy_indicator()
{
    m_content->addSpacing(4);
    m_content->addWidget(new BusySpinner(this), 0, Qt::AlignHCenter);
}

void ModernDialog::add_error(QString const& text)
{
    auto* label = new QLabel(text, this);
    label->setObjectName("LadybirdDialogError");
    label->setTextFormat(Qt::PlainText);
    label->setWordWrap(true);
    label->setAlignment(Qt::AlignHCenter);
    m_content->addWidget(label);
}

QPushButton* ModernDialog::add_button(QString const& text, ButtonRole role)
{
    auto* button = new QPushButton(text, this);
    button->setCursor(Qt::PointingHandCursor);
    button->setAutoDefault(false);
    if (role == ButtonRole::Primary) {
        button->setObjectName("LadybirdDialogPrimary");
        button->setDefault(true);
    } else if (role == ButtonRole::Destructive) {
        button->setObjectName("LadybirdDialogDestructive");
    }
    // NB: The buttons sit between the two stretches, in the order they are added.
    m_buttons->insertWidget(m_buttons->count() - 1, button);
    return button;
}


QAbstractButton* ModernDialog::add_option(Symbol symbol, QString const& title, QString const& description, bool recommended)
{
    if (!m_options) {
        m_options = new QVBoxLayout;
        m_options->setSpacing(8);
        m_options->setContentsMargins(0, 6, 0, 0);
        m_content->addLayout(m_options);
    }
    auto* card = new OptionCard(symbol, title, description, recommended, m_accent, this);
    m_options->addWidget(card);
    return card;
}

QPushButton* ModernDialog::add_link_button(QString const& text)
{
    auto* button = new QPushButton(text, this);
    button->setObjectName("LadybirdDialogLink");
    button->setCursor(Qt::PointingHandCursor);
    button->setAutoDefault(false);
    // NB: It goes before the first stretch, so it stands apart on the left.
    m_buttons->insertWidget(0, button);
    return button;
}

QLineEdit* ModernDialog::add_secret_field(QString const& placeholder)
{
    auto* field = new QLineEdit(this);
    field->setObjectName("LadybirdDialogSecret");
    field->setEchoMode(QLineEdit::Password);
    field->setPlaceholderText(placeholder);
    field->setAccessibleName(placeholder);
    field->setMinimumWidth(340);
    auto ratio = devicePixelRatioF();
    auto muted = ChromeStyle::chrome_muted_text(palette());
    field->addAction(glyph_icon(Symbol::Passkey, muted, 18, ratio), QLineEdit::LeadingPosition);
    add_reveal_toggle(*field, muted, ratio);
    m_content->addWidget(field, 0, Qt::AlignHCenter);
    return field;
}

QIcon ModernDialog::symbol_icon(Symbol symbol, QColor const& color, int size, qreal device_pixel_ratio)
{
    return glyph_icon(symbol, color, size, device_pixel_ratio);
}

void ModernDialog::add_reveal_toggle(QLineEdit& field, QColor const& color, qreal ratio)
{
    auto* reveal = field.addAction(eye_icon(color, false, 18, ratio), QLineEdit::TrailingPosition);
    reveal->setToolTip(QStringLiteral("Eingabe anzeigen"));
    QObject::connect(reveal, &QAction::triggered, &field, [field = &field, reveal, color, ratio] {
        auto shows = field->echoMode() == QLineEdit::Normal;
        field->setEchoMode(shows ? QLineEdit::Password : QLineEdit::Normal);
        reveal->setIcon(eye_icon(color, !shows, 18, ratio));
        reveal->setToolTip(shows ? QStringLiteral("Eingabe anzeigen") : QStringLiteral("Eingabe verbergen"));
    });
}

void ModernDialog::add_labeled_row(Symbol symbol, QString const& text, QWidget* control)
{
    auto* row = new QHBoxLayout;
    row->setSpacing(8);
    auto* icon = new QLabel(this);
    auto ratio = devicePixelRatioF();
    icon->setPixmap(glyph_icon(symbol, ChromeStyle::chrome_muted_text(palette()), 16, ratio).pixmap(QSize(16, 16), ratio));
    auto* label = new QLabel(text, this);
    label->setObjectName("LadybirdDialogDetail");
    label->setTextFormat(Qt::PlainText);
    control->setParent(this);
    row->addStretch(1);
    row->addWidget(icon);
    row->addWidget(label);
    row->addWidget(control);
    row->addStretch(1);
    m_content->addLayout(row);
}

}
