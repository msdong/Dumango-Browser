/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/ByteBuffer.h>
#include <AK/Error.h>
#include <AK/Optional.h>
#include <AK/String.h>
#include <LibWebView/Export.h>

namespace WebView {

// https://chromium.googlesource.com/chromium/src/+/main/components/crx_file/id_util.cc: an extension's id is the first
// 16 bytes of a SHA-256 hash, each half byte written as a letter from a to p.
WEBVIEW_API String chrome_extension_id_from_hash_prefix(ReadonlyBytes first_16_bytes);
// The id of the extension with a public key (DER SubjectPublicKeyInfo), as Chrome makes it.
WEBVIEW_API String chrome_extension_id_from_key(ReadonlyBytes subject_public_key_info);
// The id of an extension loaded from a folder without a key, as Chrome makes it from the folder's path.
WEBVIEW_API String chrome_extension_id_from_path(StringView absolute_path);
// The id of the key in a manifest, which is the base64 of the public key, or nothing if it is none.
WEBVIEW_API Optional<String> chrome_extension_id_from_manifest_key(StringView base64_key);

// https://chromium.googlesource.com/chromium/src/+/main/components/crx_file/crx_verifier.cc: whether a file is a CRX3
// file, and if so, the id its signatures prove. Every signature in the header must be valid, and one of them must be by
// the key the id belongs to; otherwise the file is refused. Files that are no CRX3 file have no proven id.
struct CrxVerification {
    bool is_crx3 { false };
    Optional<String> id;
    // Whether the Chrome Web Store signed the file too, which only files it serves are.
    bool from_web_store { false };
};
WEBVIEW_API ErrorOr<CrxVerification> verify_crx3(ReadonlyBytes file);

}
