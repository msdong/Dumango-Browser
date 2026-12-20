/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/Function.h>
#include <AK/String.h>

#include <QPoint>
#include <QString>

class QMenu;
class QWidget;

namespace Ladybird {

// What the menu of an extension's button needs to know about the extension.
struct ExtensionMenuTarget {
    String id;
    QString name;
    bool has_action { false };
    bool has_options { false };
    bool pinned { false };
    bool from_web_store { false };
    bool unpacked { false };
};

// The menu of an extension's button in the toolbar or its row in the extensions menu, as in Chrome and Brave: its page in
// the store, its options, pinning, turning it off, removing it after asking, and the extensions settings.
QMenu* show_extension_context_menu(QWidget& parent, ExtensionMenuTarget const&, QPoint global_position, Function<void(String const& url)> open_url);

}
