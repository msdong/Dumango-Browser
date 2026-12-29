/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/Assertions.h>
#include <AK/Atomic.h>
#include <AK/InstrumentedProfile.h>

namespace AK {

// NB: Libraries add their functions from static initializers, so this must not need one of its own.
static constinit Atomic<int (*)()> s_writers[64] {};

void add_instrumented_profile_writer(int (*writer)())
{
    for (auto& slot : s_writers) {
        int (*expected)() = nullptr;
        if (slot.compare_exchange_strong(expected, writer) || expected == writer)
            return;
    }
    VERIFY_NOT_REACHED();
}

void write_instrumented_profiles()
{
    for (auto& slot : s_writers) {
        auto* writer = slot.load();
        if (!writer)
            return;
        (void)writer();
    }
}

}
