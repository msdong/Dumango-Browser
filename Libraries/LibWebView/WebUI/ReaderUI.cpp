/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/JsonObject.h>
#include <LibWebView/ViewImplementation.h>
#include <LibWebView/WebContentClient.h>
#include <LibWebView/WebContentPage.h>
#include <LibWebView/WebUI/ReaderUI.h>

namespace WebView {

void ReaderUI::register_interfaces()
{
    register_interface("loadReaderArticle"sv, [this](auto const&) {
        load_reader_article();
    });
    register_interface("closeReaderView"sv, [this](auto const&) {
        if (auto* view = this->view(); view && view->is_showing_reader_view())
            view->toggle_reader_view();
    });
}

ViewImplementation* ReaderUI::view() const
{
    if (!has_client())
        return nullptr;

    auto* page = client().page(page_id());
    if (!page || !page->displays_tab())
        return nullptr;
    return &page->view();
}

void ReaderUI::load_reader_article()
{
    auto* view = this->view();
    if (!view || !view->reader_view_content().has_value()) {
        async_send_message("loadReaderArticle"sv, JsonValue {});
        return;
    }

    auto const& content = *view->reader_view_content();
    JsonObject object;
    object.set("url"sv, content.source_url.serialize());
    object.set("host"sv, MUST(String::from_utf8(content.source_url.serialized_host())));
    object.set("title"sv, content.article.title);
    object.set("byline"sv, content.article.byline.has_value() ? JsonValue { *content.article.byline } : JsonValue {});
    object.set("siteName"sv, content.article.site_name.has_value() ? JsonValue { *content.article.site_name } : JsonValue {});
    // NB: The content was written anew from the article's text and a few kinds of elements, so it holds no script.
    object.set("content"sv, content.article.content_html);
    object.set("wordCount"sv, content.article.word_count);
    async_send_message("loadReaderArticle"sv, move(object));
}

}
