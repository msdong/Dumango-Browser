/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/ByteString.h>
#include <AK/Types.h>

namespace Ladybird {

// The UI's end of camera and screen capture. The Hub asks, and every answer and frame goes back to it. With Qt
// Multimedia, cameras come from the system's media backend (V4L2 on Linux, Media Foundation on Windows) and
// screens from the desktop portal or the window system; without it there is nothing to capture.
void video_capture_list_devices(u64 request_id);
void video_capture_start(u64 capture_id, u8 source, ByteString const& device_id, ByteString const& site, u32 ideal_width, u32 ideal_height, u32 ideal_frame_rate);
void video_capture_stop(u64 capture_id);
void video_capture_stop_all();

}
