/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/ByteBuffer.h>
#include <AK/Error.h>
#include <AK/Optional.h>
#include <AK/StringView.h>
#include <LibWebView/Forward.h>

namespace WebView::SystemKeystore {

// The operating system's store for secrets of the user: the Secret Service on Linux (GNOME Keyring, KWallet, KeePassXC
// and others implement it) and the Data Protection API on Windows, which seals a secret to the user's login.
//
// A secret is named by what it is for and the profile it belongs to. Each call may wait for the user to unlock the
// keystore, as the system asks for that itself.
WEBVIEW_API bool is_available();
WEBVIEW_API ErrorOr<Optional<ByteBuffer>> load_secret(StringView name, StringView profile);
WEBVIEW_API ErrorOr<void> store_secret(StringView name, StringView profile, StringView label, ReadonlyBytes secret);
WEBVIEW_API ErrorOr<void> remove_secret(StringView name, StringView profile);

// The secret another application keeps under its name alone, such as the key Chrome and Brave encrypt their saved
// passwords with on Linux ("chrome", "brave"). Only the Secret Service has such secrets.
WEBVIEW_API ErrorOr<Optional<ByteBuffer>> load_application_secret(StringView application);

}
