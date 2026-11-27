/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/Time.h>
#include <LibCore/File.h>
#include <LibTest/TestCase.h>
#include <LibURL/Parser.h>
#include <LibWebView/SafeBrowsing.h>

static URL::URL parse_url(StringView url)
{
    auto parsed_url = URL::Parser::basic_parse(url);
    VERIFY(parsed_url.has_value());
    return parsed_url.release_value();
}

TEST_CASE(lookup_expressions_cover_parent_domains_and_leading_directories)
{
    auto expressions = WebView::SafeBrowsing::lookup_expressions(parse_url("https://a.b.c.example.co.uk/1/2/3.html?x=1"sv));
    for (auto expected : { "a.b.c.example.co.uk/1/2/3.html?x=1"sv, "a.b.c.example.co.uk/1/2/3.html"sv, "a.b.c.example.co.uk/"sv,
             "a.b.c.example.co.uk/1/"sv, "a.b.c.example.co.uk/1/2/"sv, "example.co.uk/"sv, "c.example.co.uk/1/"sv }) {
        EXPECT(expressions.contains_slow(MUST(String::from_utf8(expected))));
    }
    // A public suffix is never an expression of its own.
    EXPECT(!expressions.contains_slow("co.uk/"_string));
    EXPECT(!expressions.contains_slow("uk/"_string));
}

TEST_CASE(a_listed_page_or_host_is_found_and_others_are_not)
{
    WebView::SafeBrowsing safe_browsing;
    safe_browsing.set_feed_contents("openphish"sv, "# comment\nhttps://login-bank.example/account/verify.php\nhttp://evil.example/\nnot a url\n"sv);
    safe_browsing.set_feed_contents("urlhaus"sv, "http://203.0.113.7/payload.exe\n"sv);
    EXPECT_EQ(safe_browsing.listed_count(), 3uz);

    auto match = safe_browsing.check(parse_url("https://login-bank.example/account/verify.php"sv));
    EXPECT(match.has_value() && match->threat == WebView::SafeBrowsingThreat::Phishing);

    // A host listed with its root covers all of its pages and subdomains.
    EXPECT(safe_browsing.check(parse_url("https://www.evil.example/anything/else?q=1"sv)).has_value());

    match = safe_browsing.check(parse_url("http://203.0.113.7/payload.exe"sv));
    EXPECT(match.has_value() && match->threat == WebView::SafeBrowsingThreat::Malware);

    // Other pages of the same host as a listed page are not blocked, nor are other sites.
    EXPECT(!safe_browsing.check(parse_url("https://login-bank.example/"sv)).has_value());
    EXPECT(!safe_browsing.check(parse_url("https://example.org/"sv)).has_value());
    EXPECT(!safe_browsing.check(parse_url("about:blank"sv)).has_value());

    // Replacing a feed's contents replaces what it lists.
    safe_browsing.set_feed_contents("openphish"sv, ""sv);
    EXPECT(!safe_browsing.check(parse_url("https://login-bank.example/account/verify.php"sv)).has_value());
}

TEST_CASE(reported_hosts_are_blocked_and_pages_can_be_opened_anyway)
{
    WebView::SafeBrowsing safe_browsing;
    HashTable<String> reported;
    reported.set("phish.example"_string);
    safe_browsing.set_reported_hosts(move(reported));

    auto url = parse_url("https://phish.example/login"sv);
    auto match = safe_browsing.check(url);
    EXPECT(match.has_value() && match->threat == WebView::SafeBrowsingThreat::ReportedByUser);

    safe_browsing.allow_until_quit(url);
    EXPECT(!safe_browsing.check(url).has_value());
    EXPECT(safe_browsing.check(parse_url("https://phish.example/other"sv)).has_value());
}

TEST_CASE(a_feed_of_hosts_blocks_every_page_of_its_hosts)
{
    WebView::SafeBrowsing safe_browsing;
    safe_browsing.set_feed_contents("phishingdatabase"sv, "phish-bank.example\n198.51.100.23\n"sv);
    EXPECT_EQ(safe_browsing.listed_count(), 2uz);

    auto match = safe_browsing.check(parse_url("https://phish-bank.example/login?next=/account"sv));
    EXPECT(match.has_value() && match->threat == WebView::SafeBrowsingThreat::Phishing);
    EXPECT(safe_browsing.check(parse_url("https://secure.phish-bank.example/"sv)).has_value());
    EXPECT(safe_browsing.check(parse_url("http://198.51.100.23/x.html"sv)).has_value());
    EXPECT(!safe_browsing.check(parse_url("https://bank.example/"sv)).has_value());
}

// Loads a downloaded feed and says how long it took, as on a developer's machine:
// DUMANGO_SAFE_BROWSING_FEED=path/to/phishing-domains-ACTIVE.txt TestLibWebView
TEST_CASE(a_large_host_feed_loads_quickly)
{
    auto path = getenv("DUMANGO_SAFE_BROWSING_FEED");
    if (!path)
        return;
    auto file = MUST(Core::File::open(StringView { path, strlen(path) }, Core::File::OpenMode::Read));
    auto contents = MUST(file->read_until_eof());

    WebView::SafeBrowsing safe_browsing;
    auto start = MonotonicTime::now();
    safe_browsing.set_feed_contents("phishingdatabase"sv, StringView { contents.bytes() });
    auto elapsed = MonotonicTime::now() - start;
    outln("Loaded {} hosts in {} ms", safe_browsing.listed_count(), elapsed.to_milliseconds());
    EXPECT(safe_browsing.listed_count() > 0);
}
