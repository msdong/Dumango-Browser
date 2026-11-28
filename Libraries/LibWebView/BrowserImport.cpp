/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/JsonObject.h>
#include <AK/LexicalPath.h>
#include <AK/QuickSort.h>
#include <AK/Random.h>
#include <AK/ScopeGuard.h>
#include <LibCore/Directory.h>
#include <LibCore/Environment.h>
#include <LibCore/File.h>
#include <LibCore/StandardPaths.h>
#include <LibCore/System.h>
#include <LibDatabase/Database.h>
#include <LibFileSystem/FileSystem.h>
#include <LibURL/Parser.h>
#include <LibWebView/BrowserImport.h>

namespace WebView {

static ByteString join(ByteString const& base, StringView path)
{
    return LexicalPath::join(base, path).string();
}

// https://support.mozilla.org/kb/profiles-where-firefox-stores-user-data
// profiles.ini names the profiles, and an [Install…] section the one the installation uses by default.
static Optional<ByteString> default_firefox_profile(ByteString const& firefox_directory)
{
    auto file = Core::File::open(join(firefox_directory, "profiles.ini"sv), Core::File::OpenMode::Read);
    if (file.is_error())
        return {};
    auto contents = file.value()->read_until_eof();
    if (contents.is_error())
        return {};

    Optional<ByteString> install_default;
    Optional<ByteString> default_profile;
    Vector<ByteString> profiles;
    bool in_install = false;
    Optional<StringView> path;
    bool path_is_relative = true;
    bool is_default = false;
    auto finish_section = [&] {
        if (!path.has_value())
            return;
        auto profile = path_is_relative ? join(firefox_directory, *path) : ByteString { *path };
        if (is_default && !default_profile.has_value())
            default_profile = profile;
        profiles.append(move(profile));
    };
    for (auto line : StringView { contents.value().bytes() }.lines()) {
        line = line.trim_whitespace();
        if (line.starts_with('[')) {
            finish_section();
            in_install = line.starts_with("[Install"sv);
            path.clear();
            path_is_relative = true;
            is_default = false;
            continue;
        }
        auto separator = line.find('=');
        if (!separator.has_value())
            continue;
        auto key = line.substring_view(0, *separator);
        auto value = line.substring_view(*separator + 1);
        if (in_install && key == "Default"sv)
            install_default = join(firefox_directory, value);
        else if (key == "Path"sv)
            path = value;
        else if (key == "IsRelative"sv)
            path_is_relative = value != "0"sv;
        else if (key == "Default"sv)
            is_default = value == "1"sv;
    }
    finish_section();

    for (auto const& candidate : { install_default, default_profile }) {
        if (candidate.has_value() && FileSystem::exists(join(*candidate, "places.sqlite"sv)))
            return candidate;
    }
    for (auto const& candidate : profiles) {
        if (FileSystem::exists(join(candidate, "places.sqlite"sv)))
            return candidate;
    }
    return {};
}

Vector<ImportSource> find_import_sources(ImportSearchRoots const& roots)
{
    Vector<ImportSource> sources;
    auto add = [&](StringView id, StringView name, ImportBrowserKind kind, ByteString directory) {
        if (sources.first_matching([&](auto const& source) { return source.id == id; }).has_value())
            return;
        auto marker = kind == ImportBrowserKind::Firefox ? "places.sqlite"sv : "Bookmarks"sv;
        auto history = kind == ImportBrowserKind::Firefox ? "places.sqlite"sv : "History"sv;
        if (!FileSystem::exists(join(directory, marker)) && !FileSystem::exists(join(directory, history)))
            return;
        sources.append({ MUST(String::from_utf8(id)), MUST(String::from_utf8(name)), kind, move(directory) });
    };
    auto add_firefox = [&](ByteString const& firefox_directory) {
        if (auto profile = default_firefox_profile(firefox_directory); profile.has_value())
            add("firefox"sv, "Firefox"sv, ImportBrowserKind::Firefox, profile.release_value());
    };
    auto add_chromium = [&](StringView id, StringView name, ByteString const& user_data_directory) {
        // NB: Opera keeps its profile right in its directory, the others in a "Default" profile within it.
        auto default_profile = join(user_data_directory, "Default"sv);
        add(id, name, ImportBrowserKind::Chromium, FileSystem::exists(default_profile) ? default_profile : user_data_directory);
    };

#if defined(AK_OS_WINDOWS)
    add_firefox(join(roots.app_data, "Mozilla/Firefox"sv));
    add_chromium("chrome"sv, "Google Chrome"sv, join(roots.local_app_data, "Google/Chrome/User Data"sv));
    add_chromium("brave"sv, "Brave"sv, join(roots.local_app_data, "BraveSoftware/Brave-Browser/User Data"sv));
    add_chromium("opera"sv, "Opera"sv, join(roots.app_data, "Opera Software/Opera Stable"sv));
#elif defined(AK_OS_MACOS)
    auto application_support = join(roots.home, "Library/Application Support"sv);
    add_firefox(join(application_support, "Firefox"sv));
    add_chromium("chrome"sv, "Google Chrome"sv, join(application_support, "Google/Chrome"sv));
    add_chromium("brave"sv, "Brave"sv, join(application_support, "BraveSoftware/Brave-Browser"sv));
    add_chromium("opera"sv, "Opera"sv, join(application_support, "com.operasoftware.Opera"sv));
#else
    (void)roots.app_data;
    (void)roots.local_app_data;
    add_firefox(join(roots.home, ".mozilla/firefox"sv));
    add_firefox(join(roots.config, "mozilla/firefox"sv));
    add_firefox(join(roots.home, ".var/app/org.mozilla.firefox/.mozilla/firefox"sv));
    add_firefox(join(roots.home, ".var/app/org.mozilla.firefox/config/mozilla/firefox"sv));
    add_firefox(join(roots.home, "snap/firefox/common/.mozilla/firefox"sv));
    add_chromium("chrome"sv, "Google Chrome"sv, join(roots.config, "google-chrome"sv));
    add_chromium("chrome"sv, "Google Chrome"sv, join(roots.home, ".var/app/com.google.Chrome/config/google-chrome"sv));
    add_chromium("brave"sv, "Brave"sv, join(roots.config, "BraveSoftware/Brave-Browser"sv));
    add_chromium("brave"sv, "Brave"sv, join(roots.home, ".var/app/com.brave.Browser/config/BraveSoftware/Brave-Browser"sv));
    add_chromium("opera"sv, "Opera"sv, join(roots.config, "opera"sv));
    add_chromium("opera"sv, "Opera"sv, join(roots.home, ".var/app/com.opera.Opera/config/opera"sv));
#endif
    return sources;
}

Vector<ImportSource> find_import_sources()
{
    ImportSearchRoots roots;
    roots.home = Core::StandardPaths::home_directory();
    roots.config = Core::StandardPaths::config_directory();
    roots.app_data = Core::Environment::get("APPDATA"sv).map([](auto value) { return ByteString { value }; }).value_or({});
    roots.local_app_data = Core::Environment::get("LOCALAPPDATA"sv).map([](auto value) { return ByteString { value }; }).value_or({});
    return find_import_sources(roots);
}

static ErrorOr<void> copy_file(ByteString const& destination, ByteString const& source)
{
    auto input = TRY(Core::File::open(source, Core::File::OpenMode::Read));
    auto output = TRY(Core::File::open(destination, Core::File::OpenMode::Write | Core::File::OpenMode::Truncate));
    TRY(Core::System::fchmod(output->fd(), 0600));
    Array<u8, 64 * KiB> buffer;
    while (true) {
        auto bytes = TRY(input->read_some(buffer));
        if (bytes.is_empty())
            break;
        TRY(output->write_until_depleted(bytes));
    }
    return {};
}

// A copy of a database of the other browser, which may be open and hold it locked, with its write-ahead log, so that
// what it wrote last is in the copy too. The copy goes when this does.
class DatabaseCopy {
public:
    static ErrorOr<DatabaseCopy> create(ByteString const& path)
    {
        if (!FileSystem::exists(path))
            return Error::from_string_literal("The database is not there");
        auto directory = join(Core::StandardPaths::tempfile_directory(), ByteString::formatted("dumango-import-{}-{:016x}", Core::System::getpid(), get_random<u64>()));
        TRY(Core::Directory::create(LexicalPath { directory }, Core::Directory::CreateDirectories::Yes, 0700));
        ArmedScopeGuard remove_directory = [&] { (void)FileSystem::remove(directory, FileSystem::RecursionMode::Allowed); };
        TRY(copy_file(join(directory, "import.db"sv), path));
        for (auto suffix : { "-wal"sv, "-shm"sv }) {
            auto companion = ByteString::formatted("{}{}", path, suffix);
            if (FileSystem::exists(companion))
                TRY(copy_file(ByteString::formatted("{}{}", join(directory, "import.db"sv), suffix), companion));
        }
        remove_directory.disarm();
        auto database = TRY(Database::Database::create(directory, "import"sv));
        return DatabaseCopy { move(directory), move(database) };
    }

    DatabaseCopy(DatabaseCopy&&) = default;
    ~DatabaseCopy()
    {
        if (m_directory.is_empty())
            return;
        m_database = nullptr;
        (void)FileSystem::remove(m_directory, FileSystem::RecursionMode::Allowed);
    }

    Database::Database& database() { return *m_database; }

private:
    DatabaseCopy(ByteString directory, NonnullRefPtr<Database::Database> database)
        : m_directory(move(directory))
        , m_database(move(database))
    {
    }

    ByteString m_directory;
    RefPtr<Database::Database> m_database;
};

// A folder at the top of another browser's bookmarks, and the name it gets here.
struct RootFolder {
    StringView key;
    StringView title;
};

static bool is_importable_url(StringView url)
{
    return url.starts_with("http://"sv) || url.starts_with("https://"sv) || url.starts_with("file://"sv);
}

static JsonObject bookmark_item(String title, String url)
{
    JsonObject item;
    item.set("type"sv, "bookmark"sv);
    item.set("title"sv, move(title));
    item.set("url"sv, move(url));
    return item;
}

static JsonObject folder_item(String title, JsonArray children)
{
    JsonObject item;
    item.set("type"sv, "folder"sv);
    item.set("title"sv, move(title));
    item.set("children"sv, move(children));
    return item;
}

// https://firefox-source-docs.mozilla.org/browser/components/places/
static ErrorOr<JsonArray> read_firefox_bookmarks(ImportSource const& source)
{
    auto copy = TRY(DatabaseCopy::create(join(source.profile_directory, "places.sqlite"sv)));
    auto& database = copy.database();

    struct Node {
        i64 id;
        i64 parent;
        i64 position;
        i64 type;
        String title;
        String url;
        String guid;
    };
    Vector<Node> nodes;
    auto statement = TRY(database.prepare_statement(
        "SELECT b.id, b.parent, b.position, b.type, COALESCE(b.title, ''), COALESCE(p.url, ''), COALESCE(b.guid, '') "
        "FROM moz_bookmarks b LEFT JOIN moz_places p ON b.fk = p.id;"sv));
    database.execute_statement(statement, [&](auto statement_id) -> ErrorOr<void> {
        nodes.append({
            database.result_column<i64>(statement_id, 0),
            database.result_column<i64>(statement_id, 1),
            database.result_column<i64>(statement_id, 2),
            database.result_column<i64>(statement_id, 3),
            database.result_column<String>(statement_id, 4),
            database.result_column<String>(statement_id, 5),
            database.result_column<String>(statement_id, 6),
        });
        return {};
    });

    // NB: Type 1 is a bookmark and 2 a folder. The roots below the root are the menu, the toolbar, the unsorted and the
    //     mobile bookmarks; the tags are folders of their own, which are left out.
    Function<JsonArray(i64)> children_of = [&](i64 parent) {
        Vector<Node const*> children;
        for (auto const& node : nodes) {
            if (node.parent == parent && node.id != parent)
                children.append(&node);
        }
        quick_sort(children, [](auto const* a, auto const* b) { return a->position < b->position; });
        JsonArray items;
        for (auto const* child : children) {
            if (child->type == 1 && is_importable_url(child->url))
                items.must_append(bookmark_item(child->title, child->url));
            else if (child->type == 2 && child->guid != "tags________"sv) {
                auto grandchildren = children_of(child->id);
                if (!grandchildren.is_empty())
                    items.must_append(folder_item(child->title, move(grandchildren)));
            }
        }
        return items;
    };

    static constexpr Array<RootFolder, 4> roots { {
        { "toolbar_____"sv, "Lesezeichen-Symbolleiste"sv },
        { "menu________"sv, "Lesezeichen-Menü"sv },
        { "unfiled_____"sv, "Weitere Lesezeichen"sv },
        { "mobile______"sv, "Mobile Lesezeichen"sv },
    } };
    JsonArray items;
    for (auto const& [guid, title] : roots) {
        auto root = nodes.first_matching([&](auto const& node) { return node.guid == guid; });
        if (!root.has_value())
            continue;
        auto children = children_of(root->id);
        if (!children.is_empty())
            items.must_append(folder_item(MUST(String::from_utf8(title)), move(children)));
    }
    return items;
}

// https://source.chromium.org/chromium/chromium/src/+/main:components/bookmarks/browser/bookmark_codec.cc
static ErrorOr<JsonArray> read_chromium_bookmarks(ImportSource const& source)
{
    auto file = TRY(Core::File::open(join(source.profile_directory, "Bookmarks"sv), Core::File::OpenMode::Read));
    auto contents = TRY(file->read_until_eof());
    auto json = TRY(JsonValue::from_string(contents));
    if (!json.is_object())
        return Error::from_string_literal("The bookmarks are not an object");
    auto roots = json.as_object().get_object("roots"sv);
    if (!roots.has_value())
        return Error::from_string_literal("The bookmarks have no roots");

    Function<JsonArray(JsonArray const&)> convert = [&](JsonArray const& children) {
        JsonArray items;
        children.for_each([&](JsonValue const& value) {
            if (!value.is_object())
                return;
            auto const& node = value.as_object();
            auto type = node.get_string("type"sv).value_or({});
            auto title = node.get_string("name"sv).value_or({});
            if (type == "url"sv) {
                auto url = node.get_string("url"sv).value_or({});
                if (is_importable_url(url))
                    items.must_append(bookmark_item(move(title), move(url)));
            } else if (type == "folder"sv) {
                if (auto grandchildren = node.get_array("children"sv); grandchildren.has_value()) {
                    auto converted = convert(*grandchildren);
                    if (!converted.is_empty())
                        items.must_append(folder_item(move(title), move(converted)));
                }
            }
        });
        return items;
    };

    static constexpr Array<RootFolder, 3> root_names { {
        { "bookmark_bar"sv, "Lesezeichenleiste"sv },
        { "other"sv, "Weitere Lesezeichen"sv },
        { "synced"sv, "Mobile Lesezeichen"sv },
    } };
    JsonArray items;
    for (auto const& [key, title] : root_names) {
        auto root = roots->get_object(key);
        if (!root.has_value())
            continue;
        auto children = root->get_array("children"sv);
        if (!children.has_value())
            continue;
        auto converted = convert(*children);
        if (!converted.is_empty())
            items.must_append(folder_item(MUST(String::from_utf8(title)), move(converted)));
    }
    return items;
}

ErrorOr<JsonArray> read_imported_bookmarks(ImportSource const& source)
{
    if (source.kind == ImportBrowserKind::Firefox)
        return read_firefox_bookmarks(source);
    return read_chromium_bookmarks(source);
}

ErrorOr<Vector<ImportedVisit>> read_imported_history(ImportSource const& source, size_t limit)
{
    bool const is_firefox = source.kind == ImportBrowserKind::Firefox;
    auto copy = TRY(DatabaseCopy::create(join(source.profile_directory, is_firefox ? "places.sqlite"sv : "History"sv)));
    auto& database = copy.database();

    // NB: Firefox counts microseconds since 1970, Chromium microseconds since 1601.
    auto statement = TRY(database.prepare_statement(is_firefox
            ? ByteString::formatted("SELECT url, COALESCE(title, ''), last_visit_date FROM moz_places WHERE last_visit_date IS NOT NULL AND hidden = 0 ORDER BY last_visit_date DESC LIMIT {};", limit)
            : ByteString::formatted("SELECT url, COALESCE(title, ''), last_visit_time FROM urls WHERE hidden = 0 AND last_visit_time > 0 ORDER BY last_visit_time DESC LIMIT {};", limit)));
    static constexpr i64 microseconds_from_1601_to_1970 = 11'644'473'600'000'000;

    Vector<ImportedVisit> visits;
    database.execute_statement(statement, [&](auto statement_id) -> ErrorOr<void> {
        auto url = database.result_column<String>(statement_id, 0);
        if (!is_importable_url(url))
            return {};
        auto time = database.result_column<i64>(statement_id, 2);
        if (!is_firefox)
            time -= microseconds_from_1601_to_1970;
        visits.append({ move(url), database.result_column<String>(statement_id, 1), UnixDateTime::from_milliseconds_since_epoch(time / 1000) });
        return {};
    });
    return visits;
}

// https://www.rfc-editor.org/rfc/rfc4180
static Vector<Vector<String>> parse_csv(StringView text)
{
    Vector<Vector<String>> rows;
    Vector<String> row;
    StringBuilder field;
    bool in_quotes = false;
    bool row_has_content = false;
    auto end_field = [&] {
        row.append(MUST(field.to_string()));
        field.clear();
    };
    for (size_t i = 0; i < text.length(); ++i) {
        auto c = text[i];
        if (in_quotes) {
            if (c == '"') {
                if (i + 1 < text.length() && text[i + 1] == '"') {
                    field.append('"');
                    ++i;
                } else {
                    in_quotes = false;
                }
            } else {
                field.append(c);
            }
            continue;
        }
        if (c == '"') {
            in_quotes = true;
            row_has_content = true;
        } else if (c == ',') {
            end_field();
            row_has_content = true;
        } else if (c == '\n' || c == '\r') {
            if (c == '\r' && i + 1 < text.length() && text[i + 1] == '\n')
                ++i;
            if (row_has_content || !field.is_empty()) {
                end_field();
                rows.append(move(row));
            }
            row = {};
            row_has_content = false;
        } else {
            field.append(c);
            row_has_content = true;
        }
    }
    if (row_has_content || !field.is_empty()) {
        end_field();
        rows.append(move(row));
    }
    return rows;
}

ErrorOr<Vector<ImportedLogin>> parse_password_csv(StringView text)
{
    // NB: A UTF-8 byte order mark, as some exports begin with, is not part of the first column's name.
    if (text.starts_with("\xEF\xBB\xBF"sv))
        text = text.substring_view(3);
    auto rows = parse_csv(text);
    if (rows.is_empty())
        return Error::from_string_literal("The file is empty");

    auto column = [&](std::initializer_list<StringView> names) -> Optional<size_t> {
        for (size_t i = 0; i < rows[0].size(); ++i) {
            for (auto name : names) {
                if (rows[0][i].bytes_as_string_view().trim_whitespace().equals_ignoring_ascii_case(name))
                    return i;
            }
        }
        return {};
    };
    auto url_column = column({ "url"sv, "origin"sv, "login_uri"sv, "website"sv });
    auto username_column = column({ "username"sv, "login_username"sv, "user"sv });
    auto password_column = column({ "password"sv, "login_password"sv });
    if (!url_column.has_value() || !password_column.has_value())
        return Error::from_string_literal("The file has no url and password columns");

    Vector<ImportedLogin> logins;
    for (size_t i = 1; i < rows.size(); ++i) {
        auto const& row = rows[i];
        auto get = [&](Optional<size_t> index) -> String {
            return index.has_value() && *index < row.size() ? row[*index] : String {};
        };
        auto url = URL::Parser::basic_parse(get(url_column));
        auto password = get(password_column);
        if (!url.has_value() || password.is_empty() || !url->scheme().is_one_of("http"sv, "https"sv))
            continue;
        logins.append({ url->origin().serialize(), get(username_column), move(password) });
    }
    return logins;
}

}
