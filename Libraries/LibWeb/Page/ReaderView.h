/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/Optional.h>
#include <AK/String.h>
#include <LibWeb/Forward.h>

namespace Web {

// The article of a page, for the reader view: its text and pictures without the rest of the page around it.
struct ReaderArticle {
    String title;
    Optional<String> byline;
    Optional<String> site_name;
    // NB: Built anew from the article's text and a few kinds of elements, with no script, style or event handler of
    //     the page's, so that it may be shown as it is.
    String content_html;
    u32 word_count { 0 };
};

// Finds the main article of the document, or nothing where the page has no article long enough to read on its own.
WEB_API Optional<ReaderArticle> extract_reader_article(DOM::Document&);

// Whether extract_reader_article() would find an article, which is cheaper to tell than to extract it.
WEB_API bool is_probably_readerable(DOM::Document&);

}
