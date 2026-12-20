/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <UI/Qt/ExtensionsMenu.h>
#include <UI/Qt/Icon.h>
#include <UI/Qt/Theme.h>

#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QPointer>
#include <QPushButton>
#include <QScrollArea>
#include <QToolButton>
#include <QVBoxLayout>

namespace Ladybird {

static constexpr int MENU_WIDTH = 300;
static constexpr int ROW_HEIGHT = 36;
static constexpr int LIST_MAX_HEIGHT = 420;

// A pinned extension shows the pin in the text color, an unpinned one in the muted color.
static QIcon pin_icon(bool pinned)
{
    auto const& panel = Theme::panel();
    return create_chrome_icon(ChromeIcon::Pin, pinned ? panel.text : panel.muted);
}

static QString css(QColor const& color)
{
    return QStringLiteral("rgba(%1, %2, %3, %4)").arg(color.red()).arg(color.green()).arg(color.blue()).arg(color.alpha());
}

static QString menu_style_sheet()
{
    auto const& panel = Theme::panel();
    return QStringLiteral(R"(
QFrame#LadybirdExtensionsMenu { color: %1; background: %2; border: 1px solid %3; border-radius: 12px; }
QFrame#LadybirdExtensionsMenu QLabel { color: %1; background: transparent; font-weight: 600; }
QFrame#LadybirdExtensionsMenu QScrollArea, QFrame#LadybirdExtensionsMenu QScrollArea > QWidget > QWidget { background: transparent; }
QPushButton#LadybirdExtensionsMenuRow { color: %1; background: transparent; border: none; border-radius: 6px; padding: 4px 8px; text-align: left; }
QToolButton#LadybirdExtensionsMenuPin { color: %1; background: transparent; border: none; border-radius: 6px; }
QPushButton#LadybirdExtensionsMenuRow:hover, QToolButton#LadybirdExtensionsMenuPin:hover { background: %4; }
QPushButton#LadybirdExtensionsMenuRow:pressed, QToolButton#LadybirdExtensionsMenuPin:pressed { background: %5; }
QPushButton#LadybirdExtensionsMenuRow:disabled { color: %6; }
QToolButton#LadybirdExtensionsMenuPin:checked { background: transparent; }
QToolButton#LadybirdExtensionsMenuPin:checked:hover { background: %4; }
QFrame#LadybirdExtensionsMenuSeparator { background: %7; border: none; min-height: 1px; max-height: 1px; }
)")
        .arg(css(panel.text), css(panel.surface), css(panel.edge), css(panel.control), css(panel.pressed), css(panel.muted), css(panel.separator_soft));
}

ExtensionsMenu::ExtensionsMenu(Vector<Entry> entries, QWidget* parent)
    : Popover(parent)
{
    card().setObjectName("LadybirdExtensionsMenu");
    card().setStyleSheet(menu_style_sheet());
    auto* layout = new QVBoxLayout(&card());
    layout->setContentsMargins(8, 10, 8, 8);
    layout->setSpacing(4);

    auto* title = new QLabel(QStringLiteral("Erweiterungen"), &card());
    title->setContentsMargins(6, 0, 6, 4);
    layout->addWidget(title);

    auto* list = new QWidget;
    list->setAttribute(Qt::WA_TranslucentBackground);
    auto* rows = new QVBoxLayout(list);
    rows->setContentsMargins(0, 0, 0, 0);
    rows->setSpacing(0);
    for (auto& entry : entries) {
        auto* row = new QWidget(list);
        row->setFixedHeight(ROW_HEIGHT);
        auto* row_layout = new QHBoxLayout(row);
        row_layout->setContentsMargins(0, 0, 0, 0);
        row_layout->setSpacing(2);

        // NB: The row opens the extension's popup or runs its action; one without a button opens its options, if any.
        auto* open = new QPushButton(row);
        open->setObjectName("LadybirdExtensionsMenuRow");
        open->setFlat(true);
        open->setCursor(Qt::PointingHandCursor);
        open->setIcon(entry.icon);
        open->setIconSize({ 18, 18 });
        open->setText(entry.name);
        open->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
        open->setAccessibleName(entry.name);
        auto can_open = entry.has_action || entry.has_options;
        open->setEnabled(can_open);
        if (!entry.has_action)
            open->setToolTip(entry.has_options ? QStringLiteral("Einstellungen der Erweiterung öffnen") : QStringLiteral("Diese Erweiterung hat keine Schaltfläche"));
        QObject::connect(open, &QPushButton::clicked, this, [this, id = entry.id] {
            // NB: The menu goes first, so the popup it opens is the only one.
            hide();
            if (on_activate)
                on_activate(id);
        });
        // NB: A right click on the row, or its menu button, opens the same menu as the extension's toolbar button.
        open->setContextMenuPolicy(Qt::CustomContextMenu);
        QObject::connect(open, &QWidget::customContextMenuRequested, this, [this, open, id = entry.id](QPoint position) {
            auto global = open->mapToGlobal(position);
            if (on_context_menu)
                on_context_menu(id, global);
        });
        row_layout->addWidget(open, 1);

        auto* pin = new QToolButton(row);
        pin->setObjectName("LadybirdExtensionsMenuPin");
        pin->setAutoRaise(true);
        pin->setCheckable(true);
        pin->setChecked(entry.pinned && entry.has_action);
        pin->setEnabled(entry.has_action);
        pin->setFixedSize(30, 28);
        pin->setIcon(pin_icon(entry.pinned && entry.has_action));
        auto pin_text = entry.pinned ? QStringLiteral("„%1“ von der Symbolleiste lösen").arg(entry.name) : QStringLiteral("„%1“ an die Symbolleiste anheften").arg(entry.name);
        pin->setToolTip(entry.has_action ? pin_text : QStringLiteral("Ohne Schaltfläche lässt sich nichts anheften"));
        pin->setAccessibleName(pin_text);
        QObject::connect(pin, &QToolButton::toggled, this, [this, pin, id = entry.id, name = entry.name](bool checked) {
            pin->setIcon(pin_icon(checked));
            auto text = checked ? QStringLiteral("„%1“ von der Symbolleiste lösen").arg(name) : QStringLiteral("„%1“ an die Symbolleiste anheften").arg(name);
            pin->setToolTip(text);
            pin->setAccessibleName(text);
            if (on_pin)
                on_pin(id, checked);
        });
        row_layout->addWidget(pin);

        auto* more = new QToolButton(row);
        more->setObjectName("LadybirdExtensionsMenuPin");
        more->setAutoRaise(true);
        more->setFixedSize(26, 28);
        more->setIcon(create_chrome_icon(ChromeIcon::More, Theme::panel().muted));
        auto more_text = QStringLiteral("Weitere Aktionen für „%1“").arg(entry.name);
        more->setToolTip(more_text);
        more->setAccessibleName(more_text);
        QObject::connect(more, &QToolButton::clicked, this, [this, more, id = entry.id] {
            auto global = more->mapToGlobal(QPoint { 0, more->height() });
            if (on_context_menu)
                on_context_menu(id, global);
        });
        row_layout->addWidget(more);
        rows->addWidget(row);
    }

    if (entries.size() * ROW_HEIGHT > LIST_MAX_HEIGHT) {
        auto* scroll = new QScrollArea(&card());
        scroll->setFrameShape(QFrame::NoFrame);
        scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        scroll->setWidgetResizable(true);
        scroll->setWidget(list);
        scroll->setFixedHeight(LIST_MAX_HEIGHT);
        layout->addWidget(scroll);
    } else {
        list->setParent(&card());
        layout->addWidget(list);
    }

    auto* separator = new QFrame(&card());
    separator->setObjectName("LadybirdExtensionsMenuSeparator");
    layout->addWidget(separator);

    auto* manage = new QPushButton(&card());
    manage->setObjectName("LadybirdExtensionsMenuRow");
    manage->setFlat(true);
    manage->setCursor(Qt::PointingHandCursor);
    manage->setIconSize({ 16, 16 });
    manage->setIcon(create_chrome_icon(ChromeIcon::SiteSettings, palette()));
    manage->setText(QStringLiteral("Erweiterungen verwalten"));
    manage->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    manage->setFixedHeight(ROW_HEIGHT);
    QObject::connect(manage, &QPushButton::clicked, this, [this] {
        hide();
        if (on_manage)
            on_manage();
    });
    layout->addWidget(manage);
    card().setFixedWidth(MENU_WIDTH);
}

void ExtensionsMenu::hideEvent(QHideEvent* event)
{
    Popover::hideEvent(event);
    deleteLater();
}

}
