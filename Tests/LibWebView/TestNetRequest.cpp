/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/JsonParser.h>
#include <LibHTTP/HeaderList.h>
#include <LibTest/TestCase.h>
#include <LibURL/Parser.h>
#include <LibWeb/Extensions/NetRequestIndex.h>
#include <LibWebCommon/Extensions/NetRequestUrlFilter.h>

using namespace Web::Extensions::NetRequest;

static bool filter_matches(StringView filter, StringView url_text)
{
    auto url = URL::Parser::basic_parse(url_text).release_value();
    auto serialized = url.serialize(URL::ExcludeFragment::Yes).to_ascii_lowercase();
    auto host = url.serialized_host();
    auto start = serialized.bytes_as_string_view().find(host, url.scheme().length() + 3).value();
    return url_filter_matches(parse_url_filter(filter), serialized, { start, start + host.length() });
}

TEST_CASE(url_filters_match_as_in_chrome)
{
    EXPECT(filter_matches("||ads.example.com^"sv, "https://ads.example.com/x"sv));
    EXPECT(filter_matches("||ads.example.com^"sv, "https://sub.ads.example.com/"sv));
    EXPECT(!filter_matches("||ads.example.com^"sv, "https://badads.example.com/"sv));
    EXPECT(!filter_matches("||ads.example.com^"sv, "https://ads.example.com.evil.test/"sv));
    EXPECT(filter_matches("||example.com"sv, "https://example.com.evil.test/"sv));
    EXPECT(filter_matches("|https://a.test/x|"sv, "https://a.test/x"sv));
    EXPECT(!filter_matches("|https://a.test/x|"sv, "https://a.test/xy"sv));
    EXPECT(filter_matches("/banner/*/img^"sv, "https://a.test/banner/foo/img?x=1"sv));
    EXPECT(filter_matches("/banner/*/img^"sv, "https://a.test/banner/foo/img"sv));
    EXPECT(!filter_matches("/banner/*/img^"sv, "https://a.test/banner/foo/imgx"sv));
    EXPECT(filter_matches("ad*.js|"sv, "https://a.test/adserver/main.js"sv));
    EXPECT(!filter_matches("ad*.js|"sv, "https://a.test/adserver/main.json"sv));
    EXPECT(filter_matches("*"sv, "https://a.test/"sv));
    EXPECT(!filter_matches("||a.test^"sv, "https://b.test/?u=a.test"sv));
}

TEST_CASE(filters_are_indexed_by_whole_words)
{
    auto token = indexing_token(parse_url_filter("||ads.example.com^"sv));
    EXPECT(token.has_value() && *token == "example"sv);
    EXPECT(!indexing_token(parse_url_filter("*ad*"sv)).has_value());
    EXPECT(!indexing_token(parse_url_filter("ads/"sv)).has_value());
    EXPECT_EQ(indexing_token(parse_url_filter("/pixel/track."sv)).value(), "pixel"sv);
    EXPECT_EQ(regex_required_literal("^https?://[^/]+/ads/banner\\.js"sv).value(), "/ads/banner.js"_string);
    EXPECT(!regex_required_literal("a|b"sv).has_value());
    EXPECT_EQ(regex_required_literal("https?://track(er)?\\.test/x"sv).value(), "://track"_string);
}

static Rule rule_from(StringView json)
{
    auto parsed = parse_rule(JsonValue::from_string(json).release_value());
    if (parsed.is_error())
        FAIL(parsed.error());
    return parsed.release_value();
}

static String error_of(StringView json)
{
    auto parsed = parse_rule(JsonValue::from_string(json).release_value());
    return parsed.is_error() ? parsed.error() : String {};
}

TEST_CASE(rules_are_checked_as_chrome_does)
{
    EXPECT(!error_of(R"({"id":1,"condition":{}})"sv).is_empty());
    EXPECT(!error_of(R"({"id":0,"action":{"type":"block"},"condition":{}})"sv).is_empty());
    EXPECT(!error_of(R"({"id":1,"priority":0,"action":{"type":"block"},"condition":{}})"sv).is_empty());
    EXPECT(!error_of(R"({"id":1,"action":{"type":"allowAllRequests"},"condition":{}})"sv).is_empty());
    EXPECT(!error_of(R"({"id":1,"action":{"type":"redirect","redirect":{"regexSubstitution":"x"}},"condition":{"urlFilter":"a"}})"sv).is_empty());
    EXPECT(!error_of(R"({"id":1,"action":{"type":"block"},"condition":{"urlFilter":"a","regexFilter":"a"}})"sv).is_empty());
    EXPECT(!error_of(R"({"id":1,"action":{"type":"block"},"condition":{"regexFilter":"(?=a)b"}})"sv).is_empty());
    EXPECT(!error_of(R"({"id":1,"action":{"type":"block"},"condition":{"initiatorDomains":[]}})"sv).is_empty());
    EXPECT(!error_of(R"({"id":1,"action":{"type":"modifyHeaders","requestHeaders":[{"header":"referer","operation":"append","value":"x"}]},"condition":{}})"sv).is_empty());
    EXPECT(!error_of(R"~({"id":1,"action":{"type":"redirect","redirect":{"url":"javascript:alert(1)"}},"condition":{}})~"sv).is_empty());
    EXPECT(error_of(R"({"id":7,"priority":3,"action":{"type":"block"},"condition":{"urlFilter":"||a.test^","resourceTypes":["script"]}})"sv).is_empty());
    EXPECT(rule_from(R"({"id":1,"action":{"type":"block"},"condition":{}})"sv).effective_resource_types() & bit(ResourceType::Script));
    EXPECT(!(rule_from(R"({"id":1,"action":{"type":"block"},"condition":{}})"sv).effective_resource_types() & bit(ResourceType::MainFrame)));
    EXPECT(regex_support("^http://127\\.0\\.0\\.1:8765/evil\\.html.*"sv, false) == RegexSupport::Supported);
    EXPECT(regex_support("^http://a\\.b/evil\\.html.*"sv, false) == RegexSupport::Supported);
    EXPECT(regex_support("127\\.0"sv, false) == RegexSupport::Supported);
    EXPECT_EQ(regex_support("a(b"sv, false), RegexSupport::SyntaxError);
    EXPECT_EQ(regex_support("^https://a\\.test/(.*)"sv, false), RegexSupport::Supported);
}

static NonnullRefPtr<Matcher> matcher_for(Vector<ExtensionRuleSources> extensions)
{
    auto bytes = MUST(compile_rules(extensions));
    return MUST(Matcher::create(MUST(Core::ImmutableSharedBuffer::create_copy(bytes))));
}

static ExtensionRuleSources extension(StringView id, Vector<StringView> rules, Vector<String> hosts = {})
{
    ExtensionRuleSources sources;
    sources.extension_id = MUST(String::from_utf8(id));
    sources.host_permissions = move(hosts);
    ExtensionRuleSources::Source source { "main"_string, {} };
    for (auto json : rules)
        source.rules.append(rule_from(json));
    sources.sources.append(move(source));
    return sources;
}

static RequestDetails request(StringView url, StringView initiator, ResourceType type = ResourceType::Script)
{
    RequestDetails details;
    details.url = URL::Parser::basic_parse(url).release_value();
    if (!initiator.is_empty())
        details.initiator = URL::Parser::basic_parse(initiator)->origin();
    details.type = type;
    return details;
}

TEST_CASE(blocks_and_allows_by_priority)
{
    auto matcher = matcher_for({ extension("ext"sv, {
        R"({"id":1,"action":{"type":"block"},"condition":{"urlFilter":"||tracker.test^"}})"sv,
        R"({"id":2,"action":{"type":"allow"},"condition":{"urlFilter":"||tracker.test/ok^"}})"sv,
        R"({"id":3,"priority":2,"action":{"type":"block"},"condition":{"urlFilter":"||tracker.test/ok/bad^"}})"sv,
        R"({"id":4,"action":{"type":"block"},"condition":{"urlFilter":"||cdn.test^","domainType":"thirdParty","excludedInitiatorDomains":["friend.test"]}})"sv,
    }) });
    EXPECT_EQ(matcher->evaluate(request("https://tracker.test/x.js"sv, "https://site.test"sv)).kind, Outcome::Kind::Block);
    EXPECT_EQ(matcher->evaluate(request("https://tracker.test/ok/x.js"sv, "https://site.test"sv)).kind, Outcome::Kind::Allow);
    EXPECT_EQ(matcher->evaluate(request("https://tracker.test/ok/bad/x.js"sv, "https://site.test"sv)).kind, Outcome::Kind::Block);
    EXPECT_EQ(matcher->evaluate(request("https://tracker.test/"sv, ""sv, ResourceType::MainFrame)).kind, Outcome::Kind::None);
    EXPECT_EQ(matcher->evaluate(request("https://img.cdn.test/a.png"sv, "https://site.test"sv)).kind, Outcome::Kind::Block);
    EXPECT_EQ(matcher->evaluate(request("https://img.cdn.test/a.png"sv, "https://www.cdn.test"sv)).kind, Outcome::Kind::None);
    EXPECT_EQ(matcher->evaluate(request("https://img.cdn.test/a.png"sv, "https://friend.test"sv)).kind, Outcome::Kind::None);
    EXPECT_EQ(matcher->evaluate(request("about:blank"sv, ""sv)).kind, Outcome::Kind::None);
    auto outcome = matcher->evaluate(request("https://tracker.test/x.js"sv, "https://site.test"sv));
    EXPECT(outcome.matched.size() == 1 && outcome.matched[0].rule_id == 1 && outcome.matched[0].extension_id == "ext"sv);
}

TEST_CASE(redirects_need_access_to_the_host)
{
    auto rules = Vector<StringView> {
        R"({"id":1,"action":{"type":"redirect","redirect":{"extensionPath":"/stub.js"}},"condition":{"urlFilter":"||ads.test/ima.js"}})"sv,
        R"({"id":2,"action":{"type":"redirect","redirect":{"transform":{"queryTransform":{"removeParams":["utm_source"]}}}},"condition":{"urlFilter":"utm_source=","resourceTypes":["main_frame"]}})"sv,
        R"({"id":3,"action":{"type":"upgradeScheme"},"condition":{"requestDomains":["plain.test"]}})"sv,
        R"({"id":4,"action":{"type":"redirect","redirect":{"regexSubstitution":"https://mirror.test/\\1"}},"condition":{"regexFilter":"^https://old\\.test/(.*)$"}})"sv,
    };
    auto without_hosts = matcher_for({ extension("ext"sv, rules) });
    EXPECT_EQ(without_hosts->evaluate(request("https://ads.test/ima.js"sv, "https://site.test"sv)).kind, Outcome::Kind::None);
    auto upgrade = without_hosts->evaluate(request("http://plain.test/a.js"sv, "https://site.test"sv));
    EXPECT_EQ(upgrade.kind, Outcome::Kind::Redirect);
    EXPECT_EQ(upgrade.redirect_url->serialize(), "https://plain.test/a.js"sv);

    auto with_hosts = matcher_for({ extension("ext"sv, rules, { "<all_urls>"_string }) });
    auto stub = with_hosts->evaluate(request("https://ads.test/ima.js"sv, "https://site.test"sv));
    EXPECT(stub.redirect_is_extension_file);
    EXPECT_EQ(stub.redirect_url->serialize(), "dumango-extension://ext/stub.js"sv);
    auto clean = with_hosts->evaluate(request("https://news.test/a?utm_source=x&id=5"sv, ""sv, ResourceType::MainFrame));
    EXPECT_EQ(clean.redirect_url->serialize(), "https://news.test/a?id=5"sv);
    auto mirrored = with_hosts->evaluate(request("https://old.test/p/q?x=1"sv, "https://site.test"sv));
    EXPECT_EQ(mirrored.redirect_url->serialize(), "https://mirror.test/p/q?x=1"sv);
}

TEST_CASE(headers_change_in_order_of_priority)
{
    auto matcher = matcher_for({ extension("ext"sv, {
        R"({"id":1,"priority":2,"action":{"type":"modifyHeaders","responseHeaders":[{"header":"Content-Security-Policy","operation":"append","value":"worker-src 'none'"}]},"condition":{"urlFilter":"||site.test^","resourceTypes":["main_frame"]}})"sv,
        R"({"id":2,"priority":1,"action":{"type":"modifyHeaders","responseHeaders":[{"header":"content-security-policy","operation":"set","value":"x"}],"requestHeaders":[{"header":"x-test","operation":"set","value":"1"}]},"condition":{"urlFilter":"||site.test^","resourceTypes":["main_frame"]}})"sv,
    }, { "*://*.site.test/*"_string }) });
    auto outcome = matcher->evaluate(request("https://www.site.test/"sv, ""sv, ResourceType::MainFrame));
    EXPECT_EQ(outcome.response_headers.size(), 1u);
    EXPECT_EQ(outcome.response_headers[0].kind, HeaderOperation::Kind::Append);
    EXPECT_EQ(outcome.request_headers.size(), 1u);
    EXPECT_EQ(outcome.request_headers[0].header, "x-test"sv);
}

TEST_CASE(a_header_cannot_bring_another_one)
{
    auto matcher = matcher_for({ extension("ext"sv, {
        R"({"id":1,"action":{"type":"modifyHeaders","requestHeaders":[{"header":"x-test","operation":"set","value":"1\r\nCookie: a=b"},{"header":"x-other","operation":"set","value":"2"}]},"condition":{"urlFilter":"||site.test^","resourceTypes":["main_frame"]}})"sv,
    }, { "*://*.site.test/*"_string }) });
    auto outcome = matcher->evaluate(request("https://www.site.test/"sv, ""sv, ResourceType::MainFrame));
    EXPECT_EQ(outcome.request_headers.size(), 1u);
    EXPECT_EQ(outcome.request_headers[0].header, "x-other"sv);
}

TEST_CASE(allow_all_requests_covers_what_a_document_loads)
{
    auto matcher = matcher_for({ extension("ext"sv, {
        R"({"id":1,"action":{"type":"block"},"condition":{"urlFilter":"||ads.test^"}})"sv,
        R"({"id":2,"action":{"type":"allowAllRequests"},"condition":{"requestDomains":["trusted.test"],"resourceTypes":["main_frame"]}})"sv,
        R"({"id":3,"action":{"type":"block"},"condition":{"urlFilter":"||www.cyberblocked.test^"}})"sv,
    }) });
    auto details = request("https://ads.test/a.js"sv, "https://trusted.test"sv);
    EXPECT_EQ(matcher->evaluate(details).kind, Outcome::Kind::Block);
    details.top_level_document = URL::Parser::basic_parse("https://trusted.test/page"sv);
    EXPECT_EQ(matcher->evaluate(details).kind, Outcome::Kind::Allow);
}

TEST_CASE(blocks_by_response_headers)
{
    auto matcher = matcher_for({ extension("ext"sv, {
        R"({"id":1,"action":{"type":"block"},"condition":{"urlFilter":"||site.test^","resourceTypes":["sub_frame"],"responseHeaders":[{"header":"content-type","values":["text/html*"]}]}})"sv,
    }) });
    EXPECT(matcher->has_response_header_rules());
    auto details = request("https://site.test/frame"sv, "https://other.test"sv, ResourceType::SubFrame);
    auto outcome = matcher->evaluate(details);
    EXPECT_EQ(outcome.kind, Outcome::Kind::None);
    auto html = HTTP::HeaderList::create({ { "Content-Type"sv, "text/html; charset=utf-8"sv } });
    auto image = HTTP::HeaderList::create({ { "Content-Type"sv, "image/png"sv } });
    EXPECT(matcher->block_by_response_headers(details, outcome, *html).has_value());
    EXPECT(!matcher->block_by_response_headers(details, outcome, *image).has_value());
}

TEST_CASE(damaged_rules_are_refused)
{
    auto bytes = MUST(ByteBuffer::create_uninitialized(64));
    bytes.bytes().fill(0xFF);
    EXPECT(Matcher::create(MUST(Core::ImmutableSharedBuffer::create_copy(bytes))).is_error());
}
