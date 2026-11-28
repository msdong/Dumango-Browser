/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/Function.h>

namespace Ladybird {

// Calls back on the main thread when the system locks the screen or the session, so that the browser can lock what it
// keeps unlocked: on Linux through the screen saver and logind, on Windows through the session's notifications.
void watch_screen_lock(Function<void()> on_lock);
#if defined(AK_OS_WINDOWS)
void register_window_for_screen_lock(void* window);
#endif

}
