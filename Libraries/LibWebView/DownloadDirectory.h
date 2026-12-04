/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/ByteString.h>
#include <AK/Error.h>
#include <AK/StringView.h>
#include <AK/Vector.h>
#include <LibWebView/Export.h>

namespace WebView {

// The folder the user picks for downloads, which only the browser's own folder dialog names: a page never sends one.
// A download never lands in a folder that starts or configures programs, such as the system's login items, the
// browser's own profile or the user's keys, as a file there could run without being opened.
class WEBVIEW_API DownloadDirectoryPolicy {
public:
    DownloadDirectoryPolicy() = default;
    explicit DownloadDirectoryPolicy(Vector<ByteString> protected_directories);

    // The folders of this user that the policy protects, together with the given ones of the profile.
    static DownloadDirectoryPolicy for_current_user(Vector<ByteString> profile_directories);

    // The folder as the system resolves it, if it exists, this user may write into it and it lies outside every
    // protected folder. The error says in German what is wrong with it.
    ErrorOr<ByteString> check(StringView directory) const;

    // The quick check before each download, which does not write into the folder.
    bool is_usable(StringView directory) const;

private:
    ErrorOr<ByteString> resolve(StringView directory) const;
    bool is_protected(StringView resolved_directory) const;

    Vector<ByteString> m_protected_directories;
};

// The folder as the user knows it from the system: with backslashes on Windows.
WEBVIEW_API ByteString download_directory_for_display(StringView directory);

}
