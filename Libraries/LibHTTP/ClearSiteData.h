/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/EnumBits.h>
#include <AK/StringView.h>
#include <AK/Types.h>

namespace HTTP {

// https://w3c.github.io/webappsec-clear-site-data/#header
enum class ClearSiteDataTypes : u8 {
    None = 0,
    // https://w3c.github.io/webappsec-clear-site-data/#grammardef-cache
    Cache = 1 << 0,
    // https://w3c.github.io/webappsec-clear-site-data/#grammardef-cookies
    Cookies = 1 << 1,
    // https://w3c.github.io/webappsec-clear-site-data/#grammardef-storage
    Storage = 1 << 2,
    // https://w3c.github.io/webappsec-clear-site-data/#grammardef-executioncontexts
    ExecutionContexts = 1 << 3,
};

AK_ENUM_BITWISE_OPERATORS(ClearSiteDataTypes);

// https://w3c.github.io/webappsec-clear-site-data/#parsing
// The types that one or more `Clear-Site-Data` header values name, combined with ", " as a header list combines them.
// A value that is not a list of strings names nothing, and types this browser does not know are ignored.
ClearSiteDataTypes parse_clear_site_data_header(StringView header_value);

}
