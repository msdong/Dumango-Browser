/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

namespace Ladybird {

// The banking window has a taskbar button and group of its own, apart from the normal browser windows, so that the two
// are never mixed up. Must be called before the first window is shown.
void use_banking_window_app_identity();

// Tells the user that the browser already running on the profile does not respond, as a launch that found it so ends
// without a window of its own.
void show_browser_is_unresponsive_message();

}
