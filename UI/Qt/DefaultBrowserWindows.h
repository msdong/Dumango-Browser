/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <LibWebView/DefaultBrowser.h>

namespace Ladybird {

// Windows lets no program make itself the default browser. The installer registers the browser for web links and pages,
// and the user picks it in the system's settings, which the browser opens on its own page. The status is read again
// when the user comes back to the browser.
class DefaultBrowserWindows final : public WebView::DefaultBrowser {
public:
    virtual void refresh() override;
    virtual void make_default(Function<void(WebView::MakeDefaultBrowserResult const&)> on_complete) override;
};

}
