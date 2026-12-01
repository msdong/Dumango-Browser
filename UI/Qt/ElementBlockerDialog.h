/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/String.h>

class QWidget;

namespace Ladybird {

// Lets the user hide the element a context menu was opened on, or one around it, with a cosmetic rule in their own
// filters. The candidates are JSON from the page: the element and its ancestors, each with a selector.
void show_element_blocker_dialog(QWidget* parent, u64 view_id, String const& candidates_json);

}
