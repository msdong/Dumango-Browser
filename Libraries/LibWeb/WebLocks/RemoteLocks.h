/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/Types.h>
#include <LibWeb/Export.h>
#include <LibWeb/Forward.h>

namespace Web::WebLocks {

// What the UI process, which keeps the lock request queues of every storage bucket, says about a request of this agent.
enum class LockEvent : u8 {
    Granted = 0,
    NotAvailable = 1,
    Stolen = 2,
    Failed = 3,
};

// Returns false for a request this agent no longer knows, whose granted lock the caller has to give back.
WEB_API bool deliver_lock_event(LockEvent, u64 request_id);

// https://w3c.github.io/web-locks/#agent-integration
// A document that unloads holds no locks and waits for none, so the requests of the others can go on. Says whether its
// environment had any.
bool forget_locks_of_environment(HTML::EnvironmentSettingsObject&);

}
