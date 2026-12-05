/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <LibWebView/InstallerChoices.h>

#include <AK/Windows.h>

namespace WebView {

// The installer writes the choice for all users of the computer, where only administrators can change it.
Optional<bool> installer_allows_background_networking()
{
    DWORD value = 0;
    DWORD size = sizeof(value);
    if (RegGetValueW(HKEY_LOCAL_MACHINE, L"Software\\DumangoBrowser", L"BackgroundNetworking", RRF_RT_REG_DWORD | RRF_SUBKEY_WOW6464KEY, nullptr, &value, &size) != ERROR_SUCCESS)
        return {};
    return value != 0;
}

}
