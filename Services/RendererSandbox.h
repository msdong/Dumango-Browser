/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/Error.h>
#include <AK/StringView.h>

namespace RendererSandbox {

// NB: No renderer reaches the audio stack: playback, capture and device enumeration all go through the
//     AudioServer. On Linux, reaching the audio server would mean the whole UNIX socket namespace.
[[nodiscard]] ErrorOr<void> apply_sandbox(StringView mach_server_name);

// The banking window's renderers run only with every part of the sandbox in place. Called once apply_sandbox() has run,
// this fails where a part is missing that apply_sandbox() only warns about, and the renderer then does not start.
[[nodiscard]] ErrorOr<void> verify_strict_confinement();

}
