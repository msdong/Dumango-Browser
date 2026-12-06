/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/LexicalPath.h>
#include <LibCore/StandardPaths.h>
#include <LibCore/System.h>
#include <LibFileSystem/FileSystem.h>
#include <LibTest/TestCase.h>
#include <LibWebView/Settings.h>

// NB: Settings that were never changed are not written.
static void remove_if_written(ByteString const& path)
{
    if (FileSystem::exists(path))
        MUST(FileSystem::remove(path, FileSystem::RecursionMode::Disallowed));
}

static ByteString temporary_settings_path(StringView name)
{
    auto path = LexicalPath::join(Core::StandardPaths::tempfile_directory(), ByteString::formatted("test-clear-on-exit-{}-{}.json", name, Core::System::getpid())).string();
    if (FileSystem::exists(path))
        remove_if_written(path);
    return path;
}

TEST_CASE(nothing_is_deleted_on_quit_until_the_user_chooses_it)
{
    auto path = temporary_settings_path("default"sv);
    auto settings = WebView::Settings::create(path);
    EXPECT(!settings.clear_on_exit().deletes_anything());
    EXPECT(!settings.clear_on_exit().deletes_site_data_of("example.com"sv));
    remove_if_written(path);
}

TEST_CASE(single_sites_cover_their_subdomains_only)
{
    WebView::ClearOnExitSettings choice;
    choice.delete_sites.append("example.com"_string);
    EXPECT(choice.deletes_anything());
    EXPECT(choice.deletes_site_data_of("example.com"sv));
    EXPECT(choice.deletes_site_data_of("mail.example.com"sv));
    // A look-alike domain is another site.
    EXPECT(!choice.deletes_site_data_of("badexample.com"sv));
    EXPECT(!choice.deletes_site_data_of("example.com.evil.org"sv));
    EXPECT(!choice.deletes_site_data_of("other.org"sv));

    choice.site_data = true;
    choice.keep_sites.append("bank.de"_string);
    EXPECT(choice.deletes_site_data_of("other.org"sv));
    EXPECT(!choice.deletes_site_data_of("bank.de"sv));
    EXPECT(!choice.deletes_site_data_of("www.bank.de"sv));
}

TEST_CASE(site_choices_are_kept_as_registrable_domains_and_persist)
{
    auto path = temporary_settings_path("sites"sv);
    {
        auto settings = WebView::Settings::create(path);
        settings.set_site_clear_on_exit("https://www.Example.com/login"sv, WebView::Settings::SiteClearOnExit::Delete);
        settings.set_site_clear_on_exit("mail.bank.de"sv, WebView::Settings::SiteClearOnExit::Keep);
        settings.set_site_clear_on_exit("not a site"sv, WebView::Settings::SiteClearOnExit::Delete);
        settings.set_site_clear_on_exit("file:///etc/passwd"sv, WebView::Settings::SiteClearOnExit::Delete);
        EXPECT_EQ(settings.clear_on_exit().delete_sites.size(), 1u);
        EXPECT_EQ(settings.clear_on_exit().delete_sites.first(), "example.com"sv);
        EXPECT_EQ(settings.clear_on_exit().keep_sites.first(), "bank.de"sv);
        EXPECT(settings.site_clear_on_exit("shop.example.com"sv) == WebView::Settings::SiteClearOnExit::Delete);

        // Choosing again moves a site from one list to the other.
        settings.set_site_clear_on_exit("example.com"sv, WebView::Settings::SiteClearOnExit::Keep);
        EXPECT(settings.clear_on_exit().delete_sites.is_empty());
        EXPECT_EQ(settings.clear_on_exit().keep_sites.size(), 2u);

        auto choice = settings.clear_on_exit();
        choice.history = true;
        choice.cache = true;
        settings.set_clear_on_exit(move(choice));
    }
    {
        auto settings = WebView::Settings::create(path);
        EXPECT(settings.clear_on_exit().history);
        EXPECT(settings.clear_on_exit().cache);
        EXPECT(!settings.clear_on_exit().site_data);
        EXPECT_EQ(settings.clear_on_exit().keep_sites.size(), 2u);
        EXPECT(settings.site_clear_on_exit("example.com"sv) == WebView::Settings::SiteClearOnExit::Keep);
        settings.set_site_clear_on_exit("example.com"sv, WebView::Settings::SiteClearOnExit::Default);
        EXPECT(settings.site_clear_on_exit("example.com"sv) == WebView::Settings::SiteClearOnExit::Default);
    }
    remove_if_written(path);
}

TEST_CASE(a_site_in_both_lists_of_a_hand_edited_file_is_deleted)
{
    auto json = JsonValue::from_string(R"({"clearOnExit": {"siteData": false, "deleteSites": ["a.example", "a.example", 5], "keepSites": ["a.example", "b.example"]}})"sv).release_value();
    auto settings = WebView::Settings::create_from_json(json);
    EXPECT_EQ(settings.clear_on_exit().delete_sites.size(), 1u);
    EXPECT_EQ(settings.clear_on_exit().keep_sites.size(), 1u);
    EXPECT_EQ(settings.clear_on_exit().keep_sites.first(), "b.example"sv);
}
