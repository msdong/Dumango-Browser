/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <ImageDecoder/Sandbox.h>
#include <Services/RendererSandbox.h>

namespace ImageDecoder {

// The decoder parses images of any website and needs nothing but its IPC connection, so on Windows it is confined
// exactly like a renderer: started with a restricted token at low integrity inside a job, and checked here.
ErrorOr<void> apply_sandbox(StringView mach_server_name)
{
    return RendererSandbox::apply_sandbox(mach_server_name);
}

}
