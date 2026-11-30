/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/Array.h>
#include <AK/Endian.h>
#include <AK/JsonArray.h>
#include <AK/JsonObject.h>
#include <AK/JsonValue.h>
#include <AK/LexicalPath.h>
#include <AK/Random.h>
#include <AK/StringBuilder.h>
#include <LibCompress/Deflate.h>
#include <LibCore/DirIterator.h>
#include <LibCore/Directory.h>
#include <LibCore/File.h>
#include <LibCore/System.h>
#include <LibCrypto/Hash/Hash.h>
#include <LibFileSystem/FileSystem.h>
#include <LibWebView/Extensions.h>
#include <LibWebView/Utilities.h>

namespace WebView {

// NB: An extension is a few megabytes; these bounds keep a crafted archive from filling the disk or the memory.
static constexpr size_t maximum_archive_entries = 5000;
static constexpr size_t maximum_entry_size = 64 * MiB;
static constexpr size_t maximum_unpacked_size = 256 * MiB;

static u32 crc32(ReadonlyBytes bytes)
{
    static Array<u32, 256> const table = [] {
        Array<u32, 256> table {};
        for (u32 i = 0; i < 256; ++i) {
            u32 value = i;
            for (int bit = 0; bit < 8; ++bit)
                value = (value & 1) ? (0xEDB88320u ^ (value >> 1)) : (value >> 1);
            table[i] = value;
        }
        return table;
    }();
    u32 crc = 0xFFFFFFFFu;
    for (auto byte : bytes)
        crc = table[(crc ^ byte) & 0xFF] ^ (crc >> 8);
    return crc ^ 0xFFFFFFFFu;
}

static u16 read_u16(ReadonlyBytes bytes, size_t offset)
{
    return static_cast<u16>(bytes[offset] | (bytes[offset + 1] << 8));
}

static u32 read_u32(ReadonlyBytes bytes, size_t offset)
{
    return static_cast<u32>(bytes[offset]) | (static_cast<u32>(bytes[offset + 1]) << 8) | (static_cast<u32>(bytes[offset + 2]) << 16) | (static_cast<u32>(bytes[offset + 3]) << 24);
}

// A path inside the archive, without "./" in front; nothing that would leave the extension's directory.
static Optional<String> normalized_archive_path(StringView path)
{
    while (path.starts_with("./"sv))
        path = path.substring_view(2);
    if (path.is_empty() || path.starts_with('/') || path.contains('\\') || path.contains('\0'))
        return {};
    for (auto part : path.split_view('/', SplitBehavior::KeepEmpty)) {
        if (part.is_empty() || part == "."sv || part == ".."sv)
            return {};
    }
    auto string = String::from_utf8(path);
    if (string.is_error())
        return {};
    return string.release_value();
}

ErrorOr<HashMap<String, ByteBuffer>> read_extension_archive(ReadonlyBytes archive)
{
    // https://chromium.googlesource.com/chromium/src/+/main/components/crx_file/crx3.proto: "Cr24", the version, the
    // size of the header, the header, then the ZIP archive. Version 2 has the sizes of a key and a signature instead.
    if (archive.size() >= 16 && archive.slice(0, 4) == "Cr24"sv.bytes()) {
        auto version = read_u32(archive, 4);
        size_t start = 0;
        if (version == 3)
            start = 12 + static_cast<size_t>(read_u32(archive, 8));
        else if (version == 2)
            start = 16 + static_cast<size_t>(read_u32(archive, 8)) + static_cast<size_t>(read_u32(archive, 12));
        else
            return Error::from_string_literal("Unknown version of the CRX file");
        if (start >= archive.size())
            return Error::from_string_literal("The CRX file has no archive");
        archive = archive.slice(start);
    }

    // https://pkware.cachefly.net/webdocs/casestudies/APPNOTE.TXT, 4.3.16: the end of central directory record is at the
    // end, followed by a comment of at most 65535 bytes.
    if (archive.size() < 22)
        return Error::from_string_literal("The file is no ZIP archive");
    Optional<size_t> end_of_central_directory;
    for (size_t offset = archive.size() - 22;; --offset) {
        if (read_u32(archive, offset) == 0x06054b50) {
            end_of_central_directory = offset;
            break;
        }
        if (offset == 0 || archive.size() - offset > 22 + 65535)
            break;
    }
    if (!end_of_central_directory.has_value())
        return Error::from_string_literal("The file is no ZIP archive");
    auto entry_count = read_u16(archive, *end_of_central_directory + 10);
    auto directory_offset = static_cast<size_t>(read_u32(archive, *end_of_central_directory + 16));
    if (entry_count > maximum_archive_entries)
        return Error::from_string_literal("The archive has too many files");

    HashMap<String, ByteBuffer> files;
    size_t unpacked_size = 0;
    size_t offset = directory_offset;
    for (size_t index = 0; index < entry_count; ++index) {
        if (offset + 46 > archive.size() || read_u32(archive, offset) != 0x02014b50)
            return Error::from_string_literal("The archive's directory is broken");
        auto flags = read_u16(archive, offset + 8);
        auto method = read_u16(archive, offset + 10);
        auto expected_crc = read_u32(archive, offset + 16);
        auto compressed_size = static_cast<size_t>(read_u32(archive, offset + 20));
        auto uncompressed_size = static_cast<size_t>(read_u32(archive, offset + 24));
        auto name_length = read_u16(archive, offset + 28);
        auto extra_length = read_u16(archive, offset + 30);
        auto comment_length = read_u16(archive, offset + 32);
        auto local_header_offset = static_cast<size_t>(read_u32(archive, offset + 42));
        if (offset + 46 + name_length > archive.size())
            return Error::from_string_literal("The archive's directory is broken");
        auto raw_name = StringView { archive.slice(offset + 46, name_length) };
        offset += 46 + name_length + extra_length + comment_length;

        if (raw_name.ends_with('/'))
            continue;
        if (flags & 1)
            return Error::from_string_literal("The archive is encrypted");
        auto name = normalized_archive_path(raw_name);
        if (!name.has_value())
            return Error::from_string_literal("The archive holds a file outside of it");
        if (uncompressed_size > maximum_entry_size || unpacked_size + uncompressed_size > maximum_unpacked_size)
            return Error::from_string_literal("The archive unpacks to too much");

        if (local_header_offset + 30 > archive.size() || read_u32(archive, local_header_offset) != 0x04034b50)
            return Error::from_string_literal("The archive's file header is broken");
        auto data_offset = local_header_offset + 30 + read_u16(archive, local_header_offset + 26) + read_u16(archive, local_header_offset + 28);
        if (data_offset + compressed_size > archive.size())
            return Error::from_string_literal("The archive is cut short");
        auto data = archive.slice(data_offset, compressed_size);

        ByteBuffer contents;
        if (method == 0)
            contents = TRY(ByteBuffer::copy(data));
        else if (method == 8)
            contents = TRY(Compress::DeflateDecompressor::decompress_all(data));
        else
            return Error::from_string_literal("The archive uses an unknown compression");
        if (contents.size() != uncompressed_size || crc32(contents) != expected_crc)
            return Error::from_string_literal("A file of the archive is damaged");
        unpacked_size += contents.size();
        files.set(name.release_value(), move(contents));
    }
    return files;
}

// https://developer.chrome.com/docs/extensions/develop/concepts/match-patterns: <scheme>://<host><path>, where the
// scheme is *, http, https, file, ws or wss, the host * or *.example.com or a host, and the path may hold *.
struct ParsedMatchPattern {
    StringView scheme;
    StringView host;
    StringView path;
};

static Optional<ParsedMatchPattern> parse_match_pattern(StringView pattern)
{
    auto scheme_end = pattern.find("://"sv);
    if (!scheme_end.has_value())
        return {};
    auto scheme = pattern.substring_view(0, *scheme_end);
    if (!scheme.is_one_of("*"sv, "http"sv, "https"sv, "file"sv, "ws"sv, "wss"sv))
        return {};
    auto rest = pattern.substring_view(*scheme_end + 3);
    auto path_start = rest.find('/');
    if (!path_start.has_value())
        return {};
    auto host = rest.substring_view(0, *path_start);
    auto path = rest.substring_view(*path_start);
    if (scheme != "file"sv && host.is_empty())
        return {};
    if (host.contains('*') && host != "*"sv && !(host.starts_with("*."sv) && !host.substring_view(2).contains('*')))
        return {};
    return ParsedMatchPattern { scheme, host, path };
}

bool match_pattern_is_valid(StringView pattern)
{
    return pattern == "<all_urls>"sv || parse_match_pattern(pattern).has_value();
}

static bool glob_matches(StringView glob, StringView text)
{
    // NB: Only * is special, matching any run of characters.
    size_t glob_index = 0, text_index = 0;
    Optional<size_t> star, star_text;
    while (text_index < text.length()) {
        if (glob_index < glob.length() && glob[glob_index] == '*') {
            star = glob_index++;
            star_text = text_index;
        } else if (glob_index < glob.length() && glob[glob_index] == text[text_index]) {
            ++glob_index;
            ++text_index;
        } else if (star.has_value()) {
            glob_index = *star + 1;
            text_index = ++*star_text;
        } else {
            return false;
        }
    }
    while (glob_index < glob.length() && glob[glob_index] == '*')
        ++glob_index;
    return glob_index == glob.length();
}

bool match_pattern_matches(StringView pattern, URL::URL const& url)
{
    auto scheme = url.scheme();
    if (pattern == "<all_urls>"sv)
        return scheme.is_one_of("http"sv, "https"sv, "file"sv, "ws"sv, "wss"sv);
    auto parsed = parse_match_pattern(pattern);
    if (!parsed.has_value())
        return false;
    if (parsed->scheme == "*"sv ? !scheme.is_one_of("http"sv, "https"sv, "ws"sv, "wss"sv) : scheme != parsed->scheme)
        return false;
    if (scheme != "file"sv) {
        auto host = url.serialized_host().to_byte_string();
        if (parsed->host == "*"sv) {
            // Any host.
        } else if (parsed->host.starts_with("*."sv)) {
            auto domain = parsed->host.substring_view(2);
            if (!host.equals_ignoring_ascii_case(domain) && !host.ends_with(ByteString::formatted(".{}", domain), CaseSensitivity::CaseInsensitive))
                return false;
        } else if (!host.equals_ignoring_ascii_case(parsed->host)) {
            return false;
        }
    }
    auto path = url.serialize_path().to_byte_string();
    if (auto query = url.query(); query.has_value())
        path = ByteString::formatted("{}?{}", path, *query);
    return glob_matches(parsed->path, path);
}

bool ContentScript::applies_to(URL::URL const& url, bool is_top_level) const
{
    if (!is_top_level && !all_frames)
        return false;
    bool matched = any_of(matches, [&](auto const& pattern) { return match_pattern_matches(pattern, url); });
    if (!matched)
        return false;
    return !any_of(exclude_matches, [&](auto const& pattern) { return match_pattern_matches(pattern, url); });
}

// https://developer.chrome.com/docs/extensions/reference/api/i18n: "__MSG_name__" stands for a message of the default
// locale's messages.json.
static String localized(String const& text, JsonObject const* messages)
{
    auto view = text.bytes_as_string_view();
    if (!messages || !view.starts_with("__MSG_"sv) || !view.ends_with("__"sv) || view.length() <= 8)
        return text;
    auto name = view.substring_view(6, view.length() - 8);
    Optional<String> found;
    messages->for_each_member([&](String const& key, JsonValue const& value) {
        if (found.has_value() || !key.bytes_as_string_view().equals_ignoring_ascii_case(name) || !value.is_object())
            return;
        if (auto message = value.as_object().get_string("message"sv); message.has_value())
            found = *message;
    });
    return found.value_or(text);
}

static Vector<String> string_array(JsonObject const& object, StringView key)
{
    Vector<String> strings;
    if (auto array = object.get_array(key); array.has_value()) {
        array->for_each([&](JsonValue const& value) {
            if (value.is_string())
                strings.append(value.as_string());
        });
    }
    return strings;
}

ErrorOr<ExtensionManifest> ExtensionManifest::parse(HashMap<String, ByteBuffer> const& files)
{
    auto manifest_file = files.get("manifest.json"sv);
    if (!manifest_file.has_value())
        return Error::from_string_literal("The extension has no manifest.json");
    // NB: Some manifests start with a byte order mark.
    auto text = StringView { manifest_file->bytes() };
    if (text.starts_with("\xEF\xBB\xBF"sv))
        text = text.substring_view(3);
    auto json = TRY(JsonValue::from_string(text));
    if (!json.is_object())
        return Error::from_string_literal("The manifest is no object");
    auto const& root = json.as_object();

    Optional<JsonObject> messages;
    if (auto locale = root.get_string("default_locale"sv); locale.has_value()) {
        auto path = MUST(String::formatted("_locales/{}/messages.json", *locale));
        // NB: The browser speaks German, so German messages are taken where the extension has them.
        auto german = files.get("_locales/de/messages.json"sv);
        auto chosen = german.has_value() ? german : files.get(path);
        if (chosen.has_value()) {
            if (auto parsed = JsonValue::from_string(StringView { chosen->bytes() }); !parsed.is_error() && parsed.value().is_object())
                messages = parsed.value().as_object();
        }
    }
    auto const* messages_pointer = messages.has_value() ? &*messages : nullptr;

    ExtensionManifest manifest;
    auto version = root.get_integer<i64>("manifest_version"sv);
    if (!version.has_value() || (*version != 2 && *version != 3))
        return Error::from_string_literal("The extension needs manifest version 2 or 3");
    manifest.manifest_version = static_cast<u8>(*version);
    auto name = root.get_string("name"sv);
    if (!name.has_value() || name->is_empty())
        return Error::from_string_literal("The extension has no name");
    manifest.name = localized(*name, messages_pointer);
    manifest.version = root.get_string("version"sv).value_or("0"_string);
    manifest.description = localized(root.get_string("description"sv).value_or({}), messages_pointer);
    if (auto settings = root.get_object("browser_specific_settings"sv); settings.has_value()) {
        if (auto gecko = settings->get_object("gecko"sv); gecko.has_value())
            if (auto id = gecko->get_string("id"sv); id.has_value())
                manifest.gecko_id = *id;
    }

    auto file_exists = [&](String const& path) { return files.contains(path); };
    if (auto scripts = root.get_array("content_scripts"sv); scripts.has_value()) {
        scripts->for_each([&](JsonValue const& value) {
            if (!value.is_object())
                return;
            auto const& entry = value.as_object();
            ContentScript script;
            script.matches = string_array(entry, "matches"sv);
            script.matches.remove_all_matching([](auto const& pattern) { return !match_pattern_is_valid(pattern); });
            script.exclude_matches = string_array(entry, "exclude_matches"sv);
            script.js = string_array(entry, "js"sv);
            script.css = string_array(entry, "css"sv);
            script.js.remove_all_matching([&](auto const& path) { return !file_exists(path); });
            script.css.remove_all_matching([&](auto const& path) { return !file_exists(path); });
            auto run_at = entry.get_string("run_at"sv).value_or({});
            script.run_at = run_at == "document_start"sv ? ContentScriptRunAt::DocumentStart
                : run_at == "document_end"sv             ? ContentScriptRunAt::DocumentEnd
                                                         : ContentScriptRunAt::DocumentIdle;
            script.all_frames = entry.get_bool("all_frames"sv).value_or(false);
            if (!script.matches.is_empty() && (!script.js.is_empty() || !script.css.is_empty()))
                manifest.content_scripts.append(move(script));
        });
    }

    if (auto background = root.get_object("background"sv); background.has_value()) {
        if (auto worker = background->get_string("service_worker"sv); worker.has_value() && file_exists(*worker))
            manifest.background_service_worker = *worker;
        if (auto page = background->get_string("page"sv); page.has_value() && file_exists(*page))
            manifest.background_page = *page;
        manifest.background_scripts = string_array(*background, "scripts"sv);
        manifest.background_scripts.remove_all_matching([&](auto const& path) { return !file_exists(path); });
    }

    auto action = root.get_object(manifest.manifest_version == 3 ? "action"sv : "browser_action"sv);
    if (!action.has_value())
        action = root.get_object("page_action"sv);
    if (action.has_value()) {
        if (auto popup = action->get_string("default_popup"sv); popup.has_value() && file_exists(*popup))
            manifest.action_popup = *popup;
        if (auto title = action->get_string("default_title"sv); title.has_value())
            manifest.action_title = localized(*title, messages_pointer);
    }
    if (auto options = root.get_object("options_ui"sv); options.has_value()) {
        if (auto page = options->get_string("page"sv); page.has_value() && file_exists(*page))
            manifest.options_page = *page;
    } else if (auto page = root.get_string("options_page"sv); page.has_value() && file_exists(*page)) {
        manifest.options_page = *page;
    }

    manifest.permissions = string_array(root, "permissions"sv);
    manifest.host_permissions = string_array(root, "host_permissions"sv);
    if (manifest.manifest_version == 2) {
        // NB: Version 2 lists the hosts among the permissions.
        for (auto const& permission : manifest.permissions) {
            if (match_pattern_is_valid(permission))
                manifest.host_permissions.append(permission);
        }
    }

    if (auto icons = root.get_object("icons"sv); icons.has_value()) {
        i64 best_size = -1;
        icons->for_each_member([&](String const& size, JsonValue const& path) {
            auto number = size.to_number<i64>();
            if (!number.has_value() || !path.is_string() || !file_exists(path.as_string()) || *number <= best_size)
                return;
            best_size = *number;
            manifest.icon = path.as_string();
        });
    }
    return manifest;
}

NonnullOwnPtr<ExtensionStore> ExtensionStore::create(ByteString directory)
{
    auto store = adopt_own(*new ExtensionStore(move(directory)));
    store->load();
    return store;
}

ExtensionStore::ExtensionStore(ByteString directory)
    : m_directory(move(directory))
{
}

static ByteString index_path(ByteString const& directory)
{
    return LexicalPath::join(directory, "Extensions.json"sv).string();
}

ByteString ExtensionStore::directory_of(StringView id) const
{
    return LexicalPath::join(m_directory, id).string();
}

static bool is_valid_id(StringView id)
{
    return id.length() == 32 && all_of(id, [](char c) { return c >= 'a' && c <= 'p'; });
}

void ExtensionStore::load()
{
    if (m_directory.is_empty())
        return;
    auto file = Core::File::open(index_path(m_directory), Core::File::OpenMode::Read);
    if (file.is_error())
        return;
    auto contents = file.value()->read_until_eof();
    if (contents.is_error())
        return;
    auto json = JsonValue::from_string(StringView { contents.value().bytes() });
    if (json.is_error() || !json.value().is_array())
        return;
    json.value().as_array().for_each([&](JsonValue const& value) {
        if (!value.is_object())
            return;
        auto const& entry = value.as_object();
        auto id = entry.get_string("id"sv);
        if (!id.has_value() || !is_valid_id(*id))
            return;
        // NB: The manifest is read again from the extension's files, which are the truth about it.
        auto manifest_bytes = Core::File::open(LexicalPath::join(directory_of(*id), "manifest.json"sv).string(), Core::File::OpenMode::Read);
        if (manifest_bytes.is_error())
            return;
        auto manifest_contents = manifest_bytes.value()->read_until_eof();
        if (manifest_contents.is_error())
            return;
        HashMap<String, ByteBuffer> files;
        files.set("manifest.json"_string, manifest_contents.release_value());
        // Files that the manifest names are checked for being there, so each named one is listed.
        auto root = directory_of(*id);
        auto add_tree = [&](auto& self, ByteString const& directory, ByteString const& prefix) -> void {
            Core::DirIterator iterator(directory, Core::DirIterator::SkipParentAndBaseDir);
            while (iterator.has_next()) {
                auto name = iterator.next_path();
                auto full = LexicalPath::join(directory, name).string();
                auto relative = prefix.is_empty() ? name : ByteString::formatted("{}/{}", prefix, name);
                if (FileSystem::is_directory(full)) {
                    self(self, full, relative);
                    continue;
                }
                if (relative == "manifest.json"sv || relative.starts_with("_locales/"sv)) {
                    if (auto locale_file = Core::File::open(full, Core::File::OpenMode::Read); !locale_file.is_error()) {
                        if (auto bytes = locale_file.value()->read_until_eof(); !bytes.is_error())
                            files.set(MUST(String::from_byte_string(relative)), bytes.release_value());
                    }
                    continue;
                }
                files.set(MUST(String::from_byte_string(relative)), {});
            }
        };
        add_tree(add_tree, root, {});
        auto manifest = ExtensionManifest::parse(files);
        if (manifest.is_error())
            return;
        m_extensions.append({
            .id = *id,
            .manifest = manifest.release_value(),
            .enabled = entry.get_bool("enabled"sv).value_or(true),
            .installed_at = UnixDateTime::from_milliseconds_since_epoch(entry.get_integer<i64>("installedAt"sv).value_or(0)),
        });
    });
}

ErrorOr<void> ExtensionStore::save() const
{
    JsonArray entries;
    for (auto const& extension : m_extensions) {
        JsonObject entry;
        entry.set("id"sv, extension.id);
        entry.set("enabled"sv, extension.enabled);
        entry.set("installedAt"sv, extension.installed_at.milliseconds_since_epoch());
        TRY(entries.append(move(entry)));
    }
    TRY(write_json_file(index_path(m_directory), entries));
    if (on_change)
        on_change();
    return {};
}

Optional<InstalledExtension const&> ExtensionStore::find(StringView id) const
{
    for (auto const& extension : m_extensions) {
        if (extension.id == id)
            return extension;
    }
    return {};
}

// An extension's id, as Chrome makes it: 32 letters from a to p, from a hash. Here the hash is of the gecko id or the
// name, so an update of the same extension keeps its id and its data.
static String extension_id_for(ExtensionManifest const& manifest)
{
    auto basis = manifest.gecko_id.has_value() ? *manifest.gecko_id : manifest.name;
    auto digest = Crypto::Hash::digest(Crypto::Hash::HashKind::SHA256, basis.bytes());
    StringBuilder builder;
    for (size_t i = 0; i < 16; ++i) {
        builder.append(static_cast<char>('a' + (digest.data[i] >> 4)));
        builder.append(static_cast<char>('a' + (digest.data[i] & 0xF)));
    }
    return MUST(builder.to_string());
}

ErrorOr<String> ExtensionStore::install(ReadonlyBytes archive)
{
    if (m_directory.is_empty())
        return Error::from_string_literal("This profile keeps no extensions");
    auto files = TRY(read_extension_archive(archive));
    auto manifest = TRY(ExtensionManifest::parse(files));
    auto id = extension_id_for(manifest);
    if (!find(id).has_value() && m_extensions.size() >= maximum_extensions)
        return Error::from_string_literal("There are too many extensions");

    // NB: The files go to a new directory first, which replaces the old one only once all of them are written.
    TRY(Core::Directory::create(m_directory, Core::Directory::CreateDirectories::Yes, 0700));
    auto staging = LexicalPath::join(m_directory, ByteString::formatted(".{}.new", id)).string();
    if (FileSystem::exists(staging))
        TRY(FileSystem::remove(staging, FileSystem::RecursionMode::Allowed));
    for (auto const& [path, contents] : files) {
        auto target = LexicalPath::join(staging, path);
        TRY(Core::Directory::create(target.parent(), Core::Directory::CreateDirectories::Yes, 0700));
        auto file = TRY(Core::File::open(target.string(), Core::File::OpenMode::Write | Core::File::OpenMode::Truncate, 0600));
        TRY(file->write_until_depleted(contents.bytes()));
    }
    auto destination = directory_of(id);
    if (FileSystem::exists(destination))
        TRY(FileSystem::remove(destination, FileSystem::RecursionMode::Allowed));
    TRY(Core::System::rename(staging, destination));

    InstalledExtension installed { .id = id, .manifest = move(manifest), .enabled = true, .installed_at = UnixDateTime::now() };
    if (auto index = m_extensions.find_first_index_if([&](auto const& extension) { return extension.id == id; }); index.has_value()) {
        installed.enabled = m_extensions[*index].enabled;
        installed.installed_at = m_extensions[*index].installed_at;
        m_extensions[*index] = move(installed);
    } else {
        m_extensions.append(move(installed));
    }
    TRY(save());
    return id;
}

ErrorOr<void> ExtensionStore::uninstall(StringView id)
{
    auto index = m_extensions.find_first_index_if([&](auto const& extension) { return extension.id == id; });
    if (!index.has_value())
        return Error::from_string_literal("No such extension");
    m_extensions.remove(*index);
    TRY(save());
    if (is_valid_id(id) && FileSystem::exists(directory_of(id)))
        TRY(FileSystem::remove(directory_of(id), FileSystem::RecursionMode::Allowed));
    return {};
}

ErrorOr<void> ExtensionStore::set_enabled(StringView id, bool enabled)
{
    for (auto& extension : m_extensions) {
        if (extension.id != id)
            continue;
        if (extension.enabled == enabled)
            return {};
        extension.enabled = enabled;
        return save();
    }
    return Error::from_string_literal("No such extension");
}

ErrorOr<ByteBuffer> ExtensionStore::read_file(StringView id, StringView path) const
{
    if (!find(id).has_value())
        return Error::from_string_literal("No such extension");
    auto normalized = normalized_archive_path(path);
    if (!normalized.has_value())
        return Error::from_string_literal("No such file");
    auto file = TRY(Core::File::open(LexicalPath::join(directory_of(id), *normalized).string(), Core::File::OpenMode::Read));
    return file->read_until_eof();
}

bool ExtensionStore::has_enabled_content_scripts() const
{
    return any_of(m_extensions, [](auto const& extension) { return extension.enabled && !extension.manifest.content_scripts.is_empty(); });
}

bool ExtensionStore::runs_content_scripts_on(StringView id, URL::URL const& url) const
{
    auto extension = find(id);
    if (!extension.has_value() || !extension->enabled)
        return false;
    return any_of(extension->manifest.content_scripts, [&](auto const& script) { return script.applies_to(url, true) || script.applies_to(url, false); });
}

String ExtensionStore::context_json_for(StringView id) const
{
    JsonObject context;
    context.set("id"sv, id);
    auto extension = find(id);
    if (!extension.has_value())
        return context.serialized();
    JsonObject manifest;
    manifest.set("name"sv, extension->manifest.name);
    manifest.set("version"sv, extension->manifest.version);
    manifest.set("manifest_version"sv, extension->manifest.manifest_version);
    manifest.set("description"sv, extension->manifest.description);
    context.set("manifest"sv, move(manifest));
    // NB: German messages where the extension has them, else those of its default locale.
    for (auto locale : { "de"sv, "en"sv }) {
        auto bytes = read_file(id, ByteString::formatted("_locales/{}/messages.json", locale));
        if (bytes.is_error())
            continue;
        if (auto messages = JsonValue::from_string(StringView { bytes.value().bytes() }); !messages.is_error() && messages.value().is_object()) {
            context.set("messages"sv, messages.value());
            break;
        }
    }
    return context.serialized();
}

Vector<ExtensionStore::ResolvedContentScript> ExtensionStore::content_scripts_for(URL::URL const& url, bool is_top_level) const
{
    Vector<ResolvedContentScript> resolved;
    for (auto const& extension : m_extensions) {
        if (!extension.enabled)
            continue;
        for (auto const& script : extension.manifest.content_scripts) {
            if (!script.applies_to(url, is_top_level))
                continue;
            ResolvedContentScript entry { .extension_id = extension.id, .run_at = script.run_at, .js_sources = {}, .css_sources = {} };
            for (auto const& path : script.js) {
                if (auto bytes = read_file(extension.id, path); !bytes.is_error())
                    entry.js_sources.append(String::from_utf8_with_replacement_character(StringView { bytes.value().bytes() }));
            }
            for (auto const& path : script.css) {
                if (auto bytes = read_file(extension.id, path); !bytes.is_error())
                    entry.css_sources.append(String::from_utf8_with_replacement_character(StringView { bytes.value().bytes() }));
            }
            resolved.append(move(entry));
        }
    }
    return resolved;
}

}
