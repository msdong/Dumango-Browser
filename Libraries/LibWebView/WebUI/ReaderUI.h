/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <LibWebView/WebUI.h>

namespace WebView {

// about:reader shows the article the tab's view took from the page before it, or one saved to the reading list, which
// about:readinglist lists.
class ReaderUI final : public WebUI {
    WEB_UI(ReaderUI);

private:
    virtual void register_interfaces() override;

    ViewImplementation* view() const;

    void load_reader_article();
    void load_saved_article(JsonValue const&);
    void save_to_reading_list();
    void remove_from_reading_list(JsonValue const&);
    void set_article_read(JsonValue const&);
    void load_reading_list();
};

}
