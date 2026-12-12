/*
 * Copyright (c) 2026, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/ByteString.h>
#include <AK/Optional.h>

namespace WebView {

// The environment entry that switches on hardware shadow stacks in a helper process, where the system supports them.
Optional<ByteString> shadow_stack_environment_entry();

}
