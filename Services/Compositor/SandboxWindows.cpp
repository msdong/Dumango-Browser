/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <Compositor/Sandbox.h>
#include <Services/WindowsConfinement.h>

namespace Compositor {

// The browser starts the compositor with no privileges, with administrative groups kept only to deny, at no more than
// medium integrity, in a job that keeps it from starting processes and from the clipboard, and with exploit
// mitigations on (see Core::Process::spawn). It draws with the GPU into the browser's window and writes its GPU cache into the profile. Before it handles anything it checks each of these and does not run
// where one is missing.
ErrorOr<void> apply_sandbox(StringView, StringView, StringView)
{
    return WindowsConfinement::verify_medium_integrity_confinement();
}

}
