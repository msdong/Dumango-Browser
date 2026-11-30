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
#include <LibURL/Parser.h>
#include <LibWebView/WebApps.h>

static URL::URL url(StringView text)
{
    return URL::Parser::basic_parse(text).release_value();
}

TEST_CASE(a_manifest_is_read_as_the_specification_says)
{
    auto json = R"({"name":"  Notizen  ","short_name":"N","start_url":"/app/?source=pwa","scope":"/app/","display":"standalone",
        "theme_color":"#336699","icons":[{"src":"icon-48.png","sizes":"48x48","type":"image/png"},
        {"src":"icon-512.png","sizes":"512x512","type":"image/png"},{"src":"mask.png","sizes":"256x256","type":"image/png","purpose":"maskable"},
        {"src":"icon-192.png","sizes":"192x192 128x128","type":"image/png"}]})"sv;
    auto manifest = WebView::process_web_app_manifest(json, url("https://notes.example/static/manifest.json"sv), url("https://notes.example/app/list"sv));
    EXPECT(manifest.has_value());
    EXPECT_EQ(manifest->name, "Notizen"sv);
    EXPECT_EQ(manifest->start_url.serialize(), "https://notes.example/app/?source=pwa"sv);
    EXPECT_EQ(manifest->scope.serialize(), "https://notes.example/app/"sv);
    EXPECT_EQ(manifest->display, "standalone"sv);
    EXPECT_EQ(manifest->theme_color, Gfx::Color(0x33, 0x66, 0x99));
    // A maskable-only icon is left out, and of the others the one closest to 256 pixels from above is taken.
    EXPECT_EQ(manifest->best_icon()->src.serialize(), "https://notes.example/static/icon-512.png"sv);
}

TEST_CASE(a_manifest_cannot_point_elsewhere)
{
    // A start URL of another origin falls back to the document, and a scope that does not hold the start URL to its
    // directory.
    auto json = R"({"name":"App","start_url":"https://evil.example/","scope":"/other/","icons":[{"src":"/i.png"}]})"sv;
    auto manifest = WebView::process_web_app_manifest(json, url("https://app.example/manifest.json"sv), url("https://app.example/start/page"sv));
    EXPECT(manifest.has_value());
    EXPECT_EQ(manifest->start_url.serialize(), "https://app.example/start/page"sv);
    EXPECT_EQ(manifest->scope.serialize(), "https://app.example/start/"sv);
    EXPECT_EQ(manifest->id.serialize(), "https://app.example/start/page"sv);
}

TEST_CASE(manifests_without_a_name_or_an_icon_are_not_installable)
{
    auto document = url("https://app.example/"sv);
    auto manifest_url = url("https://app.example/m.json"sv);
    EXPECT(!WebView::process_web_app_manifest(R"({"icons":[{"src":"i.png"}]})"sv, manifest_url, document).has_value());
    EXPECT(!WebView::process_web_app_manifest(R"({"name":"App","icons":[{"src":"i.svg","type":"image/svg+xml"}]})"sv, manifest_url, document).has_value());
    EXPECT(!WebView::process_web_app_manifest("[]"sv, manifest_url, document).has_value());
    EXPECT(!WebView::process_web_app_manifest("nicht JSON"sv, manifest_url, document).has_value());
    // A name keeps to one line.
    auto manifest = WebView::process_web_app_manifest(R"({"name":"Zeile\nZwei","icons":[{"src":"i.png"}]})"sv, manifest_url, document);
    EXPECT(manifest.has_value() && manifest->name == "Zeile Zwei"sv);
}

static ByteBuffer png_header(u32 width, u32 height)
{
    u8 bytes[] = { 0x89, 'P', 'N', 'G', '\r', '\n', 0x1a, '\n', 0, 0, 0, 13, 'I', 'H', 'D', 'R',
        u8(width >> 24), u8(width >> 16), u8(width >> 8), u8(width), u8(height >> 24), u8(height >> 16), u8(height >> 8), u8(height), 8, 6, 0, 0, 0 };
    return MUST(ByteBuffer::copy(ReadonlyBytes { bytes, sizeof(bytes) }));
}

TEST_CASE(installed_apps_are_kept_and_found_by_scope)
{
    auto good = png_header(256, 256);
    auto small = png_header(8, 8);
    auto huge = png_header(5000, 5000);
    auto icon = png_header(192, 192);
    EXPECT(WebView::is_acceptable_web_app_icon(good));
    EXPECT(!WebView::is_acceptable_web_app_icon(small));
    EXPECT(!WebView::is_acceptable_web_app_icon(huge));
    EXPECT(!WebView::is_acceptable_web_app_icon("GIF89a................."sv.bytes()));

    auto directory = LexicalPath::join(Core::StandardPaths::tempfile_directory(), ByteString::formatted("test-web-apps-{}", Core::System::getpid())).string();
    auto json = R"({"name":"Notizen","start_url":"/app/","icons":[{"src":"/i.png"}]})"sv;
    auto manifest = WebView::process_web_app_manifest(json, url("https://notes.example/m.json"sv), url("https://notes.example/app/"sv)).release_value();
    {
        auto store = WebView::WebAppStore::create(directory);
        auto app = store->install(manifest, icon);
        EXPECT(!app.is_error());
        EXPECT(FileSystem::exists(app.value().icon_path));
    }
    auto store = WebView::WebAppStore::create(directory);
    EXPECT_EQ(store->apps().size(), 1uz);
    EXPECT(store->find_for_url(url("https://notes.example/app/note/3"sv)).has_value());
    EXPECT(!store->find_for_url(url("https://notes.example/other"sv)).has_value());
    EXPECT(!store->find_for_url(url("https://evil.example/app/"sv)).has_value());
    EXPECT(!store->uninstall(store->apps()[0].id).is_error());
    EXPECT(store->apps().is_empty());
    MUST(FileSystem::remove(directory, FileSystem::RecursionMode::Allowed));
}
