/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/Base64.h>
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
#include <LibCrypto/Cipher/AESCBC.h>
#include <LibCrypto/Cipher/AESGCM.h>
#include <LibCrypto/Hash/Hash.h>
#include <LibCrypto/KDF/PBKDF2.h>
#include <LibDatabase/Database.h>
#include <LibFileSystem/FileSystem.h>
#include <LibURL/Parser.h>
#include <LibWebView/BrowserImport.h>
#include <LibWebView/SystemKeystore.h>

#if defined(AK_OS_WINDOWS)
#    include <AK/Windows.h>
#    include <dpapi.h>
#endif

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

static Optional<ByteString> last_used_chromium_profile(ByteString const& user_data_directory)
{
    auto file = Core::File::open(join(user_data_directory, "Local State"sv), Core::File::OpenMode::Read);
    if (file.is_error())
        return {};
    auto contents = file.value()->read_until_eof();
    if (contents.is_error())
        return {};
    auto json = JsonValue::from_string(contents.value());
    if (json.is_error() || !json.value().is_object())
        return {};
    auto profile = json.value().as_object().get_object("profile"sv);
    auto last_used = profile.has_value() ? profile->get_string("last_used"sv) : Optional<String> {};
    // A name with a path in it does not name a profile of this directory.
    if (!last_used.has_value() || last_used->is_empty() || last_used->contains('/') || last_used->contains('\\') || last_used->bytes_as_string_view() == ".."sv)
        return {};
    auto directory = join(user_data_directory, *last_used);
    if (!FileSystem::exists(join(directory, "Bookmarks"sv)) && !FileSystem::exists(join(directory, "History"sv)) && !FileSystem::exists(join(directory, "Login Data"sv)))
        return {};
    return directory;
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
        // NB: The profile the user used last, as "Local State" names it, such as "Profile 1"; otherwise the "Default" one.
        //     Opera keeps its profile right in its directory.
        if (auto last_used = last_used_chromium_profile(user_data_directory); last_used.has_value()) {
            add(id, name, ImportBrowserKind::Chromium, last_used.release_value());
            return;
        }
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

// https://source.chromium.org/chromium/chromium/src/+/main:components/os_crypt/sync/os_crypt_linux.cc
// NB: On Linux the key is derived from a secret in the keyring ("v11"), or from a fixed one where there is no keyring
//     ("v10"); on Windows it is a random key sealed with DPAPI in "Local State", and the values are AES-256-GCM.
ByteBuffer chromium_password_key(ReadonlyBytes secret)
{
    return MUST(Crypto::KDF::pbkdf2_hmac_sha1(secret, "saltysalt"sv.bytes(), 1, 16));
}

Optional<String> decrypt_chromium_password(ReadonlyBytes value, ChromiumPasswordKeys const& keys)
{
    if (value.size() < 3)
        return {};
    auto prefix = StringView { value.slice(0, 3) };
    auto rest = value.slice(3);
    Optional<ByteBuffer> plaintext;
    if (keys.windows_key.has_value() && prefix.is_one_of("v10"sv, "v11"sv)) {
        if (auto opened = Crypto::Cipher::aes_256_gcm_open(*keys.windows_key, rest); !opened.is_error())
            plaintext = opened.release_value();
    } else if (prefix == "v11"sv && keys.keyring_key.has_value()) {
        static constexpr Array<u8, 16> iv { ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ' };
        if (auto decrypted = Crypto::Cipher::aes_128_cbc_decrypt(*keys.keyring_key, iv, rest); !decrypted.is_error())
            plaintext = decrypted.release_value();
    } else if (prefix == "v10"sv && !keys.windows_key.has_value()) {
        static constexpr Array<u8, 16> iv { ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ' };
        auto fixed_key = chromium_password_key("peanuts"sv.bytes());
        if (auto decrypted = Crypto::Cipher::aes_128_cbc_decrypt(fixed_key, iv, rest); !decrypted.is_error())
            plaintext = decrypted.release_value();
    }
    if (!plaintext.has_value())
        return {};
    auto password = String::from_utf8(StringView { plaintext->bytes() });
    if (password.is_error())
        return {};
    return password.release_value();
}

#if defined(AK_OS_WINDOWS)
static Optional<ByteBuffer> unprotect_with_dpapi(ReadonlyBytes sealed)
{
    DATA_BLOB input { static_cast<DWORD>(sealed.size()), const_cast<BYTE*>(sealed.data()) };
    DATA_BLOB output {};
    if (!CryptUnprotectData(&input, nullptr, nullptr, nullptr, nullptr, 0, &output))
        return {};
    auto key = ByteBuffer::copy(ReadonlyBytes { output.pbData, output.cbData });
    SecureZeroMemory(output.pbData, output.cbData);
    LocalFree(output.pbData);
    if (key.is_error())
        return {};
    return key.release_value();
}

// The key in "Local State" beside the profile, sealed with DPAPI after the prefix "DPAPI".
static Optional<ByteBuffer> windows_password_key(ImportSource const& source)
{
    auto profile = LexicalPath { source.profile_directory };
    for (auto const& directory : { profile.parent().string(), profile.string() }) {
        auto file = Core::File::open(join(directory, "Local State"sv), Core::File::OpenMode::Read);
        if (file.is_error())
            continue;
        auto contents = file.value()->read_until_eof();
        if (contents.is_error())
            continue;
        auto json = JsonValue::from_string(contents.value());
        if (json.is_error() || !json.value().is_object())
            continue;
        auto os_crypt = json.value().as_object().get_object("os_crypt"sv);
        auto encoded = os_crypt.has_value() ? os_crypt->get_string("encrypted_key"sv) : Optional<String> {};
        if (!encoded.has_value())
            continue;
        auto sealed = decode_base64(*encoded);
        if (sealed.is_error() || !sealed.value().bytes().starts_with("DPAPI"sv.bytes()))
            continue;
        return unprotect_with_dpapi(sealed.value().bytes().slice(5));
    }
    return {};
}
#endif

// https://firefox-source-docs.mozilla.org/security/nss/legacy/nss_tech_notes/nss_tech_note8/
// NB: Firefox seals each saved login with a key it keeps in key4.db, itself sealed with PBES2 (PBKDF2 with SHA-256 and
//     AES-256-CBC) under the user's primary password, empty unless the user set one. Only that empty one is tried here.
namespace {

struct DER {
    u8 tag { 0 };
    ReadonlyBytes content;
};

// One DER element at the start of the bytes, and what follows it.
Optional<DER> read_der(ReadonlyBytes& bytes)
{
    if (bytes.size() < 2)
        return {};
    u8 tag = bytes[0];
    size_t length = bytes[1];
    size_t offset = 2;
    if (length & 0x80) {
        size_t count = length & 0x7f;
        if (count == 0 || count > 4 || bytes.size() < 2 + count)
            return {};
        length = 0;
        for (size_t i = 0; i < count; ++i)
            length = (length << 8) | bytes[2 + i];
        offset += count;
    }
    if (bytes.size() < offset + length)
        return {};
    DER element { tag, bytes.slice(offset, length) };
    bytes = bytes.slice(offset + length);
    return element;
}

Vector<DER> der_children(ReadonlyBytes content)
{
    Vector<DER> children;
    while (!content.is_empty()) {
        auto child = read_der(content);
        if (!child.has_value())
            return {};
        children.append(*child);
    }
    return children;
}

u64 der_integer(ReadonlyBytes content)
{
    u64 value = 0;
    for (auto byte : content)
        value = (value << 8) | byte;
    return value;
}

constexpr u8 oid_pbes2[] = { 0x2a, 0x86, 0x48, 0x86, 0xf7, 0x0d, 0x01, 0x05, 0x0d };
constexpr u8 oid_des_ede3_cbc[] = { 0x2a, 0x86, 0x48, 0x86, 0xf7, 0x0d, 0x03, 0x07 };
constexpr u8 oid_aes_256_cbc[] = { 0x60, 0x86, 0x48, 0x01, 0x65, 0x03, 0x04, 0x01, 0x2a };

// SEQUENCE { SEQUENCE { pkcs5PBES2, SEQUENCE { SEQUENCE { pbkdf2, SEQUENCE { salt, iterations, keyLength, prf } },
//            SEQUENCE { aes256-CBC, iv } } }, ciphertext }
Optional<ByteBuffer> decrypt_pbes2(ReadonlyBytes der, ReadonlyBytes global_salt)
{
    auto top = read_der(der);
    if (!top.has_value())
        return {};
    auto outer = der_children(top->content);
    if (outer.size() != 2)
        return {};
    auto algorithm = der_children(outer[0].content);
    if (algorithm.size() != 2 || algorithm[0].content != ReadonlyBytes { oid_pbes2, sizeof(oid_pbes2) })
        return {};
    auto parameters = der_children(algorithm[1].content);
    if (parameters.size() != 2)
        return {};
    auto kdf = der_children(parameters[0].content);
    auto cipher = der_children(parameters[1].content);
    if (kdf.size() != 2 || cipher.size() != 2)
        return {};
    auto kdf_parameters = der_children(kdf[1].content);
    if (kdf_parameters.size() < 2)
        return {};
    auto salt = kdf_parameters[0].content;
    auto iterations = der_integer(kdf_parameters[1].content);
    size_t key_length = kdf_parameters.size() >= 3 && kdf_parameters[2].tag == 0x02 ? der_integer(kdf_parameters[2].content) : 32;
    if (iterations == 0 || iterations > 10'000'000 || key_length != 32)
        return {};

    // The password is the SHA-1 of the global salt and the primary password, which is empty here.
    auto password = ::Crypto::Hash::digest(::Crypto::Hash::HashKind::SHA1, global_salt);
    auto key = Crypto::KDF::pbkdf2_hmac_sha256(password.bytes(), salt, static_cast<u32>(iterations), key_length);
    if (key.is_error())
        return {};
    // NB: NSS keeps the IV without the tag and length of its OCTET STRING, which belong to it.
    ByteBuffer iv;
    iv.append(0x04);
    iv.append(static_cast<u8>(cipher[1].content.size()));
    iv.append(cipher[1].content);
    if (iv.size() != 16)
        return {};
    auto plaintext = Crypto::Cipher::aes_cbc_decrypt(key.value(), iv, outer[1].content);
    if (plaintext.is_error())
        return {};
    return plaintext.release_value();
}

// SEQUENCE { keyId, SEQUENCE { des-ede3-cbc or aes256-cbc, iv }, ciphertext }
Optional<String> decrypt_firefox_field(StringView base64, ReadonlyBytes key)
{
    auto decoded = decode_base64(base64);
    if (decoded.is_error())
        return {};
    ReadonlyBytes bytes = decoded.value();
    auto top = read_der(bytes);
    if (!top.has_value())
        return {};
    auto parts = der_children(top->content);
    if (parts.size() != 3)
        return {};
    auto algorithm = der_children(parts[1].content);
    if (algorithm.size() != 2)
        return {};
    ErrorOr<ByteBuffer> plaintext = Error::from_string_literal("Unknown cipher");
    if (algorithm[0].content == ReadonlyBytes { oid_des_ede3_cbc, sizeof(oid_des_ede3_cbc) } && key.size() >= 24)
        plaintext = Crypto::Cipher::des_ede3_cbc_decrypt(key.slice(0, 24), algorithm[1].content, parts[2].content);
    else if (algorithm[0].content == ReadonlyBytes { oid_aes_256_cbc, sizeof(oid_aes_256_cbc) } && key.size() >= 32)
        plaintext = Crypto::Cipher::aes_cbc_decrypt(key.slice(0, 32), algorithm[1].content, parts[2].content);
    if (plaintext.is_error())
        return {};
    auto text = String::from_utf8(StringView { plaintext.value().bytes() });
    if (text.is_error())
        return {};
    return text.release_value();
}

}

static ErrorOr<ImportedLogins> read_firefox_logins(ImportSource const& source)
{
    auto copy = TRY(DatabaseCopy::create(join(source.profile_directory, "key4.db"sv)));
    auto& database = copy.database();

    ByteBuffer global_salt;
    ByteBuffer password_check;
    auto metadata = TRY(database.prepare_statement("SELECT item1, item2 FROM metadata WHERE id = 'password';"sv));
    database.execute_statement(metadata, [&](auto statement_id) -> ErrorOr<void> {
        global_salt = database.result_column<ByteBuffer>(statement_id, 0);
        password_check = database.result_column<ByteBuffer>(statement_id, 1);
        return {};
    });
    // The check opens only with the right primary password.
    auto check = decrypt_pbes2(password_check, global_salt);
    if (!check.has_value() || !check->bytes().starts_with("password-check"sv.bytes()))
        return Error::from_string_literal("Firefox protects its passwords with a primary password");

    Optional<ByteBuffer> key;
    auto keys = TRY(database.prepare_statement("SELECT a11 FROM nssPrivate;"sv));
    database.execute_statement(keys, [&](auto statement_id) -> ErrorOr<void> {
        if (!key.has_value()) {
            auto sealed = database.result_column<ByteBuffer>(statement_id, 0);
            if (auto opened = decrypt_pbes2(sealed, global_salt); opened.has_value() && opened->size() >= 24)
                key = opened.release_value();
        }
        return {};
    });
    if (!key.has_value())
        return Error::from_string_literal("Firefox's key could not be read");

    auto file = TRY(Core::File::open(join(source.profile_directory, "logins.json"sv), Core::File::OpenMode::Read));
    auto contents = TRY(file->read_until_eof());
    auto json = TRY(JsonValue::from_string(contents));
    ImportedLogins result;
    if (!json.is_object())
        return result;
    if (auto logins = json.as_object().get_array("logins"sv); logins.has_value()) {
        logins->for_each([&](JsonValue const& entry) {
            if (!entry.is_object())
                return;
            auto const& login = entry.as_object();
            auto hostname = login.get_string("hostname"sv);
            auto url = hostname.has_value() ? URL::Parser::basic_parse(*hostname) : Optional<URL::URL> {};
            if (!url.has_value() || !url->scheme().is_one_of("http"sv, "https"sv))
                return;
            auto username = decrypt_firefox_field(login.get_string("encryptedUsername"sv).value_or({}), *key);
            auto password = decrypt_firefox_field(login.get_string("encryptedPassword"sv).value_or({}), *key);
            if (!username.has_value() || !password.has_value() || password->is_empty()) {
                ++result.unreadable;
                return;
            }
            result.logins.append({ url->origin().serialize(), username.release_value(), password.release_value() });
        });
    }
    return result;
}

ErrorOr<ImportedLogins> read_imported_logins(ImportSource const& source)
{
    if (source.kind == ImportBrowserKind::Firefox)
        return read_firefox_logins(source);
    auto copy = TRY(DatabaseCopy::create(join(source.profile_directory, "Login Data"sv)));
    auto& database = copy.database();

    ChromiumPasswordKeys keys;
#if defined(AK_OS_WINDOWS)
    keys.windows_key = windows_password_key(source);
#endif
    // NB: The keyring is asked only once a password needs its secret. Each browser keeps the secret under its own name;
    //     Chromium's own builds and Opera use "chromium".
#if !defined(AK_OS_WINDOWS) && !defined(AK_OS_MACOS)
    bool asked_keyring = false;
#endif
    auto ensure_keyring_key = [&] {
#if !defined(AK_OS_WINDOWS) && !defined(AK_OS_MACOS)
        if (asked_keyring)
            return;
        asked_keyring = true;
        for (auto application : { source.id.bytes_as_string_view(), "chromium"sv }) {
            if (auto secret = SystemKeystore::load_application_secret(application); !secret.is_error() && secret.value().has_value()) {
                keys.keyring_key = chromium_password_key(secret.value()->bytes());
                break;
            }
        }
#endif
    };

    auto statement = TRY(database.prepare_statement("SELECT origin_url, username_value, password_value FROM logins WHERE blacklisted_by_user = 0;"sv));
    ImportedLogins result;
    database.execute_statement(statement, [&](auto statement_id) -> ErrorOr<void> {
        auto url = URL::Parser::basic_parse(database.result_column<String>(statement_id, 0));
        if (!url.has_value() || !url->scheme().is_one_of("http"sv, "https"sv))
            return {};
        auto value = database.result_column<ByteBuffer>(statement_id, 2);
        // NB: A sign-in saved without a password has nothing to take over.
        if (value.is_empty())
            return {};
        if (value.bytes().starts_with("v11"sv.bytes()))
            ensure_keyring_key();
        auto password = decrypt_chromium_password(value, keys);
#if defined(AK_OS_WINDOWS)
        // NB: Chrome before version 80 sealed each password with DPAPI itself.
        if (!password.has_value() && !value.bytes().starts_with("v1"sv.bytes()) && !value.bytes().starts_with("v2"sv.bytes())) {
            if (auto unsealed = unprotect_with_dpapi(value); unsealed.has_value()) {
                if (auto text = String::from_utf8(StringView { unsealed->bytes() }); !text.is_error())
                    password = text.release_value();
            }
        }
#endif
        if (!password.has_value() || password->is_empty()) {
            ++result.unreadable;
            return {};
        }
        result.logins.append({ url->origin().serialize(), database.result_column<String>(statement_id, 1), password.release_value() });
        return {};
    });
    return result;
}

}
