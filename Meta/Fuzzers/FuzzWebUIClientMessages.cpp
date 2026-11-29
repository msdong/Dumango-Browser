/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/Queue.h>
#include <LibIPC/Attachment.h>
#include <Services/WebContent/WebUIClientEndpoint.h>

// The browser process decodes every message a settings or other internal page sends it, which runs in a renderer: no
// message may crash or confuse the decoder.
extern "C" int LLVMFuzzerTestOneInput(uint8_t const* data, size_t size)
{
    AK::set_debug_enabled(false);
    Queue<IPC::Attachment> attachments;
    auto message = WebUIClientEndpoint::decode_message(ReadonlyBytes { data, size }, attachments);
    (void)message;
    return 0;
}
