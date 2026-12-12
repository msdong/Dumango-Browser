/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <VideoDecoderServer/Sandbox.h>
#include <Services/RendererSandbox.h>

namespace VideoDecoderServer {

// The video decoder parses the videos of any website and needs nothing but its IPC connections, so on Windows it is confined exactly like a
// renderer: started with a restricted token at low integrity, in an AppContainer and a job, and checked here.
ErrorOr<void> apply_sandbox(StringView mach_server_name)
{
    return RendererSandbox::apply_sandbox(mach_server_name);
}

}
