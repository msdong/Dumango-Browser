/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <LibHTTP/ClearSiteData.h>
#include <LibHTTP/StructuredFields.h>

namespace HTTP {

// https://w3c.github.io/webappsec-clear-site-data/#parsing
ClearSiteDataTypes parse_clear_site_data_header(StringView header_value)
{
    // 1. Let header be the result of extracting header list values given `Clear-Site-Data` and response's header list.
    // 2. Let types be the result of parsing header as a list of strings, as defined in [RFC9651]. If parsing fails,
    //    return an empty list.
    // NB: A member that is not a string, such as the token cookies without quotes, makes the whole value invalid.
    auto list = StructuredFields::parse<StructuredFields::List>(header_value);
    if (list.is_error())
        return ClearSiteDataTypes::None;

    auto types = ClearSiteDataTypes::None;
    for (auto const& member : list.value()) {
        auto const* item = member.get_pointer<StructuredFields::Item>();
        if (!item)
            return ClearSiteDataTypes::None;
        auto const* type = item->bare_item.get_pointer<ByteString>();
        if (!type)
            return ClearSiteDataTypes::None;

        // 3. For each type in types, act on the type it names; types the user agent does not know are skipped.
        if (*type == "cache"sv)
            types |= ClearSiteDataTypes::Cache;
        else if (*type == "cookies"sv)
            types |= ClearSiteDataTypes::Cookies;
        else if (*type == "storage"sv)
            types |= ClearSiteDataTypes::Storage;
        else if (*type == "executionContexts"sv)
            types |= ClearSiteDataTypes::ExecutionContexts;
        else if (*type == "*"sv)
            types |= ClearSiteDataTypes::Cache | ClearSiteDataTypes::Cookies | ClearSiteDataTypes::Storage | ClearSiteDataTypes::ExecutionContexts;
    }
    return types;
}

}
