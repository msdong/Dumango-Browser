/*
 * Copyright (c) 2026, Luke Wilde <luke@ladybird.org>
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/NonnullOwnPtr.h>
#include <AK/QuickSort.h>
#include <LibDatabase/Database.h>
#include <LibHTTP/Cookie/ParsedCookie.h>
#include <LibTest/TestCase.h>
#include <LibURL/Parser.h>
#include <LibWebView/CookieJar.h>

static URL::URL parse_url(StringView url)
{
    auto parsed_url = URL::Parser::basic_parse(url);
    VERIFY(parsed_url.has_value());
    return parsed_url.release_value();
}

static bool stores_cookie(URL::URL const& url, HTTP::Cookie::ParsedCookie cookie, HTTP::Cookie::Source source)
{
    auto jar = WebView::CookieJar::create();
    jar->set_cookie(url, cookie, source, {}, HTTP::Cookie::SameSiteContext::same_site());
    return !jar->get_all_cookies().is_empty();
}

TEST_CASE(cookies_round_trip_on_fresh_database)
{
    auto database = TRY_OR_FAIL(Database::Database::create_memory_backed());
    EXPECT_EQ(TRY_OR_FAIL(WebView::CookieJar::migrate_schema(*database)), Database::MigrationOutcome::Success);

    {
        auto jar = TRY_OR_FAIL(WebView::CookieJar::create(*database));

        HTTP::Cookie::ParsedCookie cookie {
            .name = "foo"_string,
            .value = "bar"_string,
            .expiry_time_from_expires_attribute = UnixDateTime::now() + AK::Duration::from_seconds(3600),
        };
        jar->set_cookie(parse_url("https://example.com/"sv), cookie, HTTP::Cookie::Source::Http, {}, HTTP::Cookie::SameSiteContext::same_site());

        // The jar flushes dirty cookies to the database on destruction.
    }

    auto jar = TRY_OR_FAIL(WebView::CookieJar::create(*database));

    auto cookies = jar->get_all_cookies();
    EXPECT_EQ(cookies.size(), 1uz);
    EXPECT_EQ(cookies[0].name, "foo"_string);
    EXPECT_EQ(cookies[0].value, "bar"_string);
}

TEST_CASE(session_cookies_stay_in_memory_unless_the_session_is_restored)
{
    auto database = TRY_OR_FAIL(Database::Database::create_memory_backed());
    EXPECT_EQ(TRY_OR_FAIL(WebView::CookieJar::migrate_schema(*database)), Database::MigrationOutcome::Success);
    auto url = parse_url("https://example.com/"sv);

    for (auto keep : { WebView::CookieJar::KeepSessionCookies::Yes, WebView::CookieJar::KeepSessionCookies::No }) {
        {
            auto jar = TRY_OR_FAIL(WebView::CookieJar::create(*database, keep));
            HTTP::Cookie::ParsedCookie session { .name = "session"_string, .value = "1"_string };
            HTTP::Cookie::ParsedCookie lasting {
                .name = "lasting"_string,
                .value = "2"_string,
                .expiry_time_from_expires_attribute = UnixDateTime::now() + AK::Duration::from_seconds(3600),
            };
            jar->set_cookie(url, session, HTTP::Cookie::Source::Http, {}, HTTP::Cookie::SameSiteContext::same_site());
            jar->set_cookie(url, lasting, HTTP::Cookie::Source::Http, {}, HTTP::Cookie::SameSiteContext::same_site());
            EXPECT_EQ(jar->get_all_cookies().size(), 2uz);
        }

        auto jar = TRY_OR_FAIL(WebView::CookieJar::create(*database, keep));
        auto cookies = jar->get_all_cookies();
        if (keep == WebView::CookieJar::KeepSessionCookies::Yes) {
            EXPECT_EQ(cookies.size(), 2uz);
        } else {
            EXPECT_EQ(cookies.size(), 1uz);
            EXPECT_EQ(cookies[0].name, "lasting"_string);
        }
    }
}

TEST_CASE(same_site_cookie_storage_and_retrieval)
{
    using namespace HTTP::Cookie;

    auto url = parse_url("https://example.com/"sv);
    auto jar = WebView::CookieJar::create();
    auto strict_cookie = parse_cookie("strict=1; SameSite=Strict; HttpOnly"sv).release_value();
    auto lax_cookie = parse_cookie("lax=1; SameSite=Lax"sv).release_value();
    auto default_cookie = parse_cookie("default=1"sv).release_value();
    auto none_cookie = parse_cookie("none=1; SameSite=None; Secure"sv).release_value();

    SameSiteContext cross_site_fetch { .status = SameSiteStatus::CrossSite, .is_safe_method = true };
    SameSiteContext cross_site_post { .status = SameSiteStatus::CrossSite, .is_top_level_navigation = true };
    SameSiteContext cross_site_get { .status = SameSiteStatus::CrossSite, .is_top_level_navigation = true, .is_safe_method = true };
    SameSiteContext same_site_fetch { .status = SameSiteStatus::SameSite };

    jar->set_cookie(url, strict_cookie, Source::Http, {}, cross_site_fetch);
    jar->set_cookie(url, lax_cookie, Source::Http, {}, cross_site_fetch);
    jar->set_cookie(url, default_cookie, Source::NonHttp, {}, cross_site_fetch);
    jar->set_cookie(url, none_cookie, Source::Http, {}, cross_site_fetch);
    EXPECT_EQ(jar->get_cookie(url, Source::Http, {}, same_site_fetch), "none=1"_string);

    jar->set_cookie(url, strict_cookie, Source::Http, {}, cross_site_post);
    jar->set_cookie(url, lax_cookie, Source::Http, {}, cross_site_post);
    jar->set_cookie(url, default_cookie, Source::Http, {}, cross_site_post);
    EXPECT_EQ(jar->get_all_cookies().size(), 4uz);

    EXPECT_EQ(jar->get_cookie(url, Source::Http, {}, cross_site_fetch), "none=1"_string);
    EXPECT_EQ(jar->get_cookie(url, Source::Http, {}, cross_site_post), "none=1"_string);
    auto navigation_cookies = jar->get_cookie(url, Source::Http, {}, cross_site_get);
    EXPECT(navigation_cookies.contains("none=1"sv));
    EXPECT(navigation_cookies.contains("lax=1"sv));
    EXPECT(navigation_cookies.contains("default=1"sv));
    EXPECT(!navigation_cookies.contains("strict=1"sv));
    EXPECT_EQ(jar->get_cookie(url, Source::NonHttp, {}, cross_site_get), "none=1"_string);
    EXPECT(jar->get_cookie(url, Source::Http, {}, same_site_fetch).contains("strict=1"sv));
}

TEST_CASE(host_cookie_prefix_requires_a_path_attribute)
{
    // The default path of these URLs is / and /account. Neither stands in for an attribute that says so.
    for (auto url_string : { "https://example.com/"sv, "https://example.com/account/login"sv }) {
        auto url = parse_url(url_string);
        auto stores = [&](StringView cookie) {
            return stores_cookie(url, HTTP::Cookie::parse_cookie(cookie).release_value(), HTTP::Cookie::Source::Http);
        };
        EXPECT(stores("__Host-session=1; Secure; Path=/"sv));
        EXPECT(!stores("__Host-session=1; Secure"sv));
        EXPECT(!stores("__Host-session=1; Secure; Path"sv));
        EXPECT(!stores("__Host-session=1; Secure; Path="sv));
        EXPECT(!stores("__Host-session=1; Secure; Path=/; Path=account"sv));
        EXPECT(stores("session=1; Secure; Path="sv));
    }
}

TEST_CASE(http_cookie_prefixes_require_secure_http_provenance)
{
    auto http_url = parse_url("http://attacker.example.com/"sv);
    auto https_url = parse_url("https://example.com/"sv);

    EXPECT(!stores_cookie(http_url,
        HTTP::Cookie::ParsedCookie {
            .name = "__hTtP-session"_string,
            .value = "attacker"_string,
            .domain = "example.com"_string,
            .path = "/"_string,
        },
        HTTP::Cookie::Source::NonHttp));

    EXPECT(!stores_cookie(https_url,
        HTTP::Cookie::ParsedCookie {
            .name = "__Host-Http-session"_string,
            .value = "attacker"_string,
            .path = "/"_string,
            .secure_attribute_present = true,
        },
        HTTP::Cookie::Source::Http));

    EXPECT(!stores_cookie(https_url,
        HTTP::Cookie::ParsedCookie {
            .name = "__Host-Http-session"_string,
            .value = "attacker"_string,
            .secure_attribute_present = true,
            .http_only_attribute_present = true,
        },
        HTTP::Cookie::Source::Http));

    EXPECT(!stores_cookie(https_url,
        HTTP::Cookie::ParsedCookie {
            .name = {},
            .value = "__Http-session"_string,
            .path = "/"_string,
            .secure_attribute_present = true,
            .http_only_attribute_present = true,
        },
        HTTP::Cookie::Source::Http));

    HTTP::Cookie::Cookie structured_cookie {
        .name = "__Http-session"_string,
        .value = "attacker"_string,
        .path = "/"_string,
        .secure = true,
        .host_only = true,
    };
    auto jar = WebView::CookieJar::create();
    EXPECT(jar->set_cookie_from_devtools(https_url, {}, structured_cookie).is_error());
    structured_cookie.name = "__Host-Http-session"_string;
    EXPECT(jar->set_cookie_from_devtools(https_url, {}, structured_cookie).is_error());
    structured_cookie.http_only = true;
    EXPECT(!jar->set_cookie_from_devtools(https_url, {}, structured_cookie).is_error());

    EXPECT(stores_cookie(http_url,
        HTTP::Cookie::ParsedCookie {
            .name = "__Httq-session"_string,
            .value = "ordinary"_string,
            .domain = "example.com"_string,
            .path = "/"_string,
        },
        HTTP::Cookie::Source::NonHttp));
}

TEST_CASE(unversioned_cookie_table_is_stamped_and_preserved)
{
    auto database = TRY_OR_FAIL(Database::Database::create_memory_backed());

    // The Cookies table as created before schema versioning existed.
    TRY_OR_FAIL(database->execute_raw(R"#(
        CREATE TABLE Cookies (
            name TEXT,
            value TEXT,
            same_site INTEGER CHECK (same_site >= 0 AND same_site <= 3),
            creation_time INTEGER,
            last_access_time INTEGER,
            expiry_time INTEGER,
            domain TEXT,
            path TEXT,
            secure BOOLEAN,
            http_only BOOLEAN,
            host_only BOOLEAN,
            persistent BOOLEAN,
            PRIMARY KEY(name, domain, path)
        );
    )#"sv));
    TRY_OR_FAIL(database->execute_raw("INSERT INTO Cookies VALUES ('foo', 'bar', 0, 0, 0, 4102444800000, 'example.com', '/', 0, 0, 0, 1);"sv));

    EXPECT_EQ(TRY_OR_FAIL(WebView::CookieJar::migrate_schema(*database)), Database::MigrationOutcome::Success);

    Optional<u32> version;
    auto statement = TRY_OR_FAIL(database->prepare_statement("SELECT version FROM SchemaVersions WHERE store = 'Cookies';"sv));
    database->execute_statement(statement, [&](auto statement_id) -> ErrorOr<void> { version = database->result_column<u32>(statement_id, 0); return {}; });
    EXPECT_EQ(version, Optional<u32> { 3u });

    auto jar = TRY_OR_FAIL(WebView::CookieJar::create(*database));

    // A cookie stored before cookies were partitioned stays a first-party cookie.
    auto cookies = jar->get_all_cookies();
    EXPECT_EQ(cookies.size(), 1uz);
    EXPECT_EQ(cookies[0].name, "foo"_string);
    EXPECT_EQ(cookies[0].value, "bar"_string);
    EXPECT_EQ(cookies[0].domain, "example.com"_string);
    EXPECT(cookies[0].partition_key.is_empty());
}

TEST_CASE(newer_cookie_schema_reports_database_too_new)
{
    auto database = TRY_OR_FAIL(Database::Database::create_memory_backed());

    TRY_OR_FAIL(database->execute_raw("CREATE TABLE SchemaVersions (store TEXT PRIMARY KEY, version INTEGER NOT NULL);"sv));
    TRY_OR_FAIL(database->execute_raw("INSERT INTO SchemaVersions (store, version) VALUES ('Cookies', 99);"sv));

    EXPECT_EQ(TRY_OR_FAIL(WebView::CookieJar::migrate_schema(*database)), Database::MigrationOutcome::DatabaseTooNew);
    EXPECT_EQ(TRY_OR_FAIL(WebView::CookieJar::migrate_schema(*database, Database::MigrationMode::CheckOnly)), Database::MigrationOutcome::DatabaseTooNew);
}

TEST_CASE(third_party_cookies_are_partitioned_by_top_level_site)
{
    auto jar = WebView::CookieJar::create();
    auto url = parse_url("https://widget.example/"sv);
    auto context = [](StringView top_level_site, bool has_cross_site_ancestor = false) {
        return Optional<HTTP::Cookie::PartitionContext> { { Utf16String::from_utf8(top_level_site), has_cross_site_ancestor } };
    };
    auto first_top_level_site = context("https://first.example"sv);
    auto second_top_level_site = context("https://second.example"sv);
    auto widget_site = context("https://widget.example"sv);

    // The widget's site framed in another site's frame under the widget's own top-level document.
    auto widget_site_with_cross_site_ancestor = context("https://widget.example"sv, true);

    auto set_cookie = [&](StringView name, Optional<HTTP::Cookie::PartitionContext> const& partition_context) {
        HTTP::Cookie::ParsedCookie cookie {
            .name = MUST(String::from_utf8(name)),
            .value = "1"_string,
            .path = "/"_string,
        };
        jar->set_cookie(url, cookie, HTTP::Cookie::Source::Http, partition_context, HTTP::Cookie::SameSiteContext::same_site());
    };

    set_cookie("embedded"sv, first_top_level_site);
    set_cookie("first-party"sv, widget_site);
    set_cookie("nested"sv, widget_site_with_cross_site_ancestor);

    EXPECT_EQ(jar->get_cookie(url, HTTP::Cookie::Source::Http, first_top_level_site, HTTP::Cookie::SameSiteContext::same_site()), "embedded=1"_string);
    EXPECT_EQ(jar->get_cookie(url, HTTP::Cookie::Source::Http, second_top_level_site, HTTP::Cookie::SameSiteContext::same_site()), String {});
    EXPECT_EQ(jar->get_cookie(url, HTTP::Cookie::Source::Http, widget_site, HTTP::Cookie::SameSiteContext::same_site()), "first-party=1"_string);

    // A context with a cross-site ancestor is third-party even under a top-level document of its own site.
    EXPECT_EQ(jar->get_cookie(url, HTTP::Cookie::Source::Http, widget_site_with_cross_site_ancestor, HTTP::Cookie::SameSiteContext::same_site()), "nested=1"_string);

    // A context of nothing is a first-party context, as for the UI process's own requests.
    EXPECT_EQ(jar->get_cookie(url, HTTP::Cookie::Source::Http, {}, HTTP::Cookie::SameSiteContext::same_site()), "first-party=1"_string);

    // A WebSocket handshake to the widget's site is a first-party request under the widget's top-level documents.
    EXPECT_EQ(jar->get_cookie(parse_url("wss://widget.example/"sv), HTTP::Cookie::Source::Http, widget_site, HTTP::Cookie::SameSiteContext::same_site()), "first-party=1"_string);

    auto cookies = jar->get_all_cookies();
    EXPECT_EQ(cookies.size(), 3uz);
    for (auto const& cookie : cookies) {
        if (cookie.name == "embedded"sv)
            EXPECT_EQ(cookie.partition_key, "https://first.example"_utf16);
        else if (cookie.name == "nested"sv)
            EXPECT_EQ(cookie.partition_key, "https://widget.example"_utf16);
        else
            EXPECT(cookie.partition_key.is_empty());
    }
}

TEST_CASE(storage_access_grant_lets_an_embedded_site_use_its_own_cookies)
{
    auto database = TRY_OR_FAIL(Database::Database::create_memory_backed());
    EXPECT_EQ(TRY_OR_FAIL(WebView::CookieJar::migrate_schema(*database)), Database::MigrationOutcome::Success);

    auto url = parse_url("https://widget.example/"sv);
    Optional<HTTP::Cookie::PartitionContext> under_first { { "https://first.example"_utf16, false } };
    Optional<HTTP::Cookie::PartitionContext> under_second { { "https://second.example"_utf16, false } };
    auto set_cookie = [&](WebView::CookieJar& jar, StringView name, Optional<HTTP::Cookie::PartitionContext> const& partition_context) {
        HTTP::Cookie::ParsedCookie cookie {
            .name = MUST(String::from_utf8(name)),
            .value = "1"_string,
            .expiry_time_from_expires_attribute = UnixDateTime::now() + AK::Duration::from_seconds(3600),
            .path = "/"_string,
        };
        jar.set_cookie(url, cookie, HTTP::Cookie::Source::Http, partition_context, HTTP::Cookie::SameSiteContext::same_site());
    };
    auto get_cookie = [&](WebView::CookieJar& jar, Optional<HTTP::Cookie::PartitionContext> const& partition_context) {
        return jar.get_cookie(url, HTTP::Cookie::Source::Http, partition_context, HTTP::Cookie::SameSiteContext::same_site());
    };

    {
        auto jar = TRY_OR_FAIL(WebView::CookieJar::create(*database));
        set_cookie(*jar, "own"sv, {});
        set_cookie(*jar, "partitioned"sv, under_first);
        EXPECT_EQ(get_cookie(*jar, under_first), "partitioned=1"_string);

        jar->grant_storage_access("https://first.example"_string, "https://widget.example"_string, WebView::CookieJar::StorageAccessGrantLasts::Yes);
        EXPECT(jar->has_storage_access("https://first.example"_string, "https://widget.example"_string));
        EXPECT(!jar->has_storage_access("https://second.example"_string, "https://widget.example"_string));

        // The granted pair uses the widget's own cookies; another top-level site still gets its partition only.
        EXPECT_EQ(get_cookie(*jar, under_first), "own=1"_string);
        EXPECT_EQ(get_cookie(*jar, under_second), String {});

        // A grant that ends with the session is not written down.
        jar->grant_storage_access("https://second.example"_string, "https://widget.example"_string, WebView::CookieJar::StorageAccessGrantLasts::No);
        EXPECT_EQ(get_cookie(*jar, under_second), "own=1"_string);
    }

    {
        auto jar = TRY_OR_FAIL(WebView::CookieJar::create(*database));
        EXPECT(jar->has_storage_access("https://first.example"_string, "https://widget.example"_string));
        EXPECT(!jar->has_storage_access("https://second.example"_string, "https://widget.example"_string));

        // Deleting either site's data ends the grant.
        jar->delete_cookies_for_site("first.example"sv);
        EXPECT(!jar->has_storage_access("https://first.example"_string, "https://widget.example"_string));
    }

    {
        auto jar = TRY_OR_FAIL(WebView::CookieJar::create(*database));
        EXPECT(!jar->has_storage_access("https://first.example"_string, "https://widget.example"_string));
    }
}

TEST_CASE(host_only_cookie_is_stored_apart_from_domain_cookie_for_same_host)
{
    auto database = TRY_OR_FAIL(Database::Database::create_memory_backed());
    EXPECT_EQ(TRY_OR_FAIL(WebView::CookieJar::migrate_schema(*database)), Database::MigrationOutcome::Success);

    auto url = parse_url("https://www.example.com/"sv);
    auto set_cookie = [&](WebView::CookieJar& jar, StringView value, Optional<String> domain) {
        HTTP::Cookie::ParsedCookie cookie {
            .name = "a"_string,
            .value = MUST(String::from_utf8(value)),
            .expiry_time_from_expires_attribute = UnixDateTime::now() + AK::Duration::from_seconds(3600),
            .domain = move(domain),
            .path = "/"_string,
        };
        jar.set_cookie(url, cookie, HTTP::Cookie::Source::NonHttp, {}, HTTP::Cookie::SameSiteContext::same_site());
    };
    auto values = [](WebView::CookieJar& jar) {
        Vector<String> values;
        for (auto const& cookie : jar.get_all_cookies())
            values.append(cookie.value);
        quick_sort(values);
        return values;
    };

    {
        auto jar = TRY_OR_FAIL(WebView::CookieJar::create(*database));
        set_cookie(*jar, "domain"sv, "www.example.com"_string);
        set_cookie(*jar, "host-only"sv, {});
        EXPECT_EQ(values(*jar), (Vector { "domain"_string, "host-only"_string }));
    }

    auto jar = TRY_OR_FAIL(WebView::CookieJar::create(*database));
    EXPECT_EQ(values(*jar), (Vector { "domain"_string, "host-only"_string }));

    HTTP::Cookie::ParsedCookie expired_cookie {
        .name = "a"_string,
        .value = {},
        .expiry_time_from_expires_attribute = UnixDateTime::earliest(),
        .domain = "www.example.com"_string,
        .path = "/"_string,
    };
    jar->set_cookie(url, expired_cookie, HTTP::Cookie::Source::NonHttp, {}, HTTP::Cookie::SameSiteContext::same_site());
    EXPECT_EQ(values(*jar), Vector { "host-only"_string });
}

TEST_CASE(cookies_listed_for_a_page_are_deleted_by_key)
{
    auto jar = WebView::CookieJar::create();
    auto page_url = parse_url("https://www.example.com/shop/"sv);
    auto expires = UnixDateTime::now() + AK::Duration::from_seconds(3600);

    // A host-only cookie, an HttpOnly cookie and a cookie for the whole domain all belong to the page.
    jar->set_cookie(page_url, { .name = "host-only"_string, .value = "1"_string, .expiry_time_from_expires_attribute = expires }, HTTP::Cookie::Source::Http, {}, HTTP::Cookie::SameSiteContext::same_site());
    jar->set_cookie(page_url, { .name = "http-only"_string, .value = "1"_string, .expiry_time_from_expires_attribute = expires, .http_only_attribute_present = true }, HTTP::Cookie::Source::Http, {}, HTTP::Cookie::SameSiteContext::same_site());
    jar->set_cookie(page_url, { .name = "domain"_string, .value = "1"_string, .expiry_time_from_expires_attribute = expires, .domain = "example.com"_string, .path = "/"_string }, HTTP::Cookie::Source::Http, {}, HTTP::Cookie::SameSiteContext::same_site());

    auto other_url = parse_url("https://other.test/"sv);
    jar->set_cookie(other_url, { .name = "other"_string, .value = "1"_string, .expiry_time_from_expires_attribute = expires }, HTTP::Cookie::Source::Http, {}, HTTP::Cookie::SameSiteContext::same_site());

    auto page_cookies = jar->get_all_cookies_webdriver(page_url);
    EXPECT_EQ(page_cookies.size(), 3uz);

    for (auto const& cookie : page_cookies)
        EXPECT(jar->delete_cookie({ cookie.name, cookie.domain, cookie.host_only, cookie.path, cookie.partition_key }));

    EXPECT(jar->get_all_cookies_webdriver(page_url).is_empty());

    auto remaining = jar->get_all_cookies();
    EXPECT_EQ(remaining.size(), 1uz);
    EXPECT_EQ(remaining[0].name, "other"_string);
}

TEST_CASE(cookies_are_deleted_for_a_whole_site)
{
    auto jar = WebView::CookieJar::create();
    auto expires = UnixDateTime::now() + AK::Duration::from_seconds(3600);
    auto set = [&](StringView url, StringView name, Optional<String> domain = {}) {
        jar->set_cookie(parse_url(url), { .name = MUST(String::from_utf8(name)), .value = "1"_string, .expiry_time_from_expires_attribute = expires, .domain = move(domain), .path = "/"_string }, HTTP::Cookie::Source::Http, {}, HTTP::Cookie::SameSiteContext::same_site());
    };

    set("https://example.com/"sv, "root"sv);
    set("https://www.example.com/"sv, "www"sv);
    set("https://shop.example.com/cart/"sv, "domain"sv, "example.com"_string);
    set("https://example.org/"sv, "other"sv);
    set("https://notexample.com/"sv, "lookalike"sv);
    EXPECT_EQ(jar->get_all_cookies().size(), 5uz);

    EXPECT_EQ(jar->delete_cookies_for_site("example.com"sv), 3uz);

    auto remaining = jar->get_all_cookies();
    EXPECT_EQ(remaining.size(), 2uz);
    for (auto const& cookie : remaining)
        EXPECT(cookie.name == "other"sv || cookie.name == "lookalike"sv);
}

TEST_CASE(retrieval_finds_cookies_of_the_host_and_its_parent_domains_only)
{
    auto jar = WebView::CookieJar::create();
    auto expires = UnixDateTime::now() + AK::Duration::from_seconds(3600);
    auto set = [&](StringView url, StringView name, Optional<String> domain = {}) {
        jar->set_cookie(parse_url(url), { .name = MUST(String::from_utf8(name)), .value = "1"_string, .expiry_time_from_expires_attribute = expires, .domain = move(domain), .path = "/"_string }, HTTP::Cookie::Source::Http, {}, HTTP::Cookie::SameSiteContext::same_site());
    };

    set("https://a.b.example.com/"sv, "host"sv);
    set("https://a.b.example.com/"sv, "parent"sv, "b.example.com"_string);
    set("https://a.b.example.com/"sv, "site"sv, "example.com"_string);
    set("https://b.example.com/"sv, "sibling-host"sv);
    set("https://c.example.com/"sv, "other-host"sv);
    set("https://example.org/"sv, "other-site"sv);

    auto names = [&](StringView url) {
        Vector<String> names;
        for (auto const& cookie : jar->get_all_cookies_webdriver(parse_url(url)))
            names.append(cookie.name);
        quick_sort(names);
        return names;
    };

    EXPECT_EQ(names("https://a.b.example.com/"sv), (Vector { "host"_string, "parent"_string, "site"_string }));
    EXPECT_EQ(names("https://b.example.com/"sv), (Vector { "parent"_string, "sibling-host"_string, "site"_string }));
    EXPECT_EQ(names("https://c.example.com/"sv), (Vector { "other-host"_string, "site"_string }));
    EXPECT_EQ(names("https://example.com/"sv), (Vector { "site"_string }));

    // A deleted cookie leaves the index, and one set again comes back.
    EXPECT(jar->delete_cookie({ "host"_string, "a.b.example.com"_string, true, "/"_string, {} }));
    jar->expire_cookies_with_time_offset({});
    EXPECT_EQ(names("https://a.b.example.com/"sv), (Vector { "parent"_string, "site"_string }));
    set("https://a.b.example.com/"sv, "host"sv);
    EXPECT_EQ(names("https://a.b.example.com/"sv), (Vector { "host"_string, "parent"_string, "site"_string }));
}

TEST_CASE(cookie_usage_is_reported_per_site)
{
    auto jar = WebView::CookieJar::create();
    auto expires = UnixDateTime::now() + AK::Duration::from_seconds(3600);
    auto set = [&](StringView url, StringView name) {
        jar->set_cookie(parse_url(url), { .name = MUST(String::from_utf8(name)), .value = "1"_string, .expiry_time_from_expires_attribute = expires, .path = "/"_string }, HTTP::Cookie::Source::Http, {}, HTTP::Cookie::SameSiteContext::same_site());
    };

    set("https://example.com/"sv, "a"sv);
    set("https://www.example.com/"sv, "b"sv);
    set("https://example.co.uk/"sv, "c"sv);
    set("http://localhost/"sv, "d"sv);
    set("http://192.168.0.1/"sv, "e"sv);

    auto usage = jar->usage_by_site();
    EXPECT_EQ(usage.size(), 4uz);
    EXPECT_EQ(usage.get("example.com"sv)->cookies, 2uz);
    EXPECT_EQ(usage.get("example.co.uk"sv)->cookies, 1uz);
    EXPECT_EQ(usage.get("localhost"sv)->cookies, 1uz);
    EXPECT_EQ(usage.get("192.168.0.1"sv)->cookies, 1uz);
    EXPECT(usage.get("example.com"sv)->size > 0);
}

TEST_CASE(top_level_interactions_outlast_the_session_unless_private)
{
    auto database = TRY_OR_FAIL(Database::Database::create_memory_backed());
    EXPECT_EQ(TRY_OR_FAIL(WebView::CookieJar::migrate_schema(*database)), Database::MigrationOutcome::Success);

    {
        auto jar = TRY_OR_FAIL(WebView::CookieJar::create(*database));
        jar->record_top_level_interaction("https://provider.example"_string, WebView::CookieJar::StorageAccessGrantLasts::Yes);
        jar->record_top_level_interaction("https://private.example"_string, WebView::CookieJar::StorageAccessGrantLasts::No);
        EXPECT(jar->had_top_level_interaction("https://provider.example"_string));
        EXPECT(jar->had_top_level_interaction("https://private.example"_string));
    }

    {
        auto jar = TRY_OR_FAIL(WebView::CookieJar::create(*database));
        EXPECT(jar->had_top_level_interaction("https://provider.example"_string));
        EXPECT(!jar->had_top_level_interaction("https://private.example"_string));

        jar->delete_cookies_for_site("provider.example"sv);
        EXPECT(!jar->had_top_level_interaction("https://provider.example"_string));
    }

    {
        auto jar = TRY_OR_FAIL(WebView::CookieJar::create(*database));
        EXPECT(!jar->had_top_level_interaction("https://provider.example"_string));
    }
}
