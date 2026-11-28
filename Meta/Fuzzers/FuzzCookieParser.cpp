/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <LibHTTP/Cookie/ParsedCookie.h>
#include <LibURL/Parser.h>

// A Set-Cookie header comes from any server, so its parser must hold up against anything.
extern "C" int LLVMFuzzerTestOneInput(uint8_t const* data, size_t size)
{
    AK::set_debug_enabled(false);
    static auto const url = URL::Parser::basic_parse("https://bank.example/konto/"sv).release_value();
    auto cookie = HTTP::Cookie::parse_cookie(url, StringView { data, size });
    (void)cookie;
    return 0;
}
