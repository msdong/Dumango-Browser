/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <LibURL/Parser.h>
#include <LibWebView/URL.h>

// Which hosts may be trusted by hand, and which site a URL belongs to, decide over certificate warnings and the banking
// window, so neither may fail on any address.
extern "C" int LLVMFuzzerTestOneInput(uint8_t const* data, size_t size)
{
    AK::set_debug_enabled(false);
    auto input = StringView { data, size };
    (void)WebView::is_local_or_development_host(input);
    if (auto url = URL::Parser::basic_parse(input); url.has_value() && url->host().has_value()) {
        (void)WebView::is_local_or_development_host(url->serialized_host());
        (void)url->host()->registrable_domain();
    }
    return 0;
}
