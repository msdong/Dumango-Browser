/*
 * Copyright (c) 2023, Bastiaan van der Plaat <bastiaan.v.d.plaat@gmail.com>
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <LibURL/Forward.h>
#include <LibWeb/Forward.h>

namespace Web {

enum class MentionCertificateSetting : u8 {
    No,
    Yes,
};
// What went wrong, which picks the error page's heading, symbol, color and tips.
enum class ErrorPageKind : u8 {
    Generic,
    HostNotFound,
    DnsFilter,
    ConnectionFailed,
    Timeout,
    InsecureConnection,
    Blocked,
    PageNotFound,
    AccessDenied,
    ServerError,
};

// error_code is shown in the page's details, for an error that has a technical code worth naming, such as an HTTP status.
ErrorOr<String> load_error_page(URL::URL const&, StringView error_message, ErrorPageKind = ErrorPageKind::Generic, StringView error_code = {}, MentionCertificateSetting = MentionCertificateSetting::No);
ErrorOr<String> load_file_directory_page(URL::URL const&);

}
