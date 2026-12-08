/*
 * Copyright (c) 2022, Andreas Kling <andreas@ladybird.org>
 * Copyright (c) 2023, Andrew Kaster <akaster@serenityos.org>
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/ByteString.h>
#include <AK/Error.h>
#include <AK/String.h>
#include <AK/Types.h>
#include <AK/Vector.h>
#include <LibIPC/File.h>
#include <LibURL/Forward.h>
#include <LibWebCommon/Forward.h>
#include <LibWebCommon/WebView/Utilities.h>
#include <LibWebView/Forward.h>
#include <LibWebView/LocalFileRoot.h>

namespace WebView {

WEBVIEW_API ErrorOr<Web::HTML::SelectedFile> create_selected_file(ByteString const&);

struct OpenedLocalFile {
    IPC::File file;
    ByteString canonical_path;
};

// Opens a local file a renderer asked for, read-only, if one of the roots covers it once its symbolic links are
// resolved. Anything but a regular file or a directory is refused, as Core::File::open_regular_file_or_directory()
// refuses it, and so is a file on devfs on macOS, or a process information or sysfs file on Linux.
WEBVIEW_API ErrorOr<OpenedLocalFile> open_local_file_for_renderer(ByteString const& path, ReadonlySpan<LocalFileRoot>);

// Opens a local file the user chose, wherever it is, as open_local_file_for_renderer() opens one under its roots.
WEBVIEW_API ErrorOr<OpenedLocalFile> open_local_file_the_user_chose(ByteString const& path);

WEBVIEW_API ErrorOr<JsonObject> read_json_file(ByteString const& path);

// Shown by the desktop for an inhibition of sleep, as "Playing audio on example.com". Any application can read it, so
// private pages leave their site out.
WEBVIEW_API ByteString sleep_inhibition_reason(StringView activity, URL::URL const&, IsPrivate);
WEBVIEW_API ErrorOr<void> write_json_file(ByteString const& path, JsonValue const& value);

// The libdbus the browser ships on Linux knows the system bus only by the path it was built under, which no user's
// system has. Unless the environment names the system bus already, this names the standard one, before anything
// connects to it: the location service (GeoClue), polkit and the system's other services are reached through it.
// It must run before the process starts any thread, as it changes the environment.
WEBVIEW_API void use_standard_system_bus_address();

}
