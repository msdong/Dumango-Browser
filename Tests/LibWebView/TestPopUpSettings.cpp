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

TEST_CASE(pop_ups_are_blocked_until_the_user_says_otherwise)
{
    auto path = LexicalPath::join(Core::StandardPaths::tempfile_directory(), ByteString::formatted("test-pop-ups-{}.json", Core::System::getpid())).string();
    if (FileSystem::exists(path))
        MUST(FileSystem::remove(path, FileSystem::RecursionMode::Disallowed));
    {
        auto settings = WebView::Settings::create(path);
        EXPECT(settings.blocks_pop_ups());
        EXPECT(settings.blocks_pop_ups_for_host("example.com"_string));
        settings.set_host_permission(WebView::HostSetting::PopUps, "example.com"_string, true);
        EXPECT(!settings.blocks_pop_ups_for_host("example.com"_string));
        EXPECT(settings.blocks_pop_ups_for_host("other.example"_string));
        settings.set_blocks_pop_ups(false);
        EXPECT(!settings.blocks_pop_ups_for_host("other.example"_string));
        settings.set_host_permission(WebView::HostSetting::PopUps, "kept.example"_string, false);
        // A site the user kept from pop-ups stays kept from them, whatever the setting for all sites.
        EXPECT(settings.blocks_pop_ups_for_host("kept.example"_string));
    }
    // The choices survive a restart.
    auto settings = WebView::Settings::create(path);
    EXPECT(!settings.blocks_pop_ups());
    EXPECT(!settings.blocks_pop_ups_for_host("example.com"_string));
    EXPECT(settings.blocks_pop_ups_for_host("kept.example"_string));
    MUST(FileSystem::remove(path, FileSystem::RecursionMode::Disallowed));
}

TEST_CASE(settings_from_before_the_switch_block_pop_ups)
{
    auto json = MUST(JsonValue::from_string(R"({"popUpsPerHost":{"allowed.example":true}})"sv));
    auto content = WebView::Settings::parse_content_settings(json);
    EXPECT(content.block_pop_ups);
    EXPECT_EQ(content.pop_ups_per_host.get("allowed.example"sv), true);

    auto invalid = MUST(JsonValue::from_string(R"({"blockPopUps":"no"})"sv));
    EXPECT(WebView::Settings::parse_content_settings(invalid).block_pop_ups);
}
