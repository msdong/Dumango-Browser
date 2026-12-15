/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/Error.h>
#include <AK/StringView.h>
#include <AK/Time.h>
#include <LibWebView/Forward.h>

// https://github.com/mozilla-services/autograph/blob/main/signer/contentsignaturepki/README.md
// Mozilla signs the collections of Remote Settings with ECDSA P-384 keys whose certificates chain up to its own root.
namespace WebView::ContentSignature {

// The host name the certificate of the signer of the revocation collections is for.
static constexpr auto revocation_signer = "onecrl.content-signature.mozilla.org"sv;

// Checks a signature (URL-safe base64 of r and s) over the payload against the certificate chain in PEM: the chain
// must lead to Mozilla's pinned root, be valid at the time, and its first certificate must be for code signing on the
// host.
WEBVIEW_API ErrorOr<void> verify(ReadonlyBytes payload, StringView signature, ReadonlyBytes chain_pem, StringView host, UnixDateTime at = UnixDateTime::now());

}
