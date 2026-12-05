/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/Format.h>
#include <UI/Qt/WindowsAppIdentity.h>

#include <AK/Windows.h>
#include <shobjidl.h>

namespace Ladybird {

void use_banking_window_app_identity()
{
    if (auto result = SetCurrentProcessExplicitAppUserModelID(L"Dumango.Browser.Banking"); FAILED(result))
        dbgln("Could not give the banking window a taskbar group of its own: {:#x}", static_cast<unsigned long>(result));
}

void show_browser_is_unresponsive_message()
{
    MessageBoxW(nullptr,
        L"Dumango Browser läuft bereits, reagiert aber gerade nicht.\n\n"
        L"Warte bitte einen Moment und versuche es dann noch einmal. Hilft das nicht, beende Dumango Browser im Task-Manager.",
        L"Dumango Browser", MB_OK | MB_ICONINFORMATION | MB_SETFOREGROUND);
}

}
