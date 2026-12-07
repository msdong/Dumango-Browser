/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/Format.h>
#include <Services/RendererSandbox.h>
#include <Services/WindowsConfinement.h>

#include <AK/Windows.h>

namespace RendererSandbox {

// The browser starts a renderer with a restricted token at low integrity, inside a job, with exploit mitigations on
// (see Core::Process::spawn). The restricted token reads only what every user of the machine may read. Here the
// renderer turns on what can only be turned on from inside, and then checks every part of its confinement before it
// handles any content. A renderer that lacks any part does not run, in every window, not only in the banking window.
ErrorOr<void> apply_sandbox(StringView)
{
    TRY(WindowsConfinement::remove_privileges());
    TRY(WindowsConfinement::enforce_image_load_mitigations());
    TRY(verify_strict_confinement());
    return {};
}

// Low integrity keeps a renderer from the user's files, the registry and the browser itself; the restricted token keeps
// it from reading the user's files; its AppContainer keeps it from the network; the job and the child process policy keep it from starting processes and from the
// clipboard and other windows.
ErrorOr<void> verify_strict_confinement()
{
    if (TRY(WindowsConfinement::integrity_level()) > SECURITY_MANDATORY_LOW_RID)
        return Error::from_string_literal("The renderer does not run at low integrity");
    if (!WindowsConfinement::token_is_restricted())
        return Error::from_string_literal("The renderer runs without a restricted token");
    if (!WindowsConfinement::token_is_app_container())
        return Error::from_string_literal("The renderer runs outside its AppContainer and could reach the network");
    TRY(WindowsConfinement::verify_no_privileges_or_administrative_groups());
    TRY(WindowsConfinement::verify_cannot_start_processes());
    return {};
}

}
