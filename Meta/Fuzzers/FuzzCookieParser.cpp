/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <LibHTTP/Cookie/ParsedCookie.h>

// A Set-Cookie header comes from any server, so its parser must hold up against anything.
extern "C" int LLVMFuzzerTestOneInput(uint8_t const* data, size_t size)
{
    AK::set_debug_enabled(false);
    auto cookie = HTTP::Cookie::parse_cookie(StringView { data, size });
    (void)cookie;
    return 0;
}
