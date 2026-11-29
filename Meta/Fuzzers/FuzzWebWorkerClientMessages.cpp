/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/Queue.h>
#include <LibIPC/Attachment.h>
#include <Services/WebContent/WebWorkerClientEndpoint.h>

// The browser process decodes every message a worker process sends it, and a compromised worker can send anything: no
// message may crash or confuse the decoder.
extern "C" int LLVMFuzzerTestOneInput(uint8_t const* data, size_t size)
{
    AK::set_debug_enabled(false);
    Queue<IPC::Attachment> attachments;
    auto message = WebWorkerClientEndpoint::decode_message(ReadonlyBytes { data, size }, attachments);
    (void)message;
    return 0;
}
