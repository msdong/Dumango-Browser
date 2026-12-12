/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AudioServer/Sandbox.h>
#include <Services/WindowsConfinement.h>

namespace AudioServer {

// The browser starts the audio server with no privileges, with administrative groups kept only to deny, at no more than
// medium integrity, in a job that keeps it from starting processes and from the clipboard, and with exploit
// mitigations on (see Core::Process::spawn). It plays to the sound device and records from it, which a process at low integrity in an AppContainer cannot. Before it handles anything it checks each of these and does not run
// where one is missing.
ErrorOr<void> apply_sandbox(StringView)
{
    return WindowsConfinement::verify_medium_integrity_confinement();
}

}
