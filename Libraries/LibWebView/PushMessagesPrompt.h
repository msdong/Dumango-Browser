/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/Function.h>
#include <LibURL/Origin.h>
#include <LibWebView/Forward.h>

namespace WebView {

// A site the user lets notify asks for a push subscription while push messages are switched off in the settings: the
// browser asks the user, once a session for each site, whether to switch them on, rather than failing the site with
// no word. The callback learns whether push messages are now on.
WEBVIEW_API void ask_to_enable_push_messages(ViewImplementation&, URL::Origin const&, Function<void(bool)>);

}
