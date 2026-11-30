/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/ByteBuffer.h>
#include <AK/Error.h>
#include <LibWebView/Forward.h>

namespace WebView {

// The keys of one push subscription: the P-256 key pair whose public key the website encrypts its messages to, and
// the secret that authenticates them, as RFC 8291 describes.
struct WEBVIEW_API WebPushKeys {
    ByteBuffer private_key;
    ByteBuffer public_key;
    ByteBuffer auth_secret;

    static ErrorOr<WebPushKeys> generate();
};

// https://www.rfc-editor.org/rfc/rfc8291
// Decrypts a push message in the "aes128gcm" content encoding of RFC 8188, which is all Web Push sends today.
WEBVIEW_API ErrorOr<ByteBuffer> decrypt_web_push_message(ReadonlyBytes body, WebPushKeys const&);

}
