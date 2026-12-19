/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/Base64.h>
#include <AK/LexicalPath.h>
#include <AK/ScopeGuard.h>
#include <AK/Vector.h>
#include <LibCore/Directory.h>
#include <LibCore/File.h>
#include <LibCore/StandardPaths.h>
#include <LibCore/System.h>
#include <LibFileSystem/FileSystem.h>
#include <LibTest/TestCase.h>
#include <LibWebView/ExtensionCrx.h>
#include <LibWebView/Extensions.h>

#include "ExtensionCrxFixtures.h"

// NB: The decoded files live as long as the test, so their bytes can be passed straight on.
static ReadonlyBytes fixture(StringView base64)
{
    static Vector<ByteBuffer> s_decoded;
    s_decoded.append(MUST(decode_base64(base64)));
    return s_decoded.last().bytes();
}

static ByteString scratch_directory(StringView name)
{
    return LexicalPath::join(Core::StandardPaths::tempfile_directory(), ByteString::formatted("test-crx-{}-{}", name, Core::System::getpid())).string();
}

TEST_CASE(crx3_signatures_prove_the_id)
{
    auto rsa = MUST(WebView::verify_crx3(fixture(crx_fixture_good_rsa)));
    EXPECT(rsa.is_crx3);
    EXPECT_EQ(rsa.id, crx_fixture_rsa_id);

    // A file with an ECDSA and an RSA signature takes the id of the key it names.
    auto ec = MUST(WebView::verify_crx3(fixture(crx_fixture_good_ec)));
    EXPECT_EQ(ec.id, crx_fixture_ec_id);

    // One changed byte in the archive, or an id no signature belongs to, refuses the file.
    EXPECT(WebView::verify_crx3(fixture(crx_fixture_tampered)).is_error());
    EXPECT(WebView::verify_crx3(fixture(crx_fixture_wrong_id)).is_error());

    // A ZIP archive is no CRX3 file and proves nothing.
    auto zip = MUST(WebView::verify_crx3(fixture(crx_fixture_keyed_zip)));
    EXPECT(!zip.is_crx3);
    EXPECT(!zip.id.has_value());

    // Truncated headers are refused rather than read past.
    EXPECT(WebView::verify_crx3(fixture(crx_fixture_good_rsa).slice(0, 40)).is_error());
}

TEST_CASE(chrome_ids_come_from_keys_and_paths)
{
    auto path_id = WebView::chrome_extension_id_from_path("/srv/extension"sv);
    EXPECT_EQ(path_id.bytes().size(), 32u);
    EXPECT_NE(WebView::chrome_extension_id_from_path("/srv/a"sv), WebView::chrome_extension_id_from_path("/srv/b"sv));
    EXPECT(!WebView::chrome_extension_id_from_manifest_key("kein schluessel"sv).has_value());

    auto package = MUST(WebView::ExtensionStore::read_package(fixture(crx_fixture_keyed_zip)));
    EXPECT(package.identity == WebView::ExtensionIdentity::ManifestKey);
    EXPECT_EQ(package.id, crx_fixture_rsa_id);
}

TEST_CASE(only_a_signed_file_replaces_a_signed_extension)
{
    auto directory = scratch_directory("signed"sv);
    ScopeGuard cleanup = [&] { (void)FileSystem::remove(directory, FileSystem::RecursionMode::Allowed); };
    auto store = WebView::ExtensionStore::create(directory);

    auto id = MUST(store->install(fixture(crx_fixture_good_rsa)));
    EXPECT_EQ(id, crx_fixture_rsa_id);
    EXPECT(store->find(id)->identity == WebView::ExtensionIdentity::SignedCrx);
    EXPECT(store->find(id)->pinned);

    // A ZIP whose manifest names the same key could come from anyone, so it may not take the extension's place.
    EXPECT(store->install(fixture(crx_fixture_keyed_zip)).is_error());
    EXPECT_EQ(store->find(id)->manifest.version, "1.0"sv);

    // A signed update replaces it and keeps its state.
    MUST(store->set_pinned(id, false));
    MUST(store->install(fixture(crx_fixture_good_rsa)));
    EXPECT_EQ(store->extensions().size(), 1u);
    EXPECT(!store->find(id)->pinned);

    // The state survives a restart.
    auto reloaded = WebView::ExtensionStore::create(directory);
    EXPECT(reloaded->find(id)->identity == WebView::ExtensionIdentity::SignedCrx);
    EXPECT(!reloaded->find(id)->pinned);
}

TEST_CASE(an_unpacked_folder_runs_from_where_it_is)
{
    auto directory = scratch_directory("profile"sv);
    auto folder = scratch_directory("folder"sv);
    auto outside = scratch_directory("outside"sv);
    ScopeGuard cleanup = [&] {
        (void)FileSystem::remove(directory, FileSystem::RecursionMode::Allowed);
        (void)FileSystem::remove(folder, FileSystem::RecursionMode::Allowed);
        (void)FileSystem::remove(outside, FileSystem::RecursionMode::Allowed);
    };
    MUST(Core::Directory::create(folder, Core::Directory::CreateDirectories::Yes));
    MUST(Core::Directory::create(outside, Core::Directory::CreateDirectories::Yes));
    auto write = [](ByteString const& path, StringView contents) {
        auto file = MUST(Core::File::open(path, Core::File::OpenMode::Write | Core::File::OpenMode::Truncate));
        MUST(file->write_until_depleted(contents.bytes()));
    };
    write(LexicalPath::join(folder, "manifest.json"sv).string(), R"({"manifest_version":3,"name":"Ordner","version":"1.0","action":{}})"sv);
    write(LexicalPath::join(outside, "secret.txt"sv).string(), "geheim"sv);
#if !defined(AK_OS_WINDOWS)
    MUST(Core::System::symlink(LexicalPath::join(outside, "secret.txt"sv).string(), LexicalPath::join(folder, "link.txt"sv).string()));
#endif

    auto store = WebView::ExtensionStore::create(directory);
    auto id = MUST(store->install_unpacked(folder));
    EXPECT_EQ(id, WebView::chrome_extension_id_from_path(MUST(FileSystem::real_path(folder))));
    EXPECT(store->find(id)->identity == WebView::ExtensionIdentity::Unpacked);
    EXPECT_EQ(MUST(store->read_file(id, "manifest.json"sv)).size() > 0, true);
#if !defined(AK_OS_WINDOWS)
    // A link out of the folder reads nothing.
    EXPECT(store->read_file(id, "link.txt"sv).is_error());
#endif

    // A change in the folder shows after reloading it.
    write(LexicalPath::join(folder, "manifest.json"sv).string(), R"({"manifest_version":3,"name":"Ordner","version":"1.1","action":{}})"sv);
    MUST(store->reload_unpacked(id));
    EXPECT_EQ(store->find(id)->manifest.version, "1.1"sv);

    // Removing the extension leaves the folder alone.
    MUST(store->uninstall(id));
    EXPECT(FileSystem::exists(LexicalPath::join(folder, "manifest.json"sv).string()));
}
