/*
 * Copyright (c) 2027-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/JsonObject.h>
#include <AK/LexicalPath.h>
#include <LibCore/File.h>
#include <LibCore/StandardPaths.h>
#include <LibCore/System.h>
#include <LibFileSystem/FileSystem.h>
#include <LibTest/TestCase.h>
#include <LibWebView/Utilities.h>

class TemporaryDirectory {
public:
    TemporaryDirectory()
        : m_path(LexicalPath::join(Core::StandardPaths::tempfile_directory(), ByteString::formatted("test-json-file-{}", Core::System::getpid())).string())
    {
        remove();
        MUST(Core::System::mkdir(m_path, 0700));
    }
    ~TemporaryDirectory() { remove(); }
    ByteString const& path() const { return m_path; }

private:
    void remove()
    {
        if (FileSystem::exists(m_path))
            MUST(FileSystem::remove(m_path, FileSystem::RecursionMode::Allowed));
    }

    ByteString m_path;
};

static ByteString read_file(ByteString const& path)
{
    auto file = MUST(Core::File::open(path, Core::File::OpenMode::Read));
    auto contents = MUST(file->read_until_eof());
    return ByteString { contents.bytes() };
}

static JsonObject object_with(StringView value)
{
    JsonObject object;
    object.set("value"sv, value);
    return object;
}

TEST_CASE(a_json_file_is_replaced_in_one_step)
{
    TemporaryDirectory directory;
    auto path = LexicalPath::join(directory.path(), "new"sv, "Settings.json"sv).string();

    TRY_OR_FAIL(WebView::write_json_file(path, object_with("a long first value"sv)));
    EXPECT_EQ(read_file(path), R"({"value":"a long first value"})"sv);

    // Whoever has the old file open goes on reading all of it.
    auto old_file = TRY_OR_FAIL(Core::File::open(path, Core::File::OpenMode::Read));
    TRY_OR_FAIL(WebView::write_json_file(path, object_with("second"sv)));
    EXPECT_EQ(read_file(path), R"({"value":"second"})"sv);
#if !defined(AK_OS_WINDOWS)
    auto old_contents = TRY_OR_FAIL(old_file->read_until_eof());
    EXPECT_EQ(StringView { old_contents.bytes() }, R"({"value":"a long first value"})"sv);
    EXPECT_EQ(TRY_OR_FAIL(Core::System::stat(path)).st_mode & 0777, 0600u);
#endif
    EXPECT(!FileSystem::exists(ByteString::formatted("{}.tmp", path)));
}

#if !defined(AK_OS_WINDOWS)
TEST_CASE(a_link_to_a_json_file_stays_a_link)
{
    TemporaryDirectory directory;
    auto target = LexicalPath::join(directory.path(), "Elsewhere.json"sv).string();
    auto link = LexicalPath::join(directory.path(), "Settings.json"sv).string();
    TRY_OR_FAIL(WebView::write_json_file(target, object_with("first"sv)));
    TRY_OR_FAIL(Core::System::symlink(target, link));

    TRY_OR_FAIL(WebView::write_json_file(link, object_with("second"sv)));
    EXPECT(FileSystem::is_link(link));
    EXPECT_EQ(read_file(target), R"({"value":"second"})"sv);
}
#endif
