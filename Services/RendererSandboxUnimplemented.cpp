/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <Services/RendererSandbox.h>

namespace RendererSandbox {

// NB: A renderer runs whatever the web sends it. Where there is no sandbox for it, it refuses to start instead of
//     running unconfined with the user's rights. A build for development can still pass --disable-sandbox.
ErrorOr<void> apply_sandbox(StringView)
{
    return Error::from_string_literal("There is no renderer sandbox for this system, so the renderer does not start");
}

ErrorOr<void> verify_strict_confinement()
{
    return Error::from_string_literal("There is no renderer sandbox for this system");
}

}
