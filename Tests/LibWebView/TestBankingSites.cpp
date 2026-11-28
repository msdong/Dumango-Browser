/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <LibTest/TestCase.h>
#include <LibURL/Parser.h>
#include <LibWebView/BankingSites.h>

static bool belongs(StringView url, ReadonlySpan<String> sites)
{
    return WebView::url_belongs_to_banking_sites(URL::Parser::basic_parse(url).release_value(), sites);
}

TEST_CASE(banking_sites_match_registrable_domains_and_origins)
{
    Array sites { "sparkasse.de"_string, "https://banking.example.com"_string };

    EXPECT(belongs("https://www.sparkasse.de/login"sv, sites));
    EXPECT(belongs("http://sparkasse.de/"sv, sites));
    EXPECT(belongs("https://banking.example.com/konto"sv, sites));

    // A look-alike, another host of the same domain, and a page that is no web page are not the bank.
    EXPECT(!belongs("https://sparkasse-login.de/"sv, sites));
    EXPECT(!belongs("https://sparkasse.de.example.org/"sv, sites));
    EXPECT(!belongs("https://www.example.com/"sv, sites));
    EXPECT(!belongs("file:///sparkasse.de"sv, sites));
}

TEST_CASE(banking_sites_parse_the_bundled_format)
{
    auto json = JsonValue::from_string(R"({"sites": ["ing.de", 3, "", "dkb.de"]})"sv).release_value();
    auto sites = WebView::parse_banking_sites(json);
    EXPECT_EQ(sites.size(), 2u);
    EXPECT_EQ(sites[0], "ing.de"sv);
    EXPECT_EQ(sites[1], "dkb.de"sv);
}
