/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <LibWebView/WebUI.h>

namespace WebView {

// Only about:https-only can answer the warning: the UI process assigns it a WebUI process shared with no web page.
class HttpsOnlyUI final : public WebUI {
    WEB_UI(HttpsOnlyUI);

private:
    virtual void register_interfaces() override;

    ViewImplementation* view() const;

    void load_https_only_warning();
    void answer_https_only_warning(JsonValue const&, bool load_over_http);
};

}
