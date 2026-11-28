/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <QTranslator>

namespace Ladybird {

// The browser speaks German, and so do the menus and dialogs Qt makes itself, such as the context menu of a text field.
// Qt's own translations are used where the system has them; the strings the browser shows are translated here as well,
// so they are German on every system.
void install_german_translations();

}
