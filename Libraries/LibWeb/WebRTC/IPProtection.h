/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <LibWeb/Export.h>

namespace Web::WebRTC {

// Whether peer connections of pages that may not capture audio or video connect through relay (TURN) servers only, so
// that neither the public nor a local address of the device shows up in their ICE candidates. Off by default, as
// direct connections without a relay then fail. The browser sets it for every renderer from the user's settings.
WEB_API void set_relay_only_without_capture(bool);
WEB_API bool relay_only_without_capture();

}
