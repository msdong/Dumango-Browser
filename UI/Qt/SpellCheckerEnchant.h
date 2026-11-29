/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/OwnPtr.h>
#include <AK/String.h>
#include <AK/Vector.h>
#include <LibWebView/SpellChecker.h>

namespace Ladybird {

// The spellchecker on Linux, with the system's dictionaries through Enchant, which the browser loads when it is there.
// None is made without Enchant or without a dictionary for one of the languages.
OwnPtr<WebView::SpellChecker> create_enchant_spell_checker(Vector<String> const& languages);

}
