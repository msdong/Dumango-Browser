/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/Function.h>
#include <LibWebView/Forward.h>

// The operating system confirms that the person at the computer is the user: with a fingerprint, Windows Hello, a PIN
// or the user's password, as the system is set up. On Linux, polkit asks.
namespace WebView::SystemAuthentication {

WEBVIEW_API bool is_available();

// Asks without blocking, and calls back on the main thread with whether the user confirmed.
WEBVIEW_API void verify_user(Function<void(bool confirmed)> on_done);

}
