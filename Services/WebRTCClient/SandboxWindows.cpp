/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <WebRTCClient/Sandbox.h>
#include <Services/WindowsConfinement.h>

namespace WebRTCClient {

// The browser starts the WebRTC client with no privileges, with administrative groups kept only to deny, at no more than
// medium integrity, in a job that keeps it from starting processes and from the clipboard, and with exploit
// mitigations on (see Core::Process::spawn). It reaches the peers of a call over the network, which an AppContainer without capabilities cannot. Before it handles anything it checks each of these and does not run
// where one is missing.
ErrorOr<void> apply_sandbox(StringView, NetworkAccess)
{
    return WindowsConfinement::verify_medium_integrity_confinement();
}

}
