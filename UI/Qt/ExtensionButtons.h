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

namespace Ladybird {

class ExtensionButton;
class ExtensionPopover;

// The buttons of the installed extensions in a window's toolbar. A button opens the extension's popup, or tells the
// extension it was pressed, and shows the badge the extension sets for the tab.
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

private:
    void show_popover(String const& extension_id, ExtensionButton&);

    QHBoxLayout* m_layout { nullptr };
    Vector<ExtensionButton*> m_buttons;
    QPointer<ExtensionPopover> m_popover;
    QPointer<ExtensionButton> m_popover_anchor;
};

}
