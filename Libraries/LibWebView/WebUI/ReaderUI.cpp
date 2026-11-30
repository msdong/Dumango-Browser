/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/JsonArray.h>
#include <AK/JsonObject.h>
#include <LibURL/Parser.h>
#include <LibWebView/Application.h>
#include <LibWebView/ReaderSanitizer.h>
#include <LibWebView/ReadingList.h>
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
    register_interface("loadSavedArticle"sv, [this](auto const& data) {
        load_saved_article(data);
    });
    register_interface("saveToReadingList"sv, [this](auto const&) {
        save_to_reading_list();
    });
    register_interface("removeFromReadingList"sv, [this](auto const& data) {
        remove_from_reading_list(data);
    });
    register_interface("setArticleRead"sv, [this](auto const& data) {
        set_article_read(data);
    });
    register_interface("loadReadingList"sv, [this](auto const&) {
        load_reading_list();
    });
}

static Optional<u64> article_id(JsonValue const& data)
{
    if (data.is_number())
        return data.get_u64();
    if (data.is_object())
        return data.as_object().get_u64("id"sv);
    return {};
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
    // A private window keeps nothing, so it offers no reading list.
    object.set("canSave"sv, view->is_private() == IsPrivate::No);
    if (auto saved = Application::reading_list().find_by_url(content.source_url.serialize()); saved.has_value())
        object.set("savedId"sv, saved->id);
    async_send_message("loadReaderArticle"sv, move(object));
}

void ReaderUI::load_saved_article(JsonValue const& data)
{
    auto id = article_id(data);
    Optional<ReadingListEntry const&> entry;
    if (id.has_value())
        entry = Application::reading_list().find(*id);
    if (!entry.has_value()) {
        async_send_message("loadReaderArticle"sv, JsonValue {});
        return;
    }

    auto article = Application::reading_list().serialize_entry(*entry, true);
    auto& object = article.as_object();
    auto url = URL::Parser::basic_parse(entry->url);
    object.set("host"sv, url.has_value() ? MUST(String::from_utf8(url->serialized_host())) : String {});
    object.set("savedId"sv, entry->id);
    object.set("canSave"sv, true);
    // NB: An article saved by an older version was kept as the website's process wrote it.
    if (auto content = object.get_string("content"sv); content.has_value())
        object.set("content"sv, sanitize_reader_html(*content));
    // NB: Opening a saved article marks it read, as the list shows which ones are still to read.
    Application::reading_list().set_read(entry->id, true);
    async_send_message("loadReaderArticle"sv, move(article));
}

void ReaderUI::save_to_reading_list()
{
    auto* view = this->view();
    if (!view || view->is_private() == IsPrivate::Yes || !view->reader_view_content().has_value())
        return;

    auto const& content = *view->reader_view_content();
    ReadingListEntry entry;
    entry.url = content.source_url.serialize();
    entry.title = content.article.title;
    entry.byline = content.article.byline;
    entry.site_name = content.article.site_name;
    entry.content_html = content.article.content_html;
    entry.word_count = content.article.word_count;
    entry.added_at = UnixDateTime::now();

    auto id = Application::reading_list().add(move(entry));
    async_send_message("savedToReadingList"sv, id);
}

void ReaderUI::remove_from_reading_list(JsonValue const& data)
{
    if (auto id = article_id(data); id.has_value())
        Application::reading_list().remove(*id);
    async_send_message("removedFromReadingList"sv, data);
    load_reading_list();
}

void ReaderUI::set_article_read(JsonValue const& data)
{
    if (!data.is_object())
        return;
    auto id = article_id(data);
    auto read = data.as_object().get_bool("read"sv);
    if (id.has_value() && read.has_value())
        Application::reading_list().set_read(*id, *read);
    load_reading_list();
}

void ReaderUI::load_reading_list()
{
    JsonArray entries;
    for (auto const& entry : Application::reading_list().entries())
        entries.must_append(Application::reading_list().serialize_entry(entry, false));
    async_send_message("readingList"sv, move(entries));
}

}
