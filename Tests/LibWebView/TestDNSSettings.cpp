/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/JsonObject.h>
#include <LibTest/TestCase.h>
#include <LibWebView/Settings.h>

static WebView::DNSSettings parse(StringView json)
{
    return WebView::Settings::parse_dns_settings(MUST(JsonValue::from_string(json)));
}

TEST_CASE(dns_over_https_settings_are_read)
{
    auto settings = parse(R"({"mode":"custom","type":"https","server":"dns.quad9.net","port":443,"path":"/dns-query","dnssec":true})"sv);
    EXPECT(settings.has<WebView::DNSOverHTTPS>());
    auto const& doh = settings.get<WebView::DNSOverHTTPS>();
    EXPECT_EQ(doh.server_address, "dns.quad9.net"sv);
    EXPECT_EQ(doh.port, 443);
    EXPECT_EQ(doh.path, "/dns-query"sv);
    EXPECT(doh.validate_dnssec_locally);

    // Without a path, the usual one.
    auto without_path = parse(R"({"mode":"custom","type":"https","server":"cloudflare-dns.com","port":443})"sv);
    EXPECT(without_path.has<WebView::DNSOverHTTPS>());
    EXPECT_EQ(without_path.get<WebView::DNSOverHTTPS>().path, "/dns-query"sv);
}

// The path goes into the request as it is, so one that is not a plain absolute path falls back to the system's DNS.
TEST_CASE(dns_over_https_settings_with_a_bad_path_are_refused)
{
    for (auto path : { R"("dns-query")"sv, R"("/dns query")"sv, R"("/dns\r\nX-Injected: 1")"sv, R"("")"sv }) {
        auto json = ByteString::formatted(R"({{"mode":"custom","type":"https","server":"dns.example","port":443,"path":{}}})", path);
        EXPECT(parse(json).has<WebView::SystemDNS>());
    }
    EXPECT(parse(R"({"mode":"custom","type":"https","server":"","port":443})"sv).has<WebView::SystemDNS>());
}
