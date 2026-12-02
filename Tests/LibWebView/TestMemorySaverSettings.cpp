/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/JsonObject.h>
#include <AK/JsonValue.h>
#include <AK/LexicalPath.h>
#include <LibCore/File.h>
#include <LibCore/StandardPaths.h>
#include <LibCore/System.h>
#include <LibFileSystem/FileSystem.h>
#include <LibTest/TestCase.h>
#include <LibWebView/Settings.h>

static ByteString settings_path()
{
    return LexicalPath::join(Core::StandardPaths::tempfile_directory(), ByteString::formatted("test-memory-saver-settings-{}.json", Core::System::getpid())).string();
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

static WebView::MemorySaverMode mode_from_file(StringView contents)
{
    remove_settings_file();
    write_settings_file(contents);
    auto settings = WebView::Settings::create(settings_path());
    auto mode = settings.tab_settings().memory_saver_mode;
    remove_settings_file();
    return mode;
}

TEST_CASE(memory_saver_is_balanced_by_default)
{
    remove_settings_file();
    auto settings = WebView::Settings::create(settings_path());
    EXPECT_EQ(settings.tab_settings().memory_saver_mode, WebView::MemorySaverMode::Balanced);
    EXPECT_EQ(settings.tab_settings().discard_hidden_tabs_after_minutes, 60u);
    remove_settings_file();
}

TEST_CASE(memory_saver_takes_over_the_minutes_of_older_settings)
{
    EXPECT_EQ(mode_from_file(R"({"tabs":{"discardHiddenTabsAfterMinutes":0}})"sv), WebView::MemorySaverMode::Off);
    EXPECT_EQ(mode_from_file(R"({"tabs":{"discardHiddenTabsAfterMinutes":30}})"sv), WebView::MemorySaverMode::Maximum);
    EXPECT_EQ(mode_from_file(R"({"tabs":{"discardHiddenTabsAfterMinutes":120}})"sv), WebView::MemorySaverMode::Balanced);
    EXPECT_EQ(mode_from_file(R"({"tabs":{"discardHiddenTabsAfterMinutes":480}})"sv), WebView::MemorySaverMode::Moderate);
}

TEST_CASE(memory_saver_mode_wins_over_the_minutes)
{
    EXPECT_EQ(mode_from_file(R"({"tabs":{"discardHiddenTabsAfterMinutes":0,"memorySaverMode":"maximum"}})"sv), WebView::MemorySaverMode::Maximum);
    EXPECT_EQ(mode_from_file(R"({"tabs":{"memorySaverMode":"unbekannt"}})"sv), WebView::MemorySaverMode::Balanced);
}

TEST_CASE(memory_saver_mode_is_persistent_with_its_minutes)
{
    remove_settings_file();
    {
        auto settings = WebView::Settings::create(settings_path());
        auto tab_settings = settings.tab_settings();
        tab_settings.memory_saver_mode = WebView::MemorySaverMode::Moderate;
        settings.set_tab_settings(tab_settings);
    }
    auto contents = MUST(MUST(Core::File::open(settings_path(), Core::File::OpenMode::Read))->read_until_eof());
    auto json = MUST(JsonValue::from_string(contents));
    auto tabs = json.as_object().get_object("tabs"sv);
    EXPECT(tabs.has_value());
    EXPECT_EQ(tabs->get_string("memorySaverMode"sv), "moderate"_string);
    EXPECT_EQ(tabs->get_integer<u32>("discardHiddenTabsAfterMinutes"sv), 240u);
    auto settings = WebView::Settings::create(settings_path());
    EXPECT_EQ(settings.tab_settings().memory_saver_mode, WebView::MemorySaverMode::Moderate);
    remove_settings_file();
}
