/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/Error.h>
#include <AK/Types.h>

// Checks that a helper process makes on Windows before it handles anything from the web. The browser starts it
// confined (see Core::Process::spawn); these confirm from inside that each part of that confinement is in place, and
// turn on the exploit mitigations that a process can turn on for itself, for a Windows release that refused them at
// start-up.
namespace WindowsConfinement {

// The integrity level of this process, as its RID (SECURITY_MANDATORY_LOW_RID and so on).
[[nodiscard]] ErrorOr<u32> integrity_level();

// Removes every privilege but the one to traverse folders, which opening a file by its path needs.
[[nodiscard]] ErrorOr<void> remove_privileges();

// Fails where a privilege other than the one to traverse folders is still there, or where a group that grants
// administrative rights still grants them.
[[nodiscard]] ErrorOr<void> verify_no_privileges_or_administrative_groups();

// Fails where this process is not in a job, or where it can still start a process: it tries to start one, which a
// confined process cannot.
[[nodiscard]] ErrorOr<void> verify_cannot_start_processes();

// Turns on the mitigations against DLLs from the legacy extension points, from network shares and from files written at
// low integrity, and fails where one of them is not on afterwards.
[[nodiscard]] ErrorOr<void> enforce_image_load_mitigations();

// The checks of a helper that keeps medium integrity, as the network service does: it removes its privileges, turns on
// the image load mitigations, and fails where it runs above medium integrity, still holds a privilege or an
// administrative group, or could start a process.
[[nodiscard]] ErrorOr<void> verify_medium_integrity_confinement();

[[nodiscard]] bool token_is_restricted();

// Whether this process runs in an AppContainer, which keeps it from the network.
[[nodiscard]] bool token_is_app_container();

}
