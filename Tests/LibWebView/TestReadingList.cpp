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
#include <LibWebView/ReadingList.h>

static ByteString reading_list_path()
{
    return LexicalPath::join(Core::StandardPaths::tempfile_directory(), ByteString::formatted("test-reading-list-{}.json", Core::System::getpid())).string();
}

static void remove_reading_list_file()
{
    if (FileSystem::exists(reading_list_path()))
        MUST(FileSystem::remove(reading_list_path(), FileSystem::RecursionMode::Disallowed));
}

static WebView::ReadingListEntry article(StringView url, StringView title)
{
    WebView::ReadingListEntry entry;
    entry.url = MUST(String::from_utf8(url));
    entry.title = MUST(String::from_utf8(title));
    entry.content_html = "<p>Text</p>"_string;
    entry.word_count = 1;
    entry.added_at = UnixDateTime::now();
    return entry;
}

TEST_CASE(articles_are_kept_newest_first_and_saved_again_in_place)
{
    remove_reading_list_file();
    auto list = WebView::ReadingList::create(reading_list_path());

    auto first = list.add(article("https://example.com/a"sv, "A"sv));
    auto second = list.add(article("https://example.com/b"sv, "B"sv));
    EXPECT_NE(first, second);
    EXPECT_EQ(list.entries().size(), 2uz);
    EXPECT_EQ(list.entries()[0].title, "B"sv);

    // Saving an article of the same address again keeps its id and moves it to the top.
    EXPECT_EQ(list.add(article("https://example.com/a"sv, "A, updated"sv)), first);
    EXPECT_EQ(list.entries().size(), 2uz);
    EXPECT_EQ(list.entries()[0].title, "A, updated"sv);
    EXPECT_EQ(list.find_by_url("https://example.com/a"sv)->id, first);

    remove_reading_list_file();
}

TEST_CASE(the_reading_list_survives_a_restart)
{
    remove_reading_list_file();
    u64 id = 0;
    {
        auto list = WebView::ReadingList::create(reading_list_path());
        id = list.add(article("https://example.com/a"sv, "A"sv));
        list.add(article("https://example.com/b"sv, "B"sv));
        EXPECT(list.set_read(id, true));
    }

    auto list = WebView::ReadingList::create(reading_list_path());
    EXPECT_EQ(list.entries().size(), 2uz);
    auto entry = list.find(id);
    VERIFY(entry.has_value());
    EXPECT(entry->read);
    EXPECT_EQ(entry->content_html, "<p>Text</p>"sv);

    // A new article never takes the id of one that was kept.
    EXPECT(list.add(article("https://example.com/c"sv, "C"sv)) > id);

    EXPECT(list.remove(id));
    EXPECT(!list.remove(id));
    EXPECT(!list.set_read(id, false));
    EXPECT_EQ(WebView::ReadingList::create(reading_list_path()).entries().size(), 2uz);

    remove_reading_list_file();
}
