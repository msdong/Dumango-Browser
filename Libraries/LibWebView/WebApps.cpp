/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/Endian.h>
#include <AK/JsonArray.h>
#include <AK/JsonObject.h>
#include <AK/JsonValue.h>
#include <AK/LexicalPath.h>
#include <AK/StringBuilder.h>
#include <LibCore/Directory.h>
#include <LibCore/File.h>
#include <LibCore/System.h>
#include <LibCrypto/Hash/Hash.h>
#include <LibFileSystem/FileSystem.h>
#include <LibURL/Parser.h>
#include <LibWebView/Utilities.h>
#include <LibWebView/WebApps.h>

namespace WebView {

static constexpr size_t maximum_manifest_size = 512 * KiB;
static constexpr size_t maximum_icon_size = 1 * MiB;
static constexpr u32 maximum_icon_side = 1024;
static constexpr size_t maximum_name_length = 100;

static URL::URL without_fragment(URL::URL url)
{
    url.set_fragment({});
    return url;
}

// https://www.w3.org/TR/appmanifest/#dfn-within-scope
static bool is_within_scope(URL::URL const& url, URL::URL const& scope)
{
    if (!url.origin().is_same_origin(scope.origin()))
        return false;
    auto path = url.serialize_path();
    auto scope_path = scope.serialize_path();
    return path.starts_with(scope_path);
}

bool InstalledWebApp::is_in_scope(URL::URL const& url) const
{
    return is_within_scope(url, scope);
}

Optional<WebAppManifestIcon> WebAppManifest::best_icon() const
{
    Optional<WebAppManifestIcon> best;
    auto score = [](WebAppManifestIcon const& icon) -> i64 {
        // NB: An icon of no stated size may be of any size, and comes after those that say they fit.
        if (icon.size == 0)
            return 100000;
        return icon.size >= 256 ? icon.size - 256 : (256 - icon.size) * 4;
    };
    for (auto const& icon : icons) {
        if (!icon.is_png || icon.is_maskable_only)
            continue;
        if (!best.has_value() || score(icon) < score(*best))
            best = icon;
    }
    return best;
}

static u32 largest_size(StringView sizes)
{
    u32 largest = 0;
    for (auto size : sizes.split_view_if(is_ascii_space)) {
        auto parts = size.split_view_if([](char c) { return c == 'x' || c == 'X'; });
        if (parts.size() != 2)
            continue;
        auto width = parts[0].to_number<u32>();
        auto height = parts[1].to_number<u32>();
        if (width.has_value() && height.has_value())
            largest = max(largest, max(*width, *height));
    }
    return largest;
}

Optional<WebAppManifest> process_web_app_manifest(StringView json, URL::URL const& manifest_url, URL::URL const& document_url)
{
    if (json.length() > maximum_manifest_size)
        return {};
    auto parsed = JsonValue::from_string(json);
    if (parsed.is_error() || !parsed.value().is_object())
        return {};
    auto const& object = parsed.value().as_object();

    WebAppManifest manifest;
    manifest.manifest_url = manifest_url;

    // https://www.w3.org/TR/appmanifest/#start_url-member
    manifest.start_url = document_url;
    if (auto start = object.get_string("start_url"sv); start.has_value()) {
        if (auto url = URL::Parser::basic_parse(*start, manifest_url); url.has_value() && url->origin().is_same_origin(document_url.origin()))
            manifest.start_url = url.release_value();
    }

    // https://www.w3.org/TR/appmanifest/#id-member
    manifest.id = without_fragment(manifest.start_url);
    if (auto id = object.get_string("id"sv); id.has_value() && !id->is_empty()) {
        if (auto url = URL::Parser::basic_parse(*id, manifest.start_url); url.has_value() && url->origin().is_same_origin(manifest.start_url.origin()))
            manifest.id = without_fragment(url.release_value());
    }

    // https://www.w3.org/TR/appmanifest/#scope-member
    auto default_scope = manifest.start_url;
    {
        auto path = default_scope.serialize_path();
        auto last_slash = path.find_last('/');
        auto directory = last_slash.has_value() ? path.substring_view(0, *last_slash + 1) : "/"sv;
        default_scope = URL::Parser::basic_parse(directory, manifest.start_url).value_or(manifest.start_url);
        default_scope.set_query({});
        default_scope.set_fragment({});
    }
    manifest.scope = default_scope;
    if (auto scope = object.get_string("scope"sv); scope.has_value()) {
        if (auto url = URL::Parser::basic_parse(*scope, manifest_url); url.has_value() && is_within_scope(manifest.start_url, *url)) {
            url->set_query({});
            url->set_fragment({});
            manifest.scope = url.release_value();
        }
    }

    // https://www.w3.org/TR/appmanifest/#name-member
    auto name = object.get_string("name"sv);
    if (!name.has_value() || name->bytes_as_string_view().trim_whitespace().is_empty())
        name = object.get_string("short_name"sv);
    if (!name.has_value())
        return {};
    auto trimmed = name->bytes_as_string_view().trim_whitespace();
    if (trimmed.is_empty())
        return {};
    // NB: A name becomes a window title and a launcher's name, so it keeps to one line of reasonable length.
    StringBuilder clean_name;
    size_t count = 0;
    for (auto code_point : Utf8View { trimmed }) {
        if (count++ >= maximum_name_length)
            break;
        clean_name.append_code_point(code_point < 0x20 || code_point == 0x7f ? ' ' : code_point);
    }
    manifest.name = MUST(clean_name.to_string());

    // https://www.w3.org/TR/appmanifest/#display-member
    manifest.display = "browser"_string;
    if (auto display = object.get_string("display"sv); display.has_value() && display->is_one_of("fullscreen"sv, "standalone"sv, "minimal-ui"sv, "browser"sv))
        manifest.display = *display;

    if (auto color = object.get_string("theme_color"sv); color.has_value())
        manifest.theme_color = Gfx::Color::from_string(*color);
    if (auto color = object.get_string("background_color"sv); color.has_value())
        manifest.background_color = Gfx::Color::from_string(*color);

    // https://www.w3.org/TR/appmanifest/#icons-member
    if (auto icons = object.get_array("icons"sv); icons.has_value()) {
        icons->for_each([&](JsonValue const& value) {
            if (!value.is_object() || manifest.icons.size() >= 32)
                return;
            auto const& entry = value.as_object();
            auto src = entry.get_string("src"sv);
            if (!src.has_value())
                return;
            auto url = URL::Parser::basic_parse(*src, manifest_url);
            if (!url.has_value() || !url->scheme().is_one_of("http"sv, "https"sv))
                return;
            WebAppManifestIcon icon;
            icon.src = url.release_value();
            if (auto sizes = entry.get_string("sizes"sv); sizes.has_value())
                icon.size = largest_size(*sizes);
            auto type = entry.get_string("type"sv);
            icon.is_png = type.has_value() ? type->equals_ignoring_ascii_case("image/png"sv)
                                           : icon.src.serialize_path().ends_with(".png"sv, CaseSensitivity::CaseInsensitive);
            if (auto purpose = entry.get_string("purpose"sv); purpose.has_value()) {
                auto purposes = purpose->bytes_as_string_view().split_view_if(is_ascii_space);
                icon.is_maskable_only = !purposes.is_empty() && !any_of(purposes, [](auto p) { return p.equals_ignoring_ascii_case("any"sv); });
            }
            manifest.icons.append(move(icon));
        });
    }
    if (!manifest.best_icon().has_value())
        return {};
    return manifest;
}

bool is_acceptable_web_app_icon(ReadonlyBytes bytes)
{
    // NB: Only the PNG signature and the size in its header are read here; the image is decoded by whatever shows it.
    static constexpr Array<u8, 8> signature { 0x89, 'P', 'N', 'G', '\r', '\n', 0x1a, '\n' };
    if (bytes.size() < 24 || bytes.size() > maximum_icon_size || bytes.slice(0, 8) != signature.span() || bytes.slice(12, 4) != "IHDR"sv.bytes())
        return false;
    auto width = AK::convert_between_host_and_big_endian(*reinterpret_cast<u32 const*>(bytes.offset(16)));
    auto height = AK::convert_between_host_and_big_endian(*reinterpret_cast<u32 const*>(bytes.offset(20)));
    return width >= 16 && height >= 16 && width <= maximum_icon_side && height <= maximum_icon_side;
}

NonnullOwnPtr<WebAppStore> WebAppStore::create(ByteString directory)
{
    auto store = adopt_own(*new WebAppStore(move(directory)));
    store->load();
    return store;
}

WebAppStore::WebAppStore(ByteString directory)
    : m_directory(move(directory))
{
}

ByteString WebAppStore::file_name_for(StringView id)
{
    auto digest = Crypto::Hash::digest(Crypto::Hash::HashKind::SHA256, id.bytes());
    StringBuilder builder;
    for (auto byte : digest.bytes().slice(0, 10))
        builder.appendff("{:02x}", byte);
    return builder.to_byte_string();
}

void WebAppStore::load()
{
    auto file = Core::File::open(LexicalPath::join(m_directory, "Apps.json"sv).string(), Core::File::OpenMode::Read);
    if (file.is_error())
        return;
    auto contents = file.value()->read_until_eof();
    if (contents.is_error())
        return;
    auto json = JsonValue::from_string(StringView { contents.value() });
    if (json.is_error() || !json.value().is_object())
        return;
    auto apps = json.value().as_object().get_array("apps"sv);
    if (!apps.has_value())
        return;
    apps->for_each([&](JsonValue const& value) {
        if (!value.is_object())
            return;
        auto const& entry = value.as_object();
        auto id = entry.get_string("id"sv);
        auto name = entry.get_string("name"sv);
        auto start = entry.get_string("startUrl"sv);
        auto scope = entry.get_string("scope"sv);
        if (!id.has_value() || !name.has_value() || !start.has_value() || !scope.has_value())
            return;
        auto start_url = URL::Parser::basic_parse(*start);
        auto scope_url = URL::Parser::basic_parse(*scope);
        if (!start_url.has_value() || !scope_url.has_value() || !start_url->scheme().is_one_of("http"sv, "https"sv))
            return;
        InstalledWebApp app {
            .id = *id,
            .name = *name,
            .start_url = start_url.release_value(),
            .scope = scope_url.release_value(),
            .theme_color = {},
            .icon_path = LexicalPath::join(m_directory, "Apps"sv, ByteString::formatted("{}.png", file_name_for(*id))).string(),
            .installed_at = UnixDateTime::from_milliseconds_since_epoch(entry.get_integer<i64>("installedAt"sv).value_or(0)),
        };
        if (auto color = entry.get_string("themeColor"sv); color.has_value())
            app.theme_color = Gfx::Color::from_string(*color);
        m_apps.append(move(app));
    });
}

ErrorOr<void> WebAppStore::save() const
{
    JsonArray apps;
    for (auto const& app : m_apps) {
        JsonObject entry;
        entry.set("id"sv, app.id);
        entry.set("name"sv, app.name);
        entry.set("startUrl"sv, app.start_url.serialize());
        entry.set("scope"sv, app.scope.serialize());
        if (app.theme_color.has_value())
            entry.set("themeColor"sv, app.theme_color->to_string_without_alpha());
        entry.set("installedAt"sv, app.installed_at.milliseconds_since_epoch());
        TRY(apps.append(move(entry)));
    }
    JsonObject root;
    root.set("apps"sv, move(apps));
    return write_json_file(LexicalPath::join(m_directory, "Apps.json"sv).string(), root);
}

Optional<InstalledWebApp const&> WebAppStore::find(StringView id) const
{
    for (auto const& app : m_apps) {
        if (app.id == id)
            return app;
    }
    return {};
}

Optional<InstalledWebApp const&> WebAppStore::find_for_url(URL::URL const& url) const
{
    Optional<InstalledWebApp const&> best;
    for (auto const& app : m_apps) {
        // NB: Of nested scopes, the narrowest one is the app's.
        if (app.is_in_scope(url) && (!best.has_value() || app.scope.serialize_path().length() > best->scope.serialize_path().length()))
            best = app;
    }
    return best;
}

ErrorOr<InstalledWebApp> WebAppStore::install(WebAppManifest const& manifest, ReadonlyBytes icon_png)
{
    if (!is_acceptable_web_app_icon(icon_png))
        return Error::from_string_literal("The icon of the app is not a PNG image of an acceptable size");
    auto id = manifest.id.serialize();
    auto icons_directory = LexicalPath::join(m_directory, "Apps"sv).string();
    TRY(Core::Directory::create(icons_directory, Core::Directory::CreateDirectories::Yes, 0700));
    auto icon_path = LexicalPath::join(icons_directory, ByteString::formatted("{}.png", file_name_for(id))).string();
    {
        auto file = TRY(Core::File::open(icon_path, Core::File::OpenMode::Write | Core::File::OpenMode::Truncate, 0600));
        TRY(file->write_until_depleted(icon_png));
    }

    InstalledWebApp app {
        .id = id,
        .name = manifest.name,
        .start_url = manifest.start_url,
        .scope = manifest.scope,
        .theme_color = manifest.theme_color,
        .icon_path = icon_path,
        .installed_at = UnixDateTime::now(),
    };
    m_apps.remove_all_matching([&](auto const& existing) { return existing.id == id; });
    m_apps.append(app);
    TRY(save());
    return app;
}

ErrorOr<void> WebAppStore::uninstall(StringView id)
{
    auto removed = m_apps.remove_all_matching([&](auto const& app) {
        if (app.id != id)
            return false;
        (void)FileSystem::remove(app.icon_path, FileSystem::RecursionMode::Disallowed);
        return true;
    });
    if (!removed)
        return Error::from_string_literal("No app with this identity is installed");
    return save();
}

}
