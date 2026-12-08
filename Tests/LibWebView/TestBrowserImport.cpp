/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/LexicalPath.h>
#include <LibCore/Directory.h>
#include <LibCore/File.h>
#include <LibCore/StandardPaths.h>
#include <LibCore/System.h>
#include <LibDatabase/Database.h>
#include <LibFileSystem/FileSystem.h>
#include <LibTest/TestCase.h>
#include <LibWebView/BrowserImport.h>

// NB: The profiles lie where Firefox and Brave keep them on Linux; on Windows the import looks in AppData instead.
#if !defined(AK_OS_WINDOWS)
static ByteString home()
{
    return LexicalPath::join(Core::StandardPaths::tempfile_directory(), ByteString::formatted("test-browser-import-{}", Core::System::getpid())).string();
}

static void remove_home()
{
    if (FileSystem::exists(home()))
        MUST(FileSystem::remove(home(), FileSystem::RecursionMode::Allowed));
}

static void write_file(ByteString const& path, StringView contents)
{
    MUST(Core::Directory::create(LexicalPath { LexicalPath { path }.dirname() }, Core::Directory::CreateDirectories::Yes));
    auto file = MUST(Core::File::open(path, Core::File::OpenMode::Write));
    MUST(file->write_until_depleted(contents.bytes()));
}

static void run(Database::Database& database, StringView sql)
{
    auto statement = MUST(database.prepare_statement(sql));
    database.execute_statement(statement, {});
}

static WebView::ImportSearchRoots roots()
{
    return { home(), LexicalPath::join(home(), ".config"sv).string(), {}, {} };
}

static WebView::ImportSource const& source(Vector<WebView::ImportSource> const& sources, StringView id)
{
    auto index = sources.find_first_index_if([&](auto const& source) { return source.id == id; });
    VERIFY(index.has_value());
    return sources[*index];
}

TEST_CASE(firefox_and_chromium_bookmarks_and_history_are_read)
{
    remove_home();

    // A Firefox profile, as profiles.ini names it, with a toolbar bookmark in a folder, a tag and two visits.
    auto firefox = LexicalPath::join(home(), ".mozilla/firefox"sv).string();
    write_file(LexicalPath::join(firefox, "profiles.ini"sv).string(), "[Profile0]\nName=default-release\nIsRelative=1\nPath=abc.default-release\nDefault=1\n"sv);
    auto firefox_profile = LexicalPath::join(firefox, "abc.default-release"sv).string();
    MUST(Core::Directory::create(LexicalPath { firefox_profile }, Core::Directory::CreateDirectories::Yes));
    {
        auto database = MUST(Database::Database::create(firefox_profile, "places"sv));
        run(database, "CREATE TABLE moz_places (id INTEGER PRIMARY KEY, url TEXT, title TEXT, last_visit_date INTEGER, hidden INTEGER DEFAULT 0);"sv);
        run(database, "CREATE TABLE moz_bookmarks (id INTEGER PRIMARY KEY, type INTEGER, fk INTEGER, parent INTEGER, position INTEGER, title TEXT, guid TEXT);"sv);
        run(database, "INSERT INTO moz_places VALUES (1, 'https://codeberg.org/', 'Codeberg', 1700000000000000, 0), (2, 'https://example.org/', 'Beispiel', 1600000000000000, 0), (3, 'place:tag=x', NULL, NULL, 0);"sv);
        run(database, "INSERT INTO moz_bookmarks VALUES (1, 2, NULL, 0, 0, '', 'root________'), (3, 2, NULL, 1, 1, 'toolbar', 'toolbar_____'), (4, 2, NULL, 1, 2, 'tags', 'tags________'),"
                      " (10, 2, NULL, 3, 0, 'Arbeit', 'folder000001'), (11, 1, 1, 10, 0, 'Codeberg', 'bookmark0001'), (12, 1, 2, 3, 1, 'Beispiel', 'bookmark0002'), (13, 1, 3, 4, 0, 'x', 'bookmark0003');"sv);
    }
    // NB: The database is named as Firefox names it.
    MUST(FileSystem::move_file(LexicalPath::join(firefox_profile, "places.sqlite"sv).string(), LexicalPath::join(firefox_profile, "places.db"sv).string()));
    // A Chromium profile, as Brave keeps it.
    auto brave = LexicalPath::join(home(), ".config/BraveSoftware/Brave-Browser/Default"sv).string();
    write_file(LexicalPath::join(brave, "Bookmarks"sv).string(), R"({"roots":{"bookmark_bar":{"children":[{"type":"url","name":"Wikipedia","url":"https://de.wikipedia.org/"},{"type":"folder","name":"Leer","children":[]},{"type":"url","name":"Intern","url":"chrome://settings"}]},"other":{"children":[]}}})"sv);
    {
        auto database = MUST(Database::Database::create(brave, "History"sv));
        run(database, "CREATE TABLE urls (id INTEGER PRIMARY KEY, url TEXT, title TEXT, last_visit_time INTEGER, hidden INTEGER DEFAULT 0);"sv);
        run(database, "INSERT INTO urls VALUES (1, 'https://de.wikipedia.org/', 'Wikipedia', 13345000000000000, 0);"sv);
    }
    MUST(FileSystem::move_file(LexicalPath::join(brave, "History"sv).string(), LexicalPath::join(brave, "History.db"sv).string()));

    auto sources = WebView::find_import_sources(roots());
    EXPECT_EQ(sources.size(), 2uz);

    auto const& firefox_source = source(sources, "firefox"sv);
    auto firefox_bookmarks = MUST(WebView::read_imported_bookmarks(firefox_source));
    auto serialized = firefox_bookmarks.serialized();
    EXPECT(serialized.contains("Lesezeichen-Symbolleiste"sv));
    EXPECT(serialized.contains("\"Arbeit\""sv));
    EXPECT(serialized.contains("https://codeberg.org/"sv));
    EXPECT(serialized.contains("https://example.org/"sv));
    EXPECT(!serialized.contains("place:"sv));
    auto firefox_history = MUST(WebView::read_imported_history(firefox_source, 10));
    EXPECT_EQ(firefox_history.size(), 2uz);
    EXPECT_EQ(firefox_history[0].url, "https://codeberg.org/"sv);
    EXPECT_EQ(firefox_history[0].visited_at.seconds_since_epoch(), 1700000000);

    auto const& brave_source = source(sources, "brave"sv);
    auto brave_bookmarks = MUST(WebView::read_imported_bookmarks(brave_source)).serialized();
    EXPECT(brave_bookmarks.contains("https://de.wikipedia.org/"sv));
    EXPECT(!brave_bookmarks.contains("chrome://"sv));
    EXPECT(!brave_bookmarks.contains("\"Leer\""sv));
    auto brave_history = MUST(WebView::read_imported_history(brave_source, 10));
    EXPECT_EQ(brave_history.size(), 1uz);
    // 13345000000000000 microseconds since 1601 is 1700526400 seconds since 1970.
    EXPECT_EQ(brave_history[0].visited_at.seconds_since_epoch(), 1700526400);

    remove_home();
}

#endif

TEST_CASE(exported_passwords_are_read_from_csv)
{
    auto logins = MUST(WebView::parse_password_csv("\xEF\xBB\xBFname,url,username,password,note\n"
                                                   "Beispiel,https://example.com/login,anna,\"geheim, \"\"sehr\"\"\",\n"
                                                   "Ohne,https://example.org/,,nur-passwort,\r\n"
                                                   "Kaputt,keine url,ben,x,\n"
                                                   "Leer,https://example.net/,carla,,\n"sv));
    EXPECT_EQ(logins.size(), 2uz);
    EXPECT_EQ(logins[0].origin, "https://example.com"sv);
    EXPECT_EQ(logins[0].username, "anna"sv);
    EXPECT_EQ(logins[0].password, "geheim, \"sehr\""sv);
    EXPECT_EQ(logins[1].username, ""sv);

    // Firefox names its columns differently.
    auto firefox = MUST(WebView::parse_password_csv("\"url\",\"username\",\"password\",\"httpRealm\"\n\"https://codeberg.org\",\"dora\",\"pw\",\"\"\n"sv));
    EXPECT_EQ(firefox.size(), 1uz);
    EXPECT_EQ(firefox[0].origin, "https://codeberg.org"sv);

    EXPECT(WebView::parse_password_csv("a,b\n1,2\n"sv).is_error());
}
