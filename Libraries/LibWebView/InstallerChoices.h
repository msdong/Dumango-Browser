/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/Optional.h>

namespace WebView {

// What the person who installed the browser chose in the installer, for profiles that start after it. Only the Windows
// installer asks; elsewhere nothing was chosen.
// NB: The choice is only where a new profile starts. What the user sets later in the settings always wins.
Optional<bool> installer_allows_background_networking();

}
