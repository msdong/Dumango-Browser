/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/Array.h>
#include <AK/LexicalPath.h>
#include <LibCore/StandardPaths.h>
#include <LibCore/System.h>
#include <LibFileSystem/FileSystem.h>
#include <LibTest/TestCase.h>
#include <LibURL/Parser.h>
#include <LibWebView/Extensions.h>

static URL::URL url(StringView text)
{
    return URL::Parser::basic_parse(text).release_value();
}

static u32 crc32(ReadonlyBytes bytes)
{
    u32 crc = 0xFFFFFFFFu;
    for (auto byte : bytes) {
        crc ^= byte;
        for (int bit = 0; bit < 8; ++bit)
            crc = (crc & 1) ? (0xEDB88320u ^ (crc >> 1)) : (crc >> 1);
    }
    return crc ^ 0xFFFFFFFFu;
}

static void append_u16(ByteBuffer& buffer, u16 value)
{
    buffer.append(static_cast<u8>(value));
    buffer.append(static_cast<u8>(value >> 8));
}

static void append_u32(ByteBuffer& buffer, u32 value)
{
    for (int shift = 0; shift < 32; shift += 8)
        buffer.append(static_cast<u8>(value >> shift));
}

// A ZIP archive of stored files, as the APPNOTE describes it.
static ByteBuffer make_zip(Vector<Array<StringView, 2>> const& files, u32 corrupt_crc_of_index = 0xFFFFFFFF)
{
    ByteBuffer archive;
    ByteBuffer directory;
    for (size_t index = 0; index < files.size(); ++index) {
        auto name = files[index][0];
        auto contents = files[index][1].bytes();
        auto crc = crc32(contents) ^ (index == corrupt_crc_of_index ? 1u : 0u);
        auto offset = static_cast<u32>(archive.size());
        append_u32(archive, 0x04034b50);
        append_u16(archive, 20);
        append_u16(archive, 0);
        append_u16(archive, 0);
        append_u32(archive, 0);
        append_u32(archive, crc);
        append_u32(archive, contents.size());
        append_u32(archive, contents.size());
        append_u16(archive, name.length());
        append_u16(archive, 0);
        archive.append(name.bytes());
        archive.append(contents);

        append_u32(directory, 0x02014b50);
        append_u16(directory, 20);
        append_u16(directory, 20);
        append_u16(directory, 0);
        append_u16(directory, 0);
        append_u32(directory, 0);
        append_u32(directory, crc);
        append_u32(directory, contents.size());
        append_u32(directory, contents.size());
        append_u16(directory, name.length());
        append_u16(directory, 0);
        append_u16(directory, 0);
        append_u16(directory, 0);
        append_u16(directory, 0);
        append_u32(directory, 0);
        append_u32(directory, offset);
        directory.append(name.bytes());
    }
    auto directory_offset = static_cast<u32>(archive.size());
    archive.append(directory);
    append_u32(archive, 0x06054b50);
    append_u16(archive, 0);
    append_u16(archive, 0);
    append_u16(archive, files.size());
    append_u16(archive, files.size());
    append_u32(archive, directory.size());
    append_u32(archive, directory_offset);
    append_u16(archive, 0);
    return archive;
}

static constexpr auto manifest_json = R"({"manifest_version":3,"name":"__MSG_name__","version":"1.2","default_locale":"en",
    "content_scripts":[{"matches":["https://*.example.com/*"],"exclude_matches":["https://secret.example.com/*"],"js":["content.js"],"css":["style.css"],"run_at":"document_start"},
    {"matches":["<all_urls>"],"js":["missing.js"]}],
    "background":{"service_worker":"background.js"},"action":{"default_popup":"popup.html","default_title":"Öffnen"},
    "icons":{"16":"icon16.png","128":"icon128.png"},"permissions":["storage"],"host_permissions":["https://*.example.com/*"]})"sv;

TEST_CASE(match_patterns_follow_chrome)
{
    EXPECT(WebView::match_pattern_matches("<all_urls>"sv, url("https://a.test/x"sv)));
    EXPECT(!WebView::match_pattern_matches("<all_urls>"sv, url("about:blank"sv)));
    EXPECT(WebView::match_pattern_matches("*://*.example.com/*"sv, url("http://www.example.com/a?b"sv)));
    EXPECT(WebView::match_pattern_matches("*://*.example.com/*"sv, url("https://example.com/"sv)));
    EXPECT(!WebView::match_pattern_matches("*://*.example.com/*"sv, url("https://badexample.com/"sv)));
    EXPECT(!WebView::match_pattern_matches("*://*.example.com/*"sv, url("file:///etc/passwd"sv)));
    EXPECT(WebView::match_pattern_matches("https://mail.test/inbox/*"sv, url("https://mail.test/inbox/42"sv)));
    EXPECT(!WebView::match_pattern_matches("https://mail.test/inbox/*"sv, url("https://mail.test/outbox/42"sv)));
    EXPECT(!WebView::match_pattern_is_valid("https://*foo.test/*"sv));
    EXPECT(!WebView::match_pattern_is_valid("ftp://a.test/*"sv));
}

TEST_CASE(an_archive_is_read_and_checked)
{
    auto archive = make_zip({ { "manifest.json"sv, "{}"sv }, { "./js/a.js"sv, "1"sv }, { "dir/"sv, ""sv } });
    auto files = MUST(WebView::read_extension_archive(archive));
    EXPECT_EQ(files.size(), 2u);
    EXPECT(files.contains("js/a.js"sv));

    auto escaping = make_zip({ { "../evil.js"sv, "x"sv } });
    EXPECT(WebView::read_extension_archive(escaping).is_error());
    auto absolute = make_zip({ { "/etc/evil"sv, "x"sv } });
    EXPECT(WebView::read_extension_archive(absolute).is_error());
    auto damaged = make_zip({ { "a.js"sv, "x"sv } }, 0);
    EXPECT(WebView::read_extension_archive(damaged).is_error());
    EXPECT(WebView::read_extension_archive("not a zip"sv.bytes()).is_error());

    // NB: A CRX3 file is the archive behind a header.
    ByteBuffer crx;
    crx.append("Cr24"sv.bytes());
    append_u32(crx, 3);
    append_u32(crx, 4);
    append_u32(crx, 0);
    crx.append(archive);
    EXPECT_EQ(MUST(WebView::read_extension_archive(crx)).size(), 2u);
}

TEST_CASE(an_extension_is_installed_and_offers_its_content_scripts)
{
    auto directory = LexicalPath::join(Core::StandardPaths::tempfile_directory(), ByteString::formatted("test-extensions-{}", Core::System::getpid())).string();
    ScopeGuard cleanup = [&] { (void)FileSystem::remove(directory, FileSystem::RecursionMode::Allowed); };

    auto archive = make_zip({
        { "manifest.json"sv, manifest_json },
        { "_locales/en/messages.json"sv, R"({"name":{"message":"Testerweiterung"}})"sv },
        { "content.js"sv, "document.title = 'x';"sv },
        { "style.css"sv, "body { color: red }"sv },
        { "background.js"sv, ""sv },
        { "popup.html"sv, "<p>Hallo</p>"sv },
        { "icon16.png"sv, "a"sv },
        { "icon128.png"sv, "b"sv },
    });

    {
        auto store = WebView::ExtensionStore::create(directory);
        auto id = MUST(store->install(archive));
        EXPECT_EQ(id.bytes().size(), 32u);
        auto extension = store->find(id);
        EXPECT(extension.has_value());
        EXPECT_EQ(extension->manifest.name, "Testerweiterung"sv);
        EXPECT_EQ(extension->manifest.content_scripts.size(), 1u);
        EXPECT_EQ(extension->manifest.background_service_worker, "background.js"sv);
        EXPECT_EQ(extension->manifest.action_popup, "popup.html"sv);
        EXPECT_EQ(extension->manifest.icon, "icon128.png"sv);

        auto scripts = store->content_scripts_for(url("https://www.example.com/page"sv), true);
        EXPECT_EQ(scripts.size(), 1u);
        EXPECT_EQ(scripts[0].js_sources[0], "document.title = 'x';"sv);
        EXPECT_EQ(scripts[0].css_sources[0], "body { color: red }"sv);
        EXPECT(scripts[0].run_at == WebView::ContentScriptRunAt::DocumentStart);
        EXPECT(store->content_scripts_for(url("https://secret.example.com/"sv), true).is_empty());
        EXPECT(store->content_scripts_for(url("https://www.example.com/page"sv), false).is_empty());
        EXPECT(store->read_file(id, "../Extensions.json"sv).is_error());

        MUST(store->set_enabled(id, false));
        EXPECT(store->content_scripts_for(url("https://www.example.com/page"sv), true).is_empty());
    }

    // The store keeps what was installed, with its state, over a restart.
    auto store = WebView::ExtensionStore::create(directory);
    EXPECT_EQ(store->extensions().size(), 1u);
    EXPECT(!store->extensions()[0].enabled);
    EXPECT_EQ(store->extensions()[0].manifest.name, "Testerweiterung"sv);
    auto id = store->extensions()[0].id;
    MUST(store->uninstall(id));
    EXPECT(store->extensions().is_empty());
    EXPECT(!FileSystem::exists(LexicalPath::join(directory, id).string()));
}
