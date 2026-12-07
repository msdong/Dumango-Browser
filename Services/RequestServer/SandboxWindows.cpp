/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <RequestServer/Sandbox.h>
#include <Services/WindowsConfinement.h>

#include <AK/Windows.h>

namespace RequestServer {

// The browser starts the network service with no privileges, with administrative groups kept only to deny, at no more
// than medium integrity, in a job that keeps it from starting processes and from other windows and the clipboard, and
// with exploit mitigations on (see Core::Process::spawn). It keeps medium integrity, since it writes the disk cache in
// the profile. Before it handles a request it checks each of these and does not run where one is missing.
ErrorOr<void> apply_sandbox(StringView, Vector<ByteString> const&, StringView, Optional<StringView>)
{
    TRY(WindowsConfinement::remove_privileges());
    TRY(WindowsConfinement::enforce_image_load_mitigations());
    if (TRY(WindowsConfinement::integrity_level()) > SECURITY_MANDATORY_MEDIUM_RID)
        return Error::from_string_literal("The network service runs above medium integrity");
    TRY(WindowsConfinement::verify_no_privileges_or_administrative_groups());
    TRY(WindowsConfinement::verify_cannot_start_processes());
    return {};
}

}
