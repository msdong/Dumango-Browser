/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/ByteBuffer.h>
#include <AK/Error.h>
#include <AK/StringView.h>
#include <AK/Vector.h>
#include <LibWebView/BrowserImport.h>
#include <LibWebView/Forward.h>

namespace WebView {

// A file of saved passwords to keep as a backup or to take to another device, encrypted with a password of its own:
// AES-256-GCM with a key Argon2id derives from that password, as the master password's. Nothing in it is readable
// without the password, not even which sites it holds.
static constexpr size_t minimum_password_export_password_length = 12;

WEBVIEW_API ErrorOr<ByteBuffer> encrypt_password_export(ReadonlySpan<ImportedLogin>, StringView password);

enum class PasswordExportError {
    NotAnExport,
    WrongPassword,
};
WEBVIEW_API ErrorOr<Vector<ImportedLogin>, PasswordExportError> decrypt_password_export(ReadonlyBytes file, StringView password);

}
