/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <LibWeb/WebRTC/IPProtection.h>

namespace Web::WebRTC {

static bool s_relay_only_without_capture = false;

void set_relay_only_without_capture(bool enabled)
{
    s_relay_only_without_capture = enabled;
}

bool relay_only_without_capture()
{
    return s_relay_only_without_capture;
}

}
