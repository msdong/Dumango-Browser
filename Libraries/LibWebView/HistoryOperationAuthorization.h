/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <LibWebCommon/HTML/HistoryOperation.h>
#include <LibWebView/Forward.h>

namespace WebView {

// Whether the page may ask for the history operation. The pages showing parts of one tab share its session history, and
// can belong to different sites, so a page may only change the history of the navigables that are its own to change.
[[nodiscard]] WEBVIEW_API bool may_request_history_operation(WebContentPage const&, Web::HistoryOperationParameters const&);

}
