/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <LibURL/URL.h>
#include <LibWeb/Export.h>

namespace Web {

// The address a top-level page is navigated to, without the query parameters that only exist to track the user across
// sites, such as utm_source or fbclid, and, for a known redirect link of a search engine or social network, the
// address it leads to instead. Other addresses come back as they are.
WEB_API URL::URL url_without_tracking(URL::URL const&);

// Whether the renderer protects the user from tracking beyond what the standards ask: links lose tracking parameters,
// and other sites get no more than a page's origin as the referrer. The browser turns this on for every renderer but
// those of tests, which check the standards' behavior.
WEB_API void set_tracking_protection_enabled(bool);
WEB_API bool tracking_protection_enabled();

}
