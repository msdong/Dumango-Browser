/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <UI/Qt/HubConnection.h>
#include <UI/Qt/VideoCapture.h>

namespace Ladybird {

// A build without Qt Multimedia has no camera and no screen to share.

void video_capture_list_devices(u64 request_id)
{
    HubConnection::the().async_video_capture_devices_listed(request_id, {}, {});
}

void video_capture_start(u64 capture_id, u8, ByteString const&, ByteString const&, u32, u32, u32)
{
    HubConnection::the().async_video_capture_started(capture_id, false, {}, {}, 0, 0);
}

void video_capture_stop(u64)
{
}

void video_capture_stop_all()
{
}

}
