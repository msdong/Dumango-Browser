/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/Optional.h>
#include <AK/RefPtr.h>
#include <LibGfx/GpuDeviceIdentity.h>
#include <LibWebView/Forward.h>
#include <LibWebView/Export.h>

namespace WebView {

// A VideoDecoderServer takes a few hundred milliseconds to start, as it opens the GPU's decoders, and much longer on
// some drivers. The browser waits for it to answer before a page can play video, and nothing else gets done in the
// meantime: every page that loads holds up the next. So, like Firefox's preallocated processes, one server is started
// ahead of time, once the first was needed, and the next page that needs one takes it up ready to answer. Only the
// regular session keeps one, and only for a while after the last page took one: it costs memory while nobody needs it.
WEBVIEW_API RefPtr<VideoDecoderServerControlClient> take_spare_video_decoder_server(u64 owner_child_id, IsPrivate, Optional<Gfx::GpuDeviceIdentity> const&);

}
