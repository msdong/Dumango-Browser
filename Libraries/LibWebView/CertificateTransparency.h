/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/ByteString.h>
#include <AK/Error.h>
#include <AK/Optional.h>
#include <AK/Time.h>
#include <LibWebView/Forward.h>

// The list of Certificate Transparency logs that public certificates must appear in. The browser brings one along and
// fetches Chrome's current list from Google once a day, checks Google's signature of it, and keeps the newest valid
// list in the profile. A list counts for 70 days after its date, as in Chrome.
namespace WebView::CertificateTransparency {

struct LogList {
    ByteString path;
    UnixDateTime date;
};

// The newest of the profile's and the bundled list, whether it is still current or not.
WEBVIEW_API Optional<LogList> newest_log_list(StringView profile_data_directory);
WEBVIEW_API bool is_current(LogList const&);

// The directory in the profile that holds the fetched list, which the network service may read.
WEBVIEW_API ByteString directory_in_profile(StringView profile_data_directory);

// Checks Google's signature of a log list and turns it into the configuration OpenSSL reads, with its date.
WEBVIEW_API ErrorOr<ByteString> verify_and_convert(ReadonlyBytes json, ReadonlyBytes signature);

// Fetches the current list unless the profile has one from the last day or force says so, and calls back when done.
enum class Force : bool {
    No,
    Yes,
};
struct UpdateResult {
    enum class Kind : u8 {
        Updated,
        AlreadyCurrent,
        Skipped,
        Failed,
    };
    Kind kind { Kind::Skipped };
    // Why fetching the list failed, in words for the user.
    StringView reason;
};
WEBVIEW_API void update(StringView profile_data_directory, Force, Function<void(UpdateResult)> on_done);

}
