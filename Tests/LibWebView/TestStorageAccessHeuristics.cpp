/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <LibTest/TestCase.h>
#include <LibURL/Parser.h>
#include <LibWebView/CookieJar.h>
#include <LibWebView/StorageAccessHeuristics.h>

static URL::Origin origin_of(StringView url)
{
    auto parsed_url = URL::Parser::basic_parse(url);
    VERIFY(parsed_url.has_value());
    return parsed_url->origin();
}

static Web::HTML::CrossProcessId next_document_id()
{
    static u64 next = 1;
    return { .namespace_id = 1, .local_id = next++ };
}

static void visit(WebView::StorageAccessHeuristics& heuristics, WebView::CookieJar& jar, StringView url, Vector<StringView> redirected_from = {})
{
    Vector<URL::URL> redirected_from_urls;
    for (auto redirect : redirected_from)
        redirected_from_urls.append(URL::Parser::basic_parse(redirect).release_value());
    heuristics.did_activate_top_level_document(origin_of(url), next_document_id(), redirected_from_urls, jar, false);
}

static void interact(WebView::StorageAccessHeuristics& heuristics, WebView::CookieJar& jar, StringView url)
{
    heuristics.did_interact_with_top_level_document(origin_of(url), jar, false);
}

TEST_CASE(sign_in_redirect_with_interaction_grants_the_provider_access_on_the_site)
{
    auto jar = WebView::CookieJar::create();
    WebView::StorageAccessHeuristics heuristics;
    visit(heuristics, *jar, "https://teams.example/"sv);
    visit(heuristics, *jar, "https://login.provider.test/authorize"sv);
    interact(heuristics, *jar, "https://login.provider.test/authorize"sv);
    visit(heuristics, *jar, "https://login.provider.test/kmsi"sv);
    visit(heuristics, *jar, "https://teams.example/start"sv);

    EXPECT(jar->has_storage_access("https://teams.example"_string, "https://provider.test"_string));
    EXPECT(!jar->has_storage_access("https://provider.test"_string, "https://teams.example"_string));
}

TEST_CASE(redirect_without_interaction_grants_nothing)
{
    auto jar = WebView::CookieJar::create();
    WebView::StorageAccessHeuristics heuristics;
    visit(heuristics, *jar, "https://shop.example/"sv);
    visit(heuristics, *jar, "https://tracker.test/bounce"sv);
    visit(heuristics, *jar, "https://shop.example/"sv);

    EXPECT(!jar->has_storage_access("https://shop.example"_string, "https://tracker.test"_string));
}

TEST_CASE(interaction_without_return_grants_nothing)
{
    auto jar = WebView::CookieJar::create();
    WebView::StorageAccessHeuristics heuristics;
    visit(heuristics, *jar, "https://news.example/"sv);
    visit(heuristics, *jar, "https://other.test/"sv);
    interact(heuristics, *jar, "https://other.test/"sv);
    visit(heuristics, *jar, "https://third.example/"sv);

    EXPECT(!jar->has_storage_access("https://news.example"_string, "https://other.test"_string));
    EXPECT(!jar->has_storage_access("https://third.example"_string, "https://other.test"_string));
}

TEST_CASE(insecure_sites_get_no_access)
{
    auto jar = WebView::CookieJar::create();
    WebView::StorageAccessHeuristics heuristics;
    visit(heuristics, *jar, "http://plain.example/"sv);
    visit(heuristics, *jar, "https://login.provider.test/"sv);
    interact(heuristics, *jar, "https://login.provider.test/"sv);
    visit(heuristics, *jar, "http://plain.example/"sv);

    EXPECT(!jar->has_storage_access("http://plain.example"_string, "https://provider.test"_string));
}

TEST_CASE(interaction_with_a_pop_up_grants_its_first_site_access_on_the_opener)
{
    auto jar = WebView::CookieJar::create();
    WebView::StorageAccessHeuristics pop_up;
    pop_up.set_opener_top_level_site(WebView::StorageAccessHeuristics::site_for(origin_of("https://app.example/"sv)));
    visit(pop_up, *jar, "https://login.provider.test/authorize"sv);
    EXPECT(!jar->has_storage_access("https://app.example"_string, "https://provider.test"_string));

    interact(pop_up, *jar, "https://login.provider.test/authorize"sv);
    EXPECT(jar->has_storage_access("https://app.example"_string, "https://provider.test"_string));
}

TEST_CASE(silent_sign_in_redirect_grants_a_provider_the_user_signed_in_with_before)
{
    auto jar = WebView::CookieJar::create();
    // The user signed in on the provider's own page some time ago, in another tab.
    WebView::StorageAccessHeuristics earlier_tab;
    visit(earlier_tab, *jar, "https://login.provider.test/authorize"sv);
    interact(earlier_tab, *jar, "https://login.provider.test/authorize"sv);

    // Now the app sends the user to the provider, which redirects straight back with HTTP redirects.
    WebView::StorageAccessHeuristics heuristics;
    visit(heuristics, *jar, "https://teams.cloud.example/"sv);
    visit(heuristics, *jar, "https://teams.cloud.example/v2/"sv, { "https://login.provider.test/authorize"sv, "https://login.provider.test/kmsi"sv });

    EXPECT(jar->has_storage_access("https://cloud.example"_string, "https://provider.test"_string));
    EXPECT(!jar->has_storage_access("https://provider.test"_string, "https://cloud.example"_string));
}

TEST_CASE(silent_sign_in_through_a_forwarding_page_grants_a_provider_the_user_signed_in_with_before)
{
    auto jar = WebView::CookieJar::create();
    WebView::StorageAccessHeuristics earlier_tab;
    visit(earlier_tab, *jar, "https://login.provider.test/"sv);
    interact(earlier_tab, *jar, "https://login.provider.test/"sv);

    WebView::StorageAccessHeuristics heuristics;
    visit(heuristics, *jar, "https://app.example/"sv);
    visit(heuristics, *jar, "https://login.provider.test/authorize"sv);
    visit(heuristics, *jar, "https://app.example/signed-in"sv);

    EXPECT(jar->has_storage_access("https://app.example"_string, "https://provider.test"_string));
}

TEST_CASE(redirect_back_through_a_site_without_interaction_grants_nothing)
{
    auto jar = WebView::CookieJar::create();
    WebView::StorageAccessHeuristics heuristics;
    visit(heuristics, *jar, "https://shop.example/"sv);
    visit(heuristics, *jar, "https://shop.example/product"sv, { "https://tracker.test/bounce"sv });

    EXPECT(!jar->has_storage_access("https://shop.example"_string, "https://tracker.test"_string));
}

TEST_CASE(redirect_to_another_site_grants_nothing)
{
    auto jar = WebView::CookieJar::create();
    WebView::StorageAccessHeuristics earlier_tab;
    visit(earlier_tab, *jar, "https://login.provider.test/"sv);
    interact(earlier_tab, *jar, "https://login.provider.test/"sv);

    WebView::StorageAccessHeuristics heuristics;
    visit(heuristics, *jar, "https://news.example/"sv);
    visit(heuristics, *jar, "https://shop.example/"sv, { "https://login.provider.test/authorize"sv });

    EXPECT(!jar->has_storage_access("https://shop.example"_string, "https://provider.test"_string));
    EXPECT(!jar->has_storage_access("https://news.example"_string, "https://provider.test"_string));
}

TEST_CASE(clearing_a_site_forgets_the_interaction_with_it)
{
    auto jar = WebView::CookieJar::create();
    WebView::StorageAccessHeuristics earlier_tab;
    visit(earlier_tab, *jar, "https://login.provider.test/"sv);
    interact(earlier_tab, *jar, "https://login.provider.test/"sv);
    EXPECT(jar->had_top_level_interaction("https://provider.test"_string));

    jar->delete_cookies_for_site("provider.test"sv);
    EXPECT(!jar->had_top_level_interaction("https://provider.test"_string));

    WebView::StorageAccessHeuristics heuristics;
    visit(heuristics, *jar, "https://app.example/"sv);
    visit(heuristics, *jar, "https://app.example/signed-in"sv, { "https://login.provider.test/authorize"sv });
    EXPECT(!jar->has_storage_access("https://app.example"_string, "https://provider.test"_string));
}

TEST_CASE(clearing_recent_data_forgets_recent_interactions)
{
    auto jar = WebView::CookieJar::create();
    WebView::StorageAccessHeuristics heuristics;
    visit(heuristics, *jar, "https://login.provider.test/"sv);
    interact(heuristics, *jar, "https://login.provider.test/"sv);
    jar->expire_cookies_accessed_since(UnixDateTime::now() - AK::Duration::from_seconds(60));

    EXPECT(!jar->had_top_level_interaction("https://provider.test"_string));
}
