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
#include <AK/StringUtils.h>
#include <LibCompress/Deflate.h>
#include <LibCore/DirIterator.h>
#include <LibCore/Directory.h>
#include <LibCore/File.h>
#include <LibCore/System.h>
#include <LibCrypto/Hash/Hash.h>
#include <LibFileSystem/FileSystem.h>
#include <LibURL/Parser.h>
#include <LibWebCommon/Extensions/MatchPattern.h>
#include <LibWebCommon/Loader/FileResponseHeaders.h>
#include <LibWebCommon/Extensions/NetRequestRule.h>
#include <LibWebView/Extensions.h>
#include <LibWebView/Utilities.h>

namespace WebView {

// NB: Most extensions are a few megabytes, but blockers with filter lists unpack to some hundred (Adblock Plus: 350 MB
//     from an 80 MB download); these bounds keep a crafted archive from filling the disk or the memory.
static constexpr size_t maximum_archive_entries = 10000;
static constexpr size_t maximum_entry_size = 128 * MiB;
static constexpr size_t maximum_unpacked_size = 1024 * MiB;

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
            contents = TRY(Compress::DeflateDecompressor::decompress_at_most(data, uncompressed_size));
        else
            return Error::from_string_literal("The archive uses an unknown compression");
        if (contents.size() != uncompressed_size || crc32(contents) != expected_crc)
            return Error::from_string_literal("A file of the archive is damaged");
        unpacked_size += contents.size();
        files.set(name.release_value(), move(contents));
    }
    return files;
}

bool match_pattern_is_valid(StringView pattern)
{
    return Web::Extensions::match_pattern_is_valid(pattern);
}

bool match_pattern_matches(StringView pattern, URL::URL const& url)
{
    return Web::Extensions::match_pattern_matches(pattern, url);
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
    // https://developer.chrome.com/docs/extensions/reference/manifest/key: the public key that names the extension.
    if (auto key = root.get_string("key"sv); key.has_value() && !key->is_empty())
        manifest.key = *key;

    auto file_exists = [&](String const& path) { return files.contains(path); };
    // NB: Some manifests name their files from the extension's root, with a leading slash.
    auto relative_path = [](String const& path) {
        auto view = path.bytes_as_string_view();
        while (view.starts_with('/') || view.starts_with("./"sv))
            view = view.substring_view(view.starts_with('/') ? 1 : 2);
        return MUST(String::from_utf8(view));
    };
    auto relative_paths = [&](Vector<String> paths) {
        for (auto& path : paths)
            path = relative_path(path);
        return paths;
    };
    auto largest_icon = [&](JsonValue const& icons) -> Optional<String> {
        if (icons.is_string()) {
            auto path = relative_path(icons.as_string());
            return file_exists(path) ? Optional<String> { path } : Optional<String> {};
        }
        if (!icons.is_object())
            return {};
        Optional<String> best;
        i64 best_size = -1;
        icons.as_object().for_each_member([&](String const& size, JsonValue const& value) {
            auto number = size.to_number<i64>();
            if (!number.has_value() || !value.is_string() || *number <= best_size)
                return;
            auto path = relative_path(value.as_string());
            if (!file_exists(path))
                return;
            best_size = *number;
            best = path;
        });
        return best;
    };
    if (auto scripts = root.get_array("content_scripts"sv); scripts.has_value()) {
        scripts->for_each([&](JsonValue const& value) {
            if (!value.is_object())
                return;
            auto const& entry = value.as_object();
            ContentScript script;
            script.matches = string_array(entry, "matches"sv);
            script.matches.remove_all_matching([](auto const& pattern) { return !match_pattern_is_valid(pattern); });
            script.exclude_matches = string_array(entry, "exclude_matches"sv);
            script.js = relative_paths(string_array(entry, "js"sv));
            script.css = relative_paths(string_array(entry, "css"sv));
            script.js.remove_all_matching([&](auto const& path) { return !file_exists(path); });
            script.css.remove_all_matching([&](auto const& path) { return !file_exists(path); });
            auto run_at = entry.get_string("run_at"sv).value_or({});
            script.run_at = run_at == "document_start"sv ? ContentScriptRunAt::DocumentStart
                : run_at == "document_end"sv             ? ContentScriptRunAt::DocumentEnd
                                                         : ContentScriptRunAt::DocumentIdle;
            script.all_frames = entry.get_bool("all_frames"sv).value_or(false);
            script.main_world = entry.get_string("world"sv).value_or({}) == "MAIN"sv;
            if (!script.matches.is_empty() && (!script.js.is_empty() || !script.css.is_empty()))
                manifest.content_scripts.append(move(script));
        });
    }

    if (auto background = root.get_object("background"sv); background.has_value()) {
        if (auto worker = background->get_string("service_worker"sv); worker.has_value() && file_exists(relative_path(*worker)))
            manifest.background_service_worker = relative_path(*worker);
        if (auto page = background->get_string("page"sv); page.has_value() && file_exists(relative_path(*page)))
            manifest.background_page = relative_path(*page);
        manifest.background_scripts = relative_paths(string_array(*background, "scripts"sv));
        manifest.background_is_module = background->get_string("type"sv) == "module"sv;
        manifest.background_scripts.remove_all_matching([&](auto const& path) { return !file_exists(path); });
    }

    auto action = root.get_object(manifest.manifest_version == 3 ? "action"sv : "browser_action"sv);
    if (!action.has_value())
        action = root.get_object("page_action"sv);
    if (action.has_value()) {
        manifest.has_action = true;
        if (auto popup = action->get_string("default_popup"sv); popup.has_value() && file_exists(relative_path(*popup)))
            manifest.action_popup = relative_path(*popup);
        if (auto title = action->get_string("default_title"sv); title.has_value())
            manifest.action_title = localized(*title, messages_pointer);
        if (auto icon = action->get("default_icon"sv); icon.has_value())
            manifest.action_icon = largest_icon(*icon);
    }
    if (auto options = root.get_object("options_ui"sv); options.has_value()) {
        if (auto page = options->get_string("page"sv); page.has_value() && file_exists(relative_path(*page)))
            manifest.options_page = relative_path(*page);
    } else if (auto page = root.get_string("options_page"sv); page.has_value() && file_exists(relative_path(*page))) {
        manifest.options_page = relative_path(*page);
    }

    if (auto resources = root.get_array("web_accessible_resources"sv); resources.has_value()) {
        resources->for_each([&](JsonValue const& value) {
            // NB: Version 2 lists globs, which any page may load; version 3 lists them with the pages that may.
            if (value.is_string()) {
                if (manifest.web_accessible_resources.is_empty())
                    manifest.web_accessible_resources.append({ {}, { "<all_urls>"_string } });
                manifest.web_accessible_resources.first().resources.append(relative_path(value.as_string()));
                return;
            }
            if (!value.is_object())
                return;
            ExtensionManifest::WebAccessibleResources entry;
            entry.resources = relative_paths(string_array(value.as_object(), "resources"sv));
            entry.matches = string_array(value.as_object(), "matches"sv);
            entry.matches.remove_all_matching([](auto const& pattern) { return !match_pattern_is_valid(pattern); });
            if (!entry.resources.is_empty() && !entry.matches.is_empty())
                manifest.web_accessible_resources.append(move(entry));
        });
    }

    if (auto policy = root.get("content_security_policy"sv); policy.has_value()) {
        if (policy->is_string())
            manifest.content_security_policy = policy->as_string();
        else if (policy->is_object())
            if (auto pages = policy->as_object().get_string("extension_pages"sv); pages.has_value())
                manifest.content_security_policy = *pages;
    }

    // https://developer.chrome.com/docs/extensions/reference/manifest/declarative-net-request
    if (auto dnr = root.get_object("declarative_net_request"sv); dnr.has_value()) {
        if (auto resources = dnr->get_array("rule_resources"sv); resources.has_value()) {
            if (resources->size() > Web::Extensions::NetRequest::maximum_static_rulesets)
                return Error::from_string_literal("The extension has too many rulesets");
            size_t enabled = 0;
            for (auto const& value : resources->values()) {
                auto id = value.is_object() ? value.as_object().get_string("id"sv) : Optional<String> {};
                auto path = value.is_object() ? value.as_object().get_string("path"sv) : Optional<String> {};
                if (!id.has_value() || id->is_empty() || id->starts_with('_') || !path.has_value() || !file_exists(relative_path(*path)))
                    return Error::from_string_literal("A ruleset of the extension is invalid");
                if (any_of(manifest.rule_resources, [&](auto const& resource) { return resource.id == *id; }))
                    return Error::from_string_literal("Two rulesets of the extension have the same id");
                bool is_enabled = value.as_object().get_bool("enabled"sv).value_or(false);
                if (is_enabled && ++enabled > Web::Extensions::NetRequest::maximum_enabled_static_rulesets)
                    return Error::from_string_literal("The extension enables too many rulesets");
                manifest.rule_resources.append({ id.release_value(), relative_path(*path), is_enabled });
            }
        }
    }

    manifest.permissions = string_array(root, "permissions"sv);
    manifest.host_permissions = string_array(root, "host_permissions"sv);
    manifest.optional_permissions = string_array(root, "optional_permissions"sv);
    manifest.optional_host_permissions = string_array(root, "optional_host_permissions"sv);
    if (manifest.manifest_version == 2) {
        // NB: Version 2 lists the hosts among the permissions.
        for (auto const& permission : manifest.permissions) {
            if (match_pattern_is_valid(permission))
                manifest.host_permissions.append(permission);
        }
    }

    if (auto icons = root.get("icons"sv); icons.has_value())
        manifest.icon = largest_icon(*icons);
    if (manifest.has_action && !manifest.action_icon.has_value())
        manifest.action_icon = manifest.icon;
    return manifest;
}

bool ExtensionManifest::is_web_accessible(StringView path, Optional<URL::URL const&> requesting_document) const
{
    for (auto const& entry : web_accessible_resources) {
        if (!any_of(entry.resources, [&](auto const& glob) { return Web::Extensions::glob_matches(glob, path); }))
            continue;
        if (!requesting_document.has_value())
            return true;
        if (any_of(entry.matches, [&](auto const& pattern) { return match_pattern_matches(pattern, *requesting_document); }))
            return true;
    }
    return false;
}

bool ExtensionManifest::has_host_permission(URL::URL const& url) const
{
    return any_of(host_permissions, [&](auto const& pattern) { return match_pattern_matches(pattern, url); });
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
    if (auto extension = find(id); extension.has_value() && extension->unpacked_path.has_value())
        return *extension->unpacked_path;
    return LexicalPath::join(m_directory, id).string();
}

static bool is_valid_id(StringView id)
{
    return id.length() == 32 && all_of(id, [](char c) { return c >= 'a' && c <= 'p'; });
}

static StringView identity_name(ExtensionIdentity identity)
{
    switch (identity) {
    case ExtensionIdentity::Legacy:
        return "legacy"sv;
    case ExtensionIdentity::ManifestKey:
        return "key"sv;
    case ExtensionIdentity::SignedCrx:
        return "signed"sv;
    case ExtensionIdentity::Unpacked:
        return "unpacked"sv;
    }
    VERIFY_NOT_REACHED();
}

static ExtensionIdentity identity_from_name(StringView name, bool unpacked)
{
    if (unpacked)
        return ExtensionIdentity::Unpacked;
    if (name == "signed"sv)
        return ExtensionIdentity::SignedCrx;
    if (name == "key"sv)
        return ExtensionIdentity::ManifestKey;
    return ExtensionIdentity::Legacy;
}

ErrorOr<ExtensionManifest> ExtensionStore::read_manifest_from(ByteString const& root, bool skip_links)
{
    auto manifest_file = TRY(Core::File::open(LexicalPath::join(root, "manifest.json"sv).string(), Core::File::OpenMode::Read));
    HashMap<String, ByteBuffer> files;
    files.set("manifest.json"_string, TRY(manifest_file->read_until_eof()));
    // Files that the manifest names are checked for being there, so each named one is listed. A folder the user loaded
    // may hold links; they are left out, so an extension never reaches past its folder.
    size_t count = 0;
    auto add_tree = [&](auto& self, ByteString const& directory, ByteString const& prefix) -> void {
        Core::DirIterator iterator(directory, Core::DirIterator::SkipParentAndBaseDir);
        while (iterator.has_next() && count < 20000) {
            auto name = iterator.next_path();
            auto full = LexicalPath::join(directory, name).string();
            if (skip_links && FileSystem::is_link(full))
                continue;
            ++count;
            auto relative = prefix.is_empty() ? name : ByteString::formatted("{}/{}", prefix, name);
            if (FileSystem::is_directory(full)) {
                if (!skip_links || !name.starts_with('.'))
                    self(self, full, relative);
                continue;
            }
            auto relative_string = String::from_byte_string(relative);
            if (relative_string.is_error())
                continue;
            if (relative.starts_with("_locales/"sv)) {
                if (auto locale_file = Core::File::open(full, Core::File::OpenMode::Read); !locale_file.is_error()) {
                    if (auto bytes = locale_file.value()->read_until_eof(); !bytes.is_error())
                        files.set(relative_string.release_value(), bytes.release_value());
                }
                continue;
            }
            if (relative != "manifest.json"sv)
                files.set(relative_string.release_value(), {});
        }
    };
    add_tree(add_tree, root, {});
    return ExtensionManifest::parse(files);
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
        // NB: The manifest is read again from the extension's files, which are the truth about it. An extension loaded
        //     from a folder runs from there; its folder must still be one.
        Optional<ByteString> unpacked_path;
        if (auto path = entry.get_string("path"sv); path.has_value() && !path->is_empty()) {
            unpacked_path = path->to_byte_string();
            if (!FileSystem::is_directory(*unpacked_path))
                return;
        }
        auto manifest = read_manifest_from(unpacked_path.value_or(directory_of(*id)), unpacked_path.has_value());
        if (manifest.is_error())
            return;
        InstalledExtension installed {
            .id = *id,
            .manifest = manifest.release_value(),
            .enabled = entry.get_bool("enabled"sv).value_or(true),
            .installed_at = UnixDateTime::from_milliseconds_since_epoch(entry.get_integer<i64>("installedAt"sv).value_or(0)),
            .granted_permissions = {},
            .granted_host_permissions = {},
            .identity = identity_from_name(entry.get_string("identity"sv).value_or({}), unpacked_path.has_value()),
            // NB: Extensions from before the extensions menu keep their buttons in the toolbar.
            .pinned = entry.get_bool("pinned"sv).value_or(true),
            .unpacked_path = move(unpacked_path),
            .from_web_store = entry.get_bool("webStore"sv).value_or(false),
            .pending_update_version = entry.get_string("pendingUpdate"sv).copy(),
        };
        // NB: Only what the manifest still names as optional stays granted after an update.
        auto granted = [&](StringView key, Vector<String> const& optional, Vector<String>& granted, Vector<String>& effective) {
            if (auto array = entry.get_array(key); array.has_value()) {
                array->for_each([&](JsonValue const& value) {
                    if (value.is_string() && optional.contains_slow(value.as_string()) && !effective.contains_slow(value.as_string())) {
                        granted.append(value.as_string());
                        effective.append(value.as_string());
                    }
                });
            }
        };
        granted("grantedPermissions"sv, installed.manifest.optional_permissions, installed.granted_permissions, installed.manifest.permissions);
        granted("grantedOrigins"sv, installed.manifest.optional_host_permissions, installed.granted_host_permissions, installed.manifest.host_permissions);
        m_extensions.append(move(installed));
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
        entry.set("identity"sv, identity_name(extension.identity));
        entry.set("pinned"sv, extension.pinned);
        if (extension.unpacked_path.has_value())
            entry.set("path"sv, MUST(String::from_byte_string(*extension.unpacked_path)));
        if (extension.from_web_store)
            entry.set("webStore"sv, true);
        if (extension.pending_update_version.has_value())
            entry.set("pendingUpdate"sv, *extension.pending_update_version);
        if (!extension.granted_permissions.is_empty() || !extension.granted_host_permissions.is_empty()) {
            JsonArray permissions;
            for (auto const& permission : extension.granted_permissions)
                permissions.must_append(permission);
            JsonArray origins;
            for (auto const& origin : extension.granted_host_permissions)
                origins.must_append(origin);
            entry.set("grantedPermissions"sv, move(permissions));
            entry.set("grantedOrigins"sv, move(origins));
        }
        TRY(entries.append(move(entry)));
    }
    TRY(write_json_file(index_path(m_directory), entries));
    m_content_contexts.clear();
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
String extension_id_of(ExtensionManifest const& manifest)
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
        return Error::from_string_literal("Dieses Profil kann keine Erweiterungen installieren.");
    auto package = TRY(read_package(archive));
    auto replaced = TRY(extension_replaced_by(package));
    // NB: An update keeps the id the extension has, which for one from before Chrome's ids is its old one.
    auto id = replaced.has_value() ? replaced->id : package.id;
    if (!replaced.has_value() && m_extensions.size() >= maximum_extensions)
        return Error::from_string_literal("Es sind schon 50 Erweiterungen installiert.");

    // NB: The files go to a new directory first, which replaces the old one only once all of them are written.
    TRY(Core::Directory::create(m_directory, Core::Directory::CreateDirectories::Yes, 0700));
    auto staging = LexicalPath::join(m_directory, ByteString::formatted(".{}.new", id)).string();
    if (FileSystem::exists(staging))
        TRY(FileSystem::remove(staging, FileSystem::RecursionMode::Allowed));
    for (auto const& [path, contents] : package.files) {
        auto target = LexicalPath::join(staging, path);
        TRY(Core::Directory::create(target.parent(), Core::Directory::CreateDirectories::Yes, 0700));
        auto file = TRY(Core::File::open(target.string(), Core::File::OpenMode::Write | Core::File::OpenMode::Truncate, 0600));
        TRY(file->write_until_depleted(contents.bytes()));
    }
    auto destination = LexicalPath::join(m_directory, id).string();
    if (FileSystem::exists(destination))
        TRY(FileSystem::remove(destination, FileSystem::RecursionMode::Allowed));
    TRY(Core::System::rename(staging, destination));

    InstalledExtension installed {
        .id = id,
        .manifest = move(package.manifest),
        .enabled = true,
        .installed_at = UnixDateTime::now(),
        .granted_permissions = {},
        .granted_host_permissions = {},
        .identity = package.identity,
        .pinned = true,
        .unpacked_path = {},
        .from_web_store = package.from_web_store,
        .pending_update_version = {},
    };
    if (auto index = m_extensions.find_first_index_if([&](auto const& extension) { return extension.id == id; }); index.has_value()) {
        auto& old = m_extensions[*index];
        installed.enabled = old.enabled;
        installed.installed_at = old.installed_at;
        installed.pinned = old.pinned;
        // NB: A signed update of an extension known by its name binds the extension to its key from now on.
        if (old.identity == ExtensionIdentity::SignedCrx && package.identity != ExtensionIdentity::SignedCrx)
            installed.identity = old.identity;
        // NB: An update keeps the grants the new manifest still offers.
        auto old_permissions = old.granted_permissions;
        auto old_hosts = old.granted_host_permissions;
        old = move(installed);
        grant_optional_in_memory(old, old_permissions, old_hosts);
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
    // NB: The folder of an extension loaded from one is the user's; only the browser's own copy is deleted.
    auto was_unpacked = m_extensions[*index].unpacked_path.has_value();
    m_extensions.remove(*index);
    TRY(save());
    auto own_copy = LexicalPath::join(m_directory, id).string();
    if (!was_unpacked && is_valid_id(id) && !m_directory.is_empty() && FileSystem::exists(own_copy))
        TRY(FileSystem::remove(own_copy, FileSystem::RecursionMode::Allowed));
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

bool ExtensionStore::grant_optional_in_memory(InstalledExtension& extension, Vector<String> const& permissions, Vector<String> const& hosts)
{
    auto const& manifest = extension.manifest;
    if (!all_of(permissions, [&](auto const& permission) { return manifest.optional_permissions.contains_slow(permission); }))
        return false;
    if (!all_of(hosts, [&](auto const& host) { return manifest.optional_host_permissions.contains_slow(host); }))
        return false;
    auto add = [](Vector<String> const& items, Vector<String>& granted, Vector<String>& effective) {
        // NB: What the manifest requires anyway is not a grant, so taking grants back never takes it.
        for (auto const& item : items) {
            if (effective.contains_slow(item))
                continue;
            granted.append(item);
            effective.append(item);
        }
    };
    add(permissions, extension.granted_permissions, extension.manifest.permissions);
    add(hosts, extension.granted_host_permissions, extension.manifest.host_permissions);
    return true;
}

ErrorOr<void> ExtensionStore::grant_optional(StringView id, Vector<String> const& permissions, Vector<String> const& hosts)
{
    for (auto& extension : m_extensions) {
        if (extension.id != id)
            continue;
        if (!grant_optional_in_memory(extension, permissions, hosts))
            return Error::from_string_literal("The manifest does not offer these permissions");
        return save();
    }
    return Error::from_string_literal("No such extension");
}

ErrorOr<void> ExtensionStore::revoke_optional(StringView id, Vector<String> const& permissions, Vector<String> const& hosts)
{
    for (auto& extension : m_extensions) {
        if (extension.id != id)
            continue;
        // NB: Only granted ones go; what the manifest requires stays.
        auto take = [](Vector<String> const& items, Vector<String>& granted, Vector<String>& effective) {
            for (auto const& item : items) {
                if (!granted.contains_slow(item))
                    continue;
                granted.remove_all_matching([&](auto const& entry) { return entry == item; });
                effective.remove_all_matching([&](auto const& entry) { return entry == item; });
            }
        };
        take(permissions, extension.granted_permissions, extension.manifest.permissions);
        take(hosts, extension.granted_host_permissions, extension.manifest.host_permissions);
        return save();
    }
    return Error::from_string_literal("No such extension");
}

ErrorOr<ByteBuffer> ExtensionStore::read_file(StringView id, StringView path) const
{
    auto extension = find(id);
    if (!extension.has_value())
        return Error::from_string_literal("No such extension");
    auto normalized = normalized_archive_path(path);
    if (!normalized.has_value())
        return Error::from_string_literal("No such file");
    auto full_path = LexicalPath::join(directory_of(id), *normalized).string();
    // NB: A folder the user loaded may hold links; an extension reads only files that really are in its folder.
    if (extension->unpacked_path.has_value()) {
        auto root = TRY(FileSystem::real_path(*extension->unpacked_path));
        auto real = TRY(FileSystem::real_path(full_path));
        if (!real.starts_with(ByteString::formatted("{}/", root)) && !real.starts_with(ByteString::formatted("{}\\", root)))
            return Error::from_string_literal("No such file");
    }
    auto file = TRY(Core::File::open(full_path, Core::File::OpenMode::Read));
    return file->read_until_eof();
}

URL::URL ExtensionStore::url_for(StringView id, StringView path)
{
    while (path.starts_with('/'))
        path = path.substring_view(1);
    auto url = URL::Parser::basic_parse(ByteString::formatted("dumango-extension://{}/{}", id, path));
    VERIFY(url.has_value());
    return url.release_value();
}

Optional<String> ExtensionStore::id_of(URL::URL const& url)
{
    if (url.scheme() != "dumango-extension"sv || !url.host().has_value())
        return {};
    auto id = url.serialized_host();
    if (!is_valid_id(id))
        return {};
    return MUST(String::from_utf8(id));
}

Optional<URL::URL> ExtensionStore::background_url(StringView id) const
{
    auto extension = find(id);
    if (!extension.has_value() || !extension->enabled)
        return {};
    auto const& manifest = extension->manifest;
    if (manifest.background_page.has_value())
        return url_for(id, *manifest.background_page);
    if (!manifest.background_scripts.is_empty() || manifest.background_service_worker.has_value())
        return url_for(id, generated_background_page);
    return {};
}

// NB: The pages of an extension run only its own scripts, as in Chrome, and WebAssembly, which Bitwarden needs.
static constexpr auto default_extension_page_policy = "script-src 'self' 'wasm-unsafe-eval'; object-src 'self'"sv;

ErrorOr<ExtensionStore::FileResponse> ExtensionStore::file_response(URL::URL const& url, Requester requester, Optional<URL::URL const&> requesting_document) const
{
    auto id = id_of(url);
    if (!id.has_value())
        return Error::from_string_literal("Not the URL of an extension");
    auto extension = find(*id);
    if (!extension.has_value() || !extension->enabled)
        return Error::from_string_literal("No such extension");
    auto path_bytes = URL::percent_decode(url.serialize_path());
    auto path = StringView { path_bytes };
    while (path.starts_with('/'))
        path = path.substring_view(1);

    bool web_accessible = extension->manifest.is_web_accessible(path, requesting_document);
    if (requester == Requester::Other && !web_accessible)
        return Error::from_string_literal("The file is not web accessible");

    FileResponse response;
    if (path == generated_background_page) {
        auto const& manifest = extension->manifest;
        if (manifest.background_page.has_value() || (manifest.background_scripts.is_empty() && !manifest.background_service_worker.has_value()))
            return Error::from_string_literal("No such file");
        StringBuilder html;
        html.append("<!DOCTYPE html>\n<meta charset=\"utf-8\">\n"sv);
        // NB: A service worker resolves importScripts() and fetch() relative to its own script, as in a worker.
        if (manifest.background_service_worker.has_value())
            html.appendff("<base href=\"/{}\">\n", escape_html_entities(*manifest.background_service_worker));
        auto type = manifest.background_is_module ? " type=\"module\""sv : ""sv;
        auto scripts = manifest.background_scripts;
        if (manifest.background_service_worker.has_value())
            scripts.append(*manifest.background_service_worker);
        for (auto const& script : scripts) {
            auto escaped = escape_html_entities(script);
            html.appendff("<script{} src=\"/{}\"></script>\n", type, escaped);
        }
        response.body = TRY(ByteBuffer::copy(html.string_view().bytes()));
        response.headers.append({ "Content-Type"sv, "text/html; charset=utf-8"sv });
    } else {
        response.body = TRY(read_file(*id, path));
        auto headers = Web::response_headers_for_file(path, response.body.size(), {});
        response.headers = headers->headers();
    }
    auto policy = extension->manifest.content_security_policy.value_or(MUST(String::from_utf8(default_extension_page_policy)));
    response.headers.append({ "Content-Security-Policy"sv, policy.to_byte_string() });
    response.headers.append({ "Cache-Control"sv, "no-cache"sv });
    response.headers.append({ "X-Content-Type-Options"sv, "nosniff"sv });
    if (web_accessible)
        response.headers.append({ "Access-Control-Allow-Origin"sv, "*"sv });
    return response;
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

JsonValue ExtensionStore::manifest_json_for(StringView id) const
{
    auto bytes = read_file(id, "manifest.json"sv);
    if (bytes.is_error())
        return JsonObject {};
    auto text = StringView { bytes.value().bytes() };
    if (text.starts_with("\xEF\xBB\xBF"sv))
        text = text.substring_view(3);
    auto json = JsonValue::from_string(text);
    if (json.is_error() || !json.value().is_object())
        return JsonObject {};
    return json.release_value();
}

// https://developer.chrome.com/docs/extensions/reference/api/i18n: German messages where the extension has them, and
// those of its default locale for the rest.
JsonObject ExtensionStore::messages_for(StringView id) const
{
    auto manifest = manifest_json_for(id);
    auto default_locale = manifest.as_object().get_string("default_locale"sv).value_or("en"_string);
    JsonObject messages;
    for (auto locale : { default_locale.bytes_as_string_view(), "de"sv }) {
        if (locale.contains('/') || locale.contains('.'))
            continue;
        auto bytes = read_file(id, ByteString::formatted("_locales/{}/messages.json", locale));
        if (bytes.is_error())
            continue;
        auto text = StringView { bytes.value().bytes() };
        if (text.starts_with("\xEF\xBB\xBF"sv))
            text = text.substring_view(3);
        if (auto parsed = JsonValue::from_string(text); !parsed.is_error() && parsed.value().is_object()) {
            parsed.value().as_object().for_each_member([&](String const& key, JsonValue const& value) {
                messages.set(key, value);
            });
        }
    }
    return messages;
}

String ExtensionStore::context_json_for(StringView id) const
{
    if (auto cached = m_content_contexts.get(id); cached.has_value())
        return *cached;
    JsonObject context;
    context.set("id"sv, id);
    context.set("kind"sv, "content"sv);
    if (!find(id).has_value())
        return context.serialized();
    context.set("manifest"sv, manifest_json_for(id));
    context.set("messages"sv, messages_for(id));
    auto json = context.serialized();
    m_content_contexts.set(MUST(String::from_utf8(id)), json);
    return json;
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
            ResolvedContentScript entry { .extension_id = extension.id, .run_at = script.run_at, .main_world = script.main_world, .js_sources = {}, .css_sources = {} };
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
