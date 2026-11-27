/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <LibWebView/WebUI.h>

namespace WebView {

// about:phishing warns of a page that the protection from phishing and malware blocked, in its place.
class SafeBrowsingUI final : public WebUI {
    WEB_UI(SafeBrowsingUI);

private:
    virtual void register_interfaces() override;

    ViewImplementation* view() const;

    void load_safe_browsing_warning();
    void answer_safe_browsing_warning(JsonValue const&, bool open_anyway);
};

}
