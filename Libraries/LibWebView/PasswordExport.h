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

// A file in the format of Bitwarden's password-protected export, which Bitwarden and Vaultwarden import: Argon2id derives
// a key from the file's password, HKDF stretches it, and AES-256-CBC with HMAC-SHA256 seals the logins. Reading one
// takes the key derivations Bitwarden writes, Argon2id and PBKDF2-SHA256, within bounds that keep a hostile file from
// taking all memory or time.
WEBVIEW_API ErrorOr<ByteBuffer> encrypt_bitwarden_export(ReadonlySpan<ImportedLogin>, StringView password);
WEBVIEW_API bool is_bitwarden_export(ReadonlyBytes file);
WEBVIEW_API ErrorOr<Vector<ImportedLogin>, PasswordExportError> decrypt_bitwarden_export(ReadonlyBytes file, StringView password);

// The logins as CSV with the columns name, url, username and password, which Chrome, Firefox, KeePassXC and Bitwarden
// import. It is not encrypted: anyone who gets the file can read every password in it.
WEBVIEW_API ByteBuffer password_export_csv(ReadonlySpan<ImportedLogin>);

}
