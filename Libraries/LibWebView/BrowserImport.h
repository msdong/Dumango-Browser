/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/ByteBuffer.h>
#include <AK/ByteString.h>
#include <AK/Error.h>
#include <AK/JsonArray.h>
#include <AK/String.h>
#include <AK/Time.h>
#include <AK/Vector.h>
#include <LibWebView/Forward.h>

namespace WebView {

// What the browser can take over from another browser on this device: its bookmarks, its history and, where the
// other browser lets it, its saved passwords. The other browser's files are only read, from copies, so a browser that
// is open at the time keeps working undisturbed.
enum class ImportBrowserKind : u8 {
    Firefox,
    Chromium,
};

struct ImportSource {
    // Such as "firefox" or "chrome", with the profile directory it reads.
    String id;
    String name;
    ImportBrowserKind kind { ImportBrowserKind::Firefox };
    ByteString profile_directory;
};

struct ImportedVisit {
    String url;
    String title;
    UnixDateTime visited_at;
};

struct ImportedLogin {
    String origin;
    String username;
    String password;
};

// The browsers whose profiles are where they usually are on this system, Flatpak and Snap installations included.
WEBVIEW_API Vector<ImportSource> find_import_sources();
// The same, for the home directory and the directories of a system a test lays out.
struct ImportSearchRoots {
    ByteString home;
    ByteString config;
    ByteString app_data;
    ByteString local_app_data;
};
WEBVIEW_API Vector<ImportSource> find_import_sources(ImportSearchRoots const&);

// The bookmarks, as items of the bookmark store: folders with "children", bookmarks with "url", each with "title".
WEBVIEW_API ErrorOr<JsonArray> read_imported_bookmarks(ImportSource const&);
// The pages visited, most recent first.
WEBVIEW_API ErrorOr<Vector<ImportedVisit>> read_imported_history(ImportSource const&, size_t limit);

// The passwords a Chromium-based browser saved, read from its database and decrypted with its key: from the system
// keyring on Linux, sealed with DPAPI on Windows. Passwords it sealed in a way only it can open are counted, not read.
struct ImportedLogins {
    Vector<ImportedLogin> logins;
    size_t unreadable { 0 };
};
WEBVIEW_API ErrorOr<ImportedLogins> read_imported_logins(ImportSource const&);
// What decrypting one saved password of a Chromium-based browser takes, apart for tests: the password value as it is
// stored and the keys there may be for it.
struct ChromiumPasswordKeys {
    Optional<ByteBuffer> keyring_key;
    Optional<ByteBuffer> windows_key;
};
WEBVIEW_API Optional<String> decrypt_chromium_password(ReadonlyBytes value, ChromiumPasswordKeys const&);
WEBVIEW_API ByteBuffer chromium_password_key(ReadonlyBytes secret);

// Saved passwords from the export every browser offers, a CSV file with the columns url (or origin), username and
// password, as Firefox, Chrome, Brave, Opera and Edge write it.
WEBVIEW_API ErrorOr<Vector<ImportedLogin>> parse_password_csv(StringView);

}
