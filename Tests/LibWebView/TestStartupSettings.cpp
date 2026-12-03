/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/JsonArray.h>
#include <AK/JsonObject.h>
#include <AK/LexicalPath.h>
#include <LibCore/File.h>
#include <LibCore/StandardPaths.h>
#include <LibCore/System.h>
#include <LibFileSystem/FileSystem.h>
#include <LibTest/TestCase.h>
#include <LibURL/Parser.h>
#include <LibWebView/Settings.h>

static ByteString settings_path()
{
    return LexicalPath::join(Core::StandardPaths::tempfile_directory(), ByteString::formatted("test-startup-settings-{}.json", Core::System::getpid())).string();
}

static void remove_settings_file()
{
    if (FileSystem::exists(settings_path()))
        MUST(FileSystem::remove(settings_path(), FileSystem::RecursionMode::Disallowed));
}

static void write_settings_file(StringView contents)
{
    auto file = MUST(Core::File::open(settings_path(), Core::File::OpenMode::Write));
    MUST(file->write_until_depleted(contents.bytes()));
}

TEST_CASE(restoring_the_previous_session_is_off_by_default)
{
    remove_settings_file();

    auto settings = WebView::Settings::create(settings_path());
    EXPECT(!settings.restore_previous_session());
}

TEST_CASE(restoring_the_previous_session_is_persistent)
{
    remove_settings_file();

    {
        auto settings = WebView::Settings::create(settings_path());
        settings.set_restore_previous_session(true);
    }

    {
        auto settings = WebView::Settings::create(settings_path());
        EXPECT(settings.restore_previous_session());
        settings.set_restore_previous_session(false);
    }

    auto settings = WebView::Settings::create(settings_path());
    EXPECT(!settings.restore_previous_session());
    remove_settings_file();
}

TEST_CASE(a_non_boolean_saved_value_leaves_restoring_off)
{
    remove_settings_file();
    write_settings_file(R"({"restorePreviousSession":"yes"})"sv);

    auto settings = WebView::Settings::create(settings_path());
    EXPECT(!settings.restore_previous_session());
    remove_settings_file();
}

TEST_CASE(a_blocked_host_can_be_allowed_on_one_site)
{
    remove_settings_file();

    auto settings = WebView::Settings::create(settings_path());
    settings.set_custom_content_blocker_filters("||ads.example^\n\n! my notes\n"_string);

    MUST(settings.set_content_blocker_host_allowed_on_site("Cdn.Tracker.example"sv, "news.example.org"sv, true));
    EXPECT_EQ(settings.custom_content_blocker_filters(), "||ads.example^\n\n! my notes\n@@||cdn.tracker.example^$domain=news.example.org\n"sv);
    EXPECT_EQ(settings.content_blocker_hosts_allowed_on_site("news.example.org"sv), Vector { "cdn.tracker.example"_string });
    EXPECT(settings.content_blocker_hosts_allowed_on_site("other.example"sv).is_empty());

    // Allowing it again changes nothing.
    MUST(settings.set_content_blocker_host_allowed_on_site("cdn.tracker.example"sv, "news.example.org"sv, true));
    EXPECT_EQ(settings.content_blocker_hosts_allowed_on_site("news.example.org"sv).size(), 1uz);

    // Blocking it again removes only its rule, and leaves the user's own lines as they were.
    MUST(settings.set_content_blocker_host_allowed_on_site("cdn.tracker.example"sv, "news.example.org"sv, false));
    EXPECT_EQ(settings.custom_content_blocker_filters(), "||ads.example^\n\n! my notes\n"sv);

    EXPECT(settings.set_content_blocker_host_allowed_on_site(""sv, "news.example.org"sv, true).is_error());
    remove_settings_file();
}

TEST_CASE(a_blocked_element_rule_is_added_to_the_own_filters)
{
    remove_settings_file();

    auto settings = WebView::Settings::create(settings_path());
    settings.set_custom_content_blocker_filters("||ads.example^\n\n! my notes\n"_string);

    MUST(settings.add_custom_content_blocker_filter("  welt.de##div.ad-slot  "sv));
    EXPECT_EQ(settings.custom_content_blocker_filters(), "||ads.example^\n\n! my notes\nwelt.de##div.ad-slot\n"sv);

    // The same rule again changes nothing.
    MUST(settings.add_custom_content_blocker_filter("welt.de##div.ad-slot"sv));
    EXPECT_EQ(settings.custom_content_blocker_filters(), "||ads.example^\n\n! my notes\nwelt.de##div.ad-slot\n"sv);

    EXPECT(settings.add_custom_content_blocker_filter("a##b\n||evil.example^"sv).is_error());
    EXPECT(settings.add_custom_content_blocker_filter(""sv).is_error());
    remove_settings_file();
}

TEST_CASE(hidden_elements_are_listed_per_site_and_can_be_shown_again)
{
    remove_settings_file();

    auto settings = WebView::Settings::create(settings_path());
    settings.set_custom_content_blocker_filters("||ads.example^\nwelt.de##div.ad-slot\n##.everywhere\nexample.org,welt.de##iframe[src^=\"https://ads.example/\"]\nwelt.de#@#div.kept\nwelt.de##+js(noop)\n~welt.de##.not-here\n! welt.de##div.comment\n"_string);

    // Rules for the site hold on its subdomains, but neither on other sites nor on hosts that only end alike.
    Vector<String> expected { "welt.de##div.ad-slot"_string, "example.org,welt.de##iframe[src^=\"https://ads.example/\"]"_string };
    EXPECT_EQ(settings.element_hiding_rules_for_host("www.welt.de"sv), expected);
    EXPECT_EQ(settings.element_hiding_rules_for_host("welt.de"sv), expected);
    EXPECT(settings.element_hiding_rules_for_host("notwelt.de"sv).is_empty());
    EXPECT_EQ(settings.element_hiding_rules_for_host("example.org"sv).size(), 1uz);

    // A hidden layer goes with the rule that lets the page scroll again, added at once.
    Vector<String> layer { "spiegel.de##div[id^=\"sp_message_container_\"]"_string, "spiegel.de##html:style(overflow: auto !important)"_string };
    MUST(settings.add_custom_content_blocker_filters(layer));
    EXPECT_EQ(settings.element_hiding_rules_for_host("www.spiegel.de"sv), layer);
    EXPECT(!WebView::Settings::is_scroll_unlock_rule(layer[0]));
    EXPECT(WebView::Settings::is_scroll_unlock_rule(layer[1]));
    EXPECT(WebView::Settings::is_scroll_unlock_rule("spiegel.de##body:style(overflow: auto !important; position: static !important)"sv));

    // Showing the elements again takes out just their rules and keeps every other line.
    MUST(settings.remove_custom_content_blocker_filters(layer));
    MUST(settings.remove_custom_content_blocker_filters(expected));
    EXPECT_EQ(settings.custom_content_blocker_filters(), "||ads.example^\n##.everywhere\nwelt.de#@#div.kept\nwelt.de##+js(noop)\n~welt.de##.not-here\n! welt.de##div.comment\n"sv);
    remove_settings_file();
}

TEST_CASE(ublock_origin_lists_follow_easylist_in_older_profiles)
{
    remove_settings_file();
    write_settings_file(R"({"contentBlockers":{"enabled":true,"builtInLists":{"easyList":true,"easyPrivacy":true}}})"sv);
    auto settings = WebView::Settings::create(settings_path());
    EXPECT(settings.content_blocker_list("uBlockFilters"sv)->enabled);
    EXPECT(settings.content_blocker_list("uBlockQuickFixes"sv)->enabled);
    EXPECT(!settings.content_blocker_list("uBlockCookies"sv)->enabled);
    remove_settings_file();

    write_settings_file(R"({"contentBlockers":{"enabled":true,"builtInLists":{"easyList":true,"uBlockFilters":false}}})"sv);
    auto chosen = WebView::Settings::create(settings_path());
    EXPECT(!chosen.content_blocker_list("uBlockFilters"sv)->enabled);
    EXPECT(chosen.content_blocker_list("uBlockPrivacy"sv)->enabled);
    remove_settings_file();

    write_settings_file(R"({"contentBlockers":{"enabled":false,"builtInLists":{"easyList":false}}})"sv);
    auto without = WebView::Settings::create(settings_path());
    EXPECT(!without.content_blocker_list("uBlockFilters"sv)->enabled);
    remove_settings_file();
}

TEST_CASE(https_only_is_turned_on_once_for_an_older_profile)
{
    remove_settings_file();
    write_settings_file(R"({"configVariables":{"security.https_only_mode":false,"security.certificates.offer_to_trust_self_signed":true}})"sv);

    {
        auto settings = WebView::Settings::create(settings_path());
        EXPECT(settings.config_variable_as_bool(WebView::ConfigVariableID::HttpsOnlyMode));
        // The other settings stay as they were.
        EXPECT(settings.config_variable_as_bool(WebView::ConfigVariableID::OfferToTrustSelfSignedCertificates));
        // The user turns it off again, which lasts.
        settings.set_config_variable(WebView::ConfigVariableID::HttpsOnlyMode, false);
    }

    auto settings = WebView::Settings::create(settings_path());
    EXPECT(!settings.config_variable_as_bool(WebView::ConfigVariableID::HttpsOnlyMode));
    remove_settings_file();
}

TEST_CASE(passwords_lock_after_a_quarter_of_an_hour_by_default)
{
    remove_settings_file();
    write_settings_file(R"({"configVariables":{"security.passwords.lock_after_minutes":5000}})"sv);

    // A value out of range keeps the default; at most a day is allowed, and 0 never locks.
    auto settings = WebView::Settings::create(settings_path());
    EXPECT_EQ(settings.config_variable_as_integer<u32>(WebView::ConfigVariableID::LockSecretsAfterMinutes), 15u);
    settings.set_config_variable(WebView::ConfigVariableID::LockSecretsAfterMinutes, 0);
    EXPECT_EQ(settings.config_variable_as_integer<u32>(WebView::ConfigVariableID::LockSecretsAfterMinutes), 0u);
    remove_settings_file();
}

TEST_CASE(a_bank_is_its_exact_https_origin)
{
    remove_settings_file();
    write_settings_file(R"({"bankingSites":["https://banking.bank.example","alte-bank.example"]})"sv);
    auto settings = WebView::Settings::create(settings_path());
    auto is_bank = [&](StringView url) { return settings.is_banking_url(URL::Parser::basic_parse(url).release_value()); };

    EXPECT(is_bank("https://banking.bank.example/login"sv));
    EXPECT(!is_bank("https://www.bank.example/"sv));
    EXPECT(!is_bank("http://banking.bank.example/"sv));
    EXPECT(!is_bank("https://banking.bank.example:8443/"sv));
    // An entry of the first version is a registrable domain, which keeps covering its hosts.
    EXPECT(is_bank("https://login.alte-bank.example/"sv));
    EXPECT(!is_bank("https://alte-bank.example.evil.example/"sv));
    remove_settings_file();
}
