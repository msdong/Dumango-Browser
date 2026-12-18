/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/String.h>
#include <AK/Utf16String.h>
#include <AK/Vector.h>

namespace Web::WebLocks {

// What the UI process, which keeps the lock manager of every storage bucket, reports to query().
struct LockStateSnapshot {
    Vector<Utf16String> held_names;
    Vector<bool> held_exclusive;
    Vector<String> held_client_ids;
    Vector<Utf16String> pending_names;
    Vector<bool> pending_exclusive;
    Vector<String> pending_client_ids;
};

}
