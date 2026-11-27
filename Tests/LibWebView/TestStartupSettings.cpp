/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/LexicalPath.h>
#include <LibCore/File.h>
#include <LibCore/StandardPaths.h>
#include <LibCore/System.h>
#include <LibFileSystem/FileSystem.h>
#include <LibTest/TestCase.h>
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
