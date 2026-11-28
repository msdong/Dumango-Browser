/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <LibWebView/SystemKeystore.h>

// No keystore is used on this platform yet, so secrets stay in files only the user can read.
namespace WebView::SystemKeystore {

bool is_available()
{
    return false;
}

ErrorOr<Optional<ByteBuffer>> load_secret(StringView, StringView)
{
    return Error::from_string_literal("No system keystore on this platform");
}

ErrorOr<void> store_secret(StringView, StringView, StringView, ReadonlyBytes)
{
    return Error::from_string_literal("No system keystore on this platform");
}

ErrorOr<void> remove_secret(StringView, StringView)
{
    return {};
}

ErrorOr<Optional<ByteBuffer>> load_application_secret(StringView)
{
    return Error::from_string_literal("No secrets of other applications on this platform");
}

}
