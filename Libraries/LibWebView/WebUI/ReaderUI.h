/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <LibWebView/WebUI.h>

namespace WebView {

// about:reader shows the article the tab's view took from the page before it.
class ReaderUI final : public WebUI {
    WEB_UI(ReaderUI);

private:
    virtual void register_interfaces() override;

    ViewImplementation* view() const;

    void load_reader_article();
};

}
