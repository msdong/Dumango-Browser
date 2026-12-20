/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/Function.h>
#include <AK/String.h>
#include <AK/Vector.h>
#include <UI/Qt/Popover.h>

#include <QIcon>
#include <QPoint>
#include <QString>

namespace Ladybird {

// The menu behind the puzzle button: every enabled extension, which opens from its row, with a pin that puts its
// button in the toolbar or takes it out, as in Chrome and Brave.
class ExtensionsMenu final : public Popover {
public:
    AK_ALLOC_WITH_KMALLOC;

    struct Entry {
        String id;
        QString name;
        QIcon icon;
        bool has_action { false };
        bool has_options { false };
        bool pinned { false };
        bool from_web_store { false };
        bool unpacked { false };
    };

    ExtensionsMenu(Vector<Entry> entries, QWidget* parent);

    Function<void(String const&)> on_activate;
    Function<void(String const&, bool)> on_pin;
    Function<void(String const&, QPoint)> on_context_menu;
    Function<void()> on_manage;

    virtual void hideEvent(QHideEvent*) override;
};

}
