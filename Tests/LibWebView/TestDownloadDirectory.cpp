/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/LexicalPath.h>
#include <LibCore/Directory.h>
#include <LibCore/File.h>
#include <LibCore/System.h>
#include <LibFileSystem/FileSystem.h>
#include <LibTest/TemporaryDirectory.h>
#include <LibTest/TestCase.h>
#include <LibWebView/DownloadDirectory.h>
#include <LibWebView/Settings.h>

#if !defined(AK_OS_WINDOWS)
#    include <unistd.h>
#endif

namespace {

// A home with a folder of the user's own and a protected folder of settings, which a symbolic link also reaches.
class TestHome {
public:
    TestHome()
        : m_home(MUST(FileSystem::real_path(m_directory.path().string())))
    {
        MUST(Core::Directory::create(join("Downloads/Projekt"sv), Core::Directory::CreateDirectories::Yes));
        MUST(Core::Directory::create(join(".config/autostart"sv), Core::Directory::CreateDirectories::Yes));
#if !defined(AK_OS_WINDOWS)
        MUST(Core::System::symlink(join(".config/autostart"sv), join("Autostart-Verknuepfung"sv)));
#endif
    }

    ByteString join(StringView path) const { return LexicalPath::join(m_home, path).string(); }

    WebView::DownloadDirectoryPolicy policy() const { return WebView::DownloadDirectoryPolicy { { join(".config"sv) } }; }

private:
    Test::TemporaryDirectory m_directory { "TestDownloadDirectory"sv };
    ByteString m_home;
};

}

// NB: Windows takes either separator and ignores case, the policy gives the folder with forward slashes and in the case
//     the file system stores, and the temporary folder may come as C:\WINDOWS\TEMP.
static ByteString with_forward_slashes(ByteString const& path)
{
#if defined(AK_OS_WINDOWS)
    return path.replace("\\"sv, "/"sv).to_lowercase();
#else
    return path.replace("\\"sv, "/"sv);
#endif
}

TEST_CASE(accepts_a_folder_of_the_user)
{
    TestHome home;
    auto policy = home.policy();

    EXPECT_EQ(with_forward_slashes(TRY_OR_FAIL(policy.check(home.join("Downloads"sv)))), with_forward_slashes(home.join("Downloads"sv)));
    EXPECT_EQ(with_forward_slashes(TRY_OR_FAIL(policy.check(home.join("Downloads/Projekt/"sv)))), with_forward_slashes(home.join("Downloads/Projekt"sv)));
    EXPECT(policy.is_usable(home.join("Downloads"sv)));

    // The probe that shows the folder takes files is gone again.
    auto entries = 0;
    MUST(Core::Directory::for_each_entry(home.join("Downloads"sv), Core::DirIterator::SkipParentAndBaseDir, [&](auto const&, auto const&) -> ErrorOr<IterationDecision> {
        ++entries;
        return IterationDecision::Continue;
    }));
    EXPECT_EQ(entries, 1);
}

TEST_CASE(refuses_what_is_no_usable_folder)
{
    TestHome home;
    auto policy = home.policy();

    EXPECT(policy.check(""sv).is_error());
    EXPECT(policy.check("Downloads"sv).is_error());
    EXPECT(policy.check(home.join("Fehlt"sv)).is_error());
    EXPECT(!policy.is_usable(home.join("Fehlt"sv)));
    EXPECT(policy.check("/tmp/\xff\xfe"sv).is_error());

    auto file = home.join("Datei.txt"sv);
    (void)MUST(Core::File::open(file, Core::File::OpenMode::Write, 0600));
    EXPECT(policy.check(file).is_error());
}

TEST_CASE(refuses_protected_folders)
{
    TestHome home;
    auto policy = home.policy();

    EXPECT(policy.check(home.join(".config"sv)).is_error());
    EXPECT(policy.check(home.join(".config/autostart"sv)).is_error());
#if !defined(AK_OS_WINDOWS)
    // A symbolic link does not lead around the protection.
    EXPECT(policy.check(home.join("Autostart-Verknuepfung"sv)).is_error());
    EXPECT(!policy.is_usable(home.join("Autostart-Verknuepfung"sv)));
#endif
    // The home itself, which holds the protected folder, is fine.
    EXPECT(!policy.check(home.join(""sv)).is_error());
}

#if !defined(AK_OS_WINDOWS)
TEST_CASE(refuses_a_folder_without_write_access)
{
    if (geteuid() == 0)
        return;

    TestHome home;
    auto policy = home.policy();
    auto read_only = home.join("Downloads/Projekt"sv);
    MUST(Core::System::chmod(read_only, 0500));
    EXPECT(policy.check(read_only).is_error());
    // Reading the folder still works, so it stays usable for the quick check; writing then fails the download.
    EXPECT(policy.is_usable(read_only));
    MUST(Core::System::chmod(read_only, 0700));
}
#endif

TEST_CASE(download_settings_are_kept)
{
    auto defaults = WebView::Settings::create_from_json(JsonObject {});
    EXPECT(defaults.download_directory().is_empty());
    EXPECT(!defaults.asks_where_to_save_downloads());

    auto json = MUST(JsonValue::from_string(R"({"downloads":{"directory":"/srv/Ablage","askWhereToSave":true}})"sv));
    auto settings = WebView::Settings::create_from_json(json);
    EXPECT_EQ(settings.download_directory(), "/srv/Ablage"sv);
    EXPECT(settings.asks_where_to_save_downloads());

    auto serialized = settings.serialize_json();
    auto downloads = serialized.as_object().get_object("downloads"sv);
    EXPECT(downloads.has_value());
    EXPECT_EQ(downloads->get_string("directory"sv), "/srv/Ablage"_string);
    EXPECT_EQ(downloads->get_bool("askWhereToSave"sv), true);

    // Values of the wrong type leave the defaults.
    auto invalid = MUST(JsonValue::from_string(R"({"downloads":{"directory":5,"askWhereToSave":"ja"}})"sv));
    auto fallback = WebView::Settings::create_from_json(invalid);
    EXPECT(fallback.download_directory().is_empty());
    EXPECT(!fallback.asks_where_to_save_downloads());
}
