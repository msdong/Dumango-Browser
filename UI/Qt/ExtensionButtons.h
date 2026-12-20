/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/Function.h>
#include <AK/JsonArray.h>
#include <AK/Optional.h>
#include <AK/String.h>
#include <AK/Vector.h>
#include <AK/kmalloc.h>

#include <QPointer>
#include <QWidget>

class QHBoxLayout;
class QMenu;
class QToolButton;

namespace Ladybird {

class ExtensionButton;
class ExtensionPopover;
class ExtensionsMenu;

// The buttons of the pinned extensions in a window's toolbar and the puzzle button that lists every extension. A button
// opens the extension's popup, or tells the extension it was pressed, and shows the badge the extension sets for the tab.
class ExtensionButtons final : public QWidget {
public:
    AK_ALLOC_WITH_KMALLOC;

    explicit ExtensionButtons(QWidget* parent);
    virtual ~ExtensionButtons() override;

    // The Hub tells the UI what the buttons show, as JSON.
    static void toolbar_changed(String json);
    // The page in a popup measured itself; the popup takes its size.
    static void popup_did_measure(u64 view_id, int width, int height);
    // Tells the Hub where the tabs are now, once the event loop is free, for the tabs API of extensions.
    static void send_tab_layout_soon();

    // The view of the tab the window shows.
    Function<Optional<u64>()> current_tab_view_id;

    void update_buttons();
    void close_popover();

    // For tests: what the buttons show, pressing one, and the popup a button opened.
    JsonArray state() const;
    bool press(StringView extension_id);
    QWidget* popover() const;
    // For tests: opens the extensions menu, and pins or unpins an extension as its menu row does.
    void open_menu();
    QWidget* menu() const;
    // The menu of an extension's button, which its right click opens; for tests, the open one.
    void show_context_menu(String const& extension_id, QPoint global_position);
    QMenu* context_menu() const;

private:
    virtual bool event(QEvent*) override;
    virtual bool eventFilter(QObject*, QEvent*) override;

    void show_popover(String const& extension_id, QWidget& anchor);
    // Shows as many pinned buttons as fit beside a location field of readable width; the rest are only in the puzzle
    // menu, as in Chrome and Brave. See ExtensionButtonsOverflow.cpp.
    void fit_buttons();
    void fit_buttons_soon();
    int available_width() const;
    void watch_parent();
    QWidget* button_widget(size_t index) const;
    String const& button_extension_id(size_t index) const;
    void activate(String const& extension_id);

    QHBoxLayout* m_layout { nullptr };
    Vector<ExtensionButton*> m_buttons;
    QToolButton* m_menu_button { nullptr };
    QPointer<ExtensionPopover> m_popover;
    QPointer<QWidget> m_popover_anchor;
    QPointer<ExtensionsMenu> m_menu;
    QPointer<QMenu> m_context_menu;
    QPointer<QWidget> m_watched_parent;
    // The extension whose popup is open although its button did not fit: its button shows while the popup does.
    String m_popped_out_id;
    bool m_fit_pending { false };
};

}
