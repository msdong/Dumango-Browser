/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/Function.h>

class QObject;

namespace Ladybird {

// https://w3c.github.io/webauthn/#user-verification
enum class UserVerificationResult {
    Verified,
    Declined,
    // The system has no way to check who the user is, such as without an authentication agent.
    Unavailable,
};

// Asks the system to check who the user is, with the password of the user's account or whatever else the system takes,
// such as a fingerprint. The answer arrives on the main thread, unless the context is gone by then.
void verify_user(QObject& context, Function<void(UserVerificationResult)> on_result);

}
