/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <LibWebView/InstallerChoices.h>

namespace WebView {

// NB: The Linux packages install without questions, so a new profile starts with the browser's own defaults.
Optional<bool> installer_allows_background_networking()
{
    return {};
}

}
