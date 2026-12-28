/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/CharacterTypes.h>
#include <AK/HashMap.h>
#include <AK/QuickSort.h>
#include <AK/StringBuilder.h>
#include <LibURL/URL.h>
#include <LibWeb/ARIA/AttributeNames.h>
#include <LibWeb/DOM/Document.h>
#include <LibWeb/DOM/Element.h>
#include <LibWeb/DOM/Text.h>
#include <LibWeb/HTML/AttributeNames.h>
#include <LibWeb/HTML/HTMLElement.h>
#include <LibWeb/Page/ReaderView.h>

// The reader view finds a page's article much like Firefox's Readability does: Paragraphs score the blocks that hold
// them, the block with the highest score is the article, and blocks beside it that read like it come along. The article
// is then written out anew, keeping only its text and the elements that structure it.

namespace Web {

static constexpr size_t MINIMUM_ARTICLE_LENGTH = 500;
static constexpr size_t MINIMUM_PARAGRAPH_LENGTH = 25;
// A paragraph that counts towards a page being an article.
static constexpr size_t MINIMUM_READABLE_PARAGRAPH_LENGTH = 80;
static constexpr size_t MAXIMUM_CONTENT_LENGTH = 4 * MiB;

static bool contains_any(StringView haystack, ReadonlySpan<StringView> needles)
{
    for (auto needle : needles) {
        if (haystack.contains(needle, CaseSensitivity::CaseInsensitive))
            return true;
    }
    return false;
}

static String attribute(DOM::Element const& element, Utf16FlyString const& name)
{
    auto value = element.get_attribute(name);
    return value.has_value() ? value->to_utf8() : String {};
}

static String class_and_id(DOM::Element const& element)
{
    return MUST(String::formatted("{} {}", attribute(element, HTML::AttributeNames::class_), attribute(element, HTML::AttributeNames::id)));
}

// Whether a word of the element's class or id starts with one of the given words. Words are what the names are made
// of, split at anything but letters and digits, so "article-content" has "article" and "content", while "lazyload"
// does not have "ad".
static bool has_name_word(DOM::Element const& element, ReadonlySpan<StringView> prefixes, ReadonlySpan<StringView> exact_words = {})
{
    if (!element.has_attribute(HTML::AttributeNames::class_) && !element.has_attribute(HTML::AttributeNames::id))
        return false;
    auto names = class_and_id(element).to_ascii_lowercase();
    for (auto word : names.bytes_as_string_view().split_view_if([](char c) { return !is_ascii_alphanumeric(c); })) {
        for (auto prefix : prefixes) {
            if (word.starts_with(prefix))
                return true;
        }
        for (auto exact : exact_words) {
            if (word == exact)
                return true;
        }
    }
    return false;
}

static constexpr Array positive_name_words = { "article"sv, "content"sv, "post"sv, "entry"sv, "story"sv, "body"sv,
    "main"sv, "text"sv };

// Parts of a page that are not its article: navigation, comments, sharing buttons, advertising and the like.
static bool looks_like_page_furniture(DOM::Element const& element)
{
    static constexpr Array negative = { "comment"sv, "footer"sv, "sidebar"sv, "menu"sv, "nav"sv, "share"sv,
        "social"sv, "related"sv, "promo"sv, "sponsor"sv, "advert"sv, "cookie"sv, "consent"sv, "banner"sv,
        "newsletter"sv, "subscribe"sv, "popup"sv, "modal"sv, "breadcrumb"sv, "masthead"sv, "teaser"sv, "paywall"sv,
        "outbrain"sv, "taboola"sv, "disqus"sv, "pagination"sv, "pager"sv, "editsection"sv, "toolbar"sv, "noprint"sv };
    static constexpr Array negative_exact = { "ad"sv, "ads"sv, "adv"sv };

    // NB: The article itself is never left out, whatever its names say.
    if (element.lowercased_local_name().is_one_of("article"sv, "main"sv, "body"sv) || attribute(element, "role"_utf16_fly_string) == "main"sv)
        return false;
    // NB: "article-content" is the article, though "content" would match some furniture too.
    return has_name_word(element, negative, negative_exact) && !has_name_word(element, positive_name_words);
}

static bool is_hidden(DOM::Element const& element)
{
    if (element.has_attribute(HTML::AttributeNames::hidden))
        return true;
    if (element.has_attribute(ARIA::AttributeNames::aria_hidden) && attribute(element, ARIA::AttributeNames::aria_hidden) == "true"sv)
        return true;
    if (!element.has_attribute(HTML::AttributeNames::style))
        return false;
    auto style = attribute(element, HTML::AttributeNames::style);
    auto compact_style = MUST(style.replace(" "sv, ""sv, ReplaceMode::All));
    return compact_style.contains("display:none"sv, CaseSensitivity::CaseInsensitive)
        || compact_style.contains("visibility:hidden"sv, CaseSensitivity::CaseInsensitive);
}

// Elements that are never part of an article's text.
static bool is_excluded_element(DOM::Element const& element)
{
    return element.lowercased_local_name().is_one_of("script"sv, "style"sv, "noscript"sv, "template"sv, "iframe"sv,
        "object"sv, "embed"sv, "svg"sv, "canvas"sv, "form"sv, "button"sv, "input"sv, "select"sv, "textarea"sv,
        "nav"sv, "aside"sv, "footer"sv, "dialog"sv, "link"sv, "meta"sv, "head"sv, "title"sv);
}

static bool should_skip(DOM::Element const& element)
{
    return is_excluded_element(element) || is_hidden(element) || looks_like_page_furniture(element);
}

static void append_collapsed_text(StringBuilder& builder, StringView text)
{
    bool last_was_space = builder.is_empty() || builder.string_view().ends_with(' ');
    for (auto code_point : Utf8View { text }) {
        if (is_ascii_space(code_point) || code_point == 0xa0) {
            if (!last_was_space)
                builder.append(' ');
            last_was_space = true;
            continue;
        }
        builder.append_code_point(code_point);
        last_was_space = false;
    }
}

// The visible text of an element and how much of it is in links, which a list of links has most of.
struct TextMeasure {
    size_t length { 0 };
    size_t link_length { 0 };
    size_t commas { 0 };

    double link_density() const { return length == 0 ? 0 : static_cast<double>(link_length) / static_cast<double>(length); }
};

static void measure_text(DOM::Node const& node, TextMeasure& measure, bool in_link)
{
    if (auto const* text = as_if<DOM::Text>(node)) {
        // NB: Lengths are of the text as UTF-8, without the whitespace around it. Every page is measured after it
        //     loads, so this counts them without converting the text.
        size_t length = 0;
        size_t length_up_to_last_visible = 0;
        for (auto code_point : text->data().utf16_view()) {
            if (is_ascii_space(code_point)) {
                if (length > 0)
                    ++length;
                continue;
            }
            if (code_point == ',')
                ++measure.commas;
            length += code_point < 0x80 ? 1 : code_point < 0x800 ? 2 : code_point < 0x10000 ? 3 : 4;
            length_up_to_last_visible = length;
        }
        measure.length += length_up_to_last_visible;
        if (in_link)
            measure.link_length += length_up_to_last_visible;
        return;
    }
    auto const* element = as_if<DOM::Element>(node);
    if (element && (is_excluded_element(*element) || is_hidden(*element)))
        return;
    auto is_link = in_link || (element && element->lowercased_local_name() == "a"sv);
    for (auto const* child = node.first_child(); child; child = child->next_sibling())
        measure_text(*child, measure, is_link);
}

static TextMeasure measure(DOM::Node const& node)
{
    TextMeasure result;
    measure_text(node, result, false);
    return result;
}

static double class_weight(DOM::Element const& element)
{
    double weight = 1.0;
    if (has_name_word(element, positive_name_words))
        weight *= 1.25;
    if (looks_like_page_furniture(element))
        weight *= 0.25;
    if (element.lowercased_local_name().is_one_of("article"sv, "main"sv))
        weight *= 1.5;
    return weight;
}

static bool has_skipped_ancestor(DOM::Element const& element)
{
    for (auto const* ancestor = element.parent_element().ptr(); ancestor; ancestor = ancestor->parent_element().ptr()) {
        if (should_skip(*ancestor))
            return true;
    }
    return false;
}

// Measures elements whose subtrees contain each other, as the scored blocks of a page do, going through each of them
// once.
class SubtreeMeasures {
public:
    explicit SubtreeMeasures(HashMap<DOM::Element*, double> const& wanted)
        : m_wanted(wanted)
    {
    }

    // The measure of the node as if it was measured on its own, apart from whether a link holds it.
    TextMeasure const& measure_of(DOM::Element& element)
    {
        if (!m_measures.contains(&element))
            (void)measure_node(element);
        return m_measures.find(&element)->value;
    }

private:
    TextMeasure measure_node(DOM::Node& node)
    {
        TextMeasure result;
        auto* element = as_if<DOM::Element>(node);
        if (!element) {
            measure_text(node, result, false);
            return result;
        }
        if (auto known = m_measures.find(element); known != m_measures.end())
            return known->value;
        if (!is_excluded_element(*element) && !is_hidden(*element)) {
            for (auto* child = node.first_child(); child; child = child->next_sibling()) {
                auto part = measure_node(*child);
                result.length += part.length;
                result.link_length += part.link_length;
                result.commas += part.commas;
            }
            if (element->lowercased_local_name() == "a"sv)
                result.link_length = result.length;
        }
        if (m_wanted.contains(element))
            m_measures.set(element, result);
        return result;
    }

    HashMap<DOM::Element*, double> const& m_wanted;
    HashMap<DOM::Element*, TextMeasure> m_measures;
};

// Scores the blocks of the page by the paragraphs in them, and returns the one with the highest score.
static DOM::Element* find_article_root(DOM::Document& document, HashMap<DOM::Element*, double>& scores)
{
    auto* body = document.body();
    if (!body)
        return nullptr;

    body->for_each_in_inclusive_subtree_of_type<DOM::Element>([&](DOM::Element& element) {
        if (should_skip(element))
            return TraversalDecision::SkipChildrenAndContinue;
        if (!element.lowercased_local_name().is_one_of("p"sv, "pre"sv, "blockquote"sv, "li"sv, "td"sv))
            return TraversalDecision::Continue;

        auto text = measure(element);
        if (text.length < MINIMUM_PARAGRAPH_LENGTH || text.link_density() > 0.5)
            return TraversalDecision::Continue;

        auto score = 1.0 + static_cast<double>(text.commas) + min(static_cast<double>(text.length) / 100.0, 3.0);
        // NB: A list item or table cell is less likely to be a paragraph of the article than a <p> is.
        if (element.lowercased_local_name().is_one_of("li"sv, "td"sv))
            score *= 0.5;

        auto* parent = element.parent_element().ptr();
        if (parent && parent != body)
            scores.ensure(parent, [] { return 0.0; }) += score;
        auto* grandparent = parent ? parent->parent_element().ptr() : nullptr;
        if (grandparent && grandparent != body)
            scores.ensure(grandparent, [] { return 0.0; }) += score / 2;
        return TraversalDecision::Continue;
    });

    DOM::Element* best = nullptr;
    double best_score = 0;
    SubtreeMeasures measures { scores };
    for (auto& [element, score] : scores) {
        auto weighted = score * class_weight(*element) * (1.0 - measures.measure_of(*element).link_density());
        score = weighted;
        if (weighted > best_score) {
            best = element;
            best_score = weighted;
        }
    }
    return best;
}

static String plain_text_of(DOM::Element const& element)
{
    StringBuilder builder;
    element.for_each_in_subtree_of_type<DOM::Text>([&](DOM::Text const& text) {
        append_collapsed_text(builder, text.data().to_utf8());
        return TraversalDecision::Continue;
    });
    return MUST(String::from_utf8(builder.string_view().trim_whitespace()));
}

class ArticleWriter {
public:
    ArticleWriter(DOM::Document& document, String title)
        : m_document(document)
        , m_title(move(title))
    {
    }

    // Inside a paragraph, a heading or a list item, every element only adds to the text. Outside one, a run of text
    // and inline elements between blocks is one paragraph, rather than a paragraph for each <span> or loose line, which
    // broke sentences apart.
    void write_children(DOM::Node const& node, bool preformatted = false)
    {
        if (preformatted || m_phrasing_depth > 0) {
            for (auto const* child = node.first_child(); child; child = child->next_sibling())
                write(*child, preformatted);
            return;
        }

        Vector<DOM::Node const*> run;
        auto flush_run = [&] {
            if (!run_has_text(run)) {
                run.clear();
                return;
            }
            m_builder.append("<p>"sv);
            ++m_phrasing_depth;
            for (auto const* node_in_run : run)
                write(*node_in_run);
            --m_phrasing_depth;
            m_builder.append("</p>"sv);
            run.clear();
        };
        for (auto const* child = node.first_child(); child; child = child->next_sibling()) {
            if (is_inline_content(*child)) {
                run.append(child);
                continue;
            }
            flush_run();
            write(*child);
        }
        flush_run();
    }

    void write(DOM::Node const& node, bool preformatted = false)
    {
        if (m_builder.length() > MAXIMUM_CONTENT_LENGTH)
            return;

        if (auto const* text = as_if<DOM::Text>(node)) {
            auto string = text->data().to_utf8();
            if (preformatted) {
                m_builder.append(escape_html_entities(string));
            } else {
                // NB: The space between this text and the one before it counts once, as the words would run together
                //     without it. Space at the start of a block, or after a line break, would show as an indent.
                StringBuilder collapsed;
                auto starts_with_space = !string.is_empty() && (is_ascii_space(string.bytes()[0]) || string.bytes_as_string_view().starts_with("\u00a0"sv));
                if (starts_with_space && !is_at_line_start() && !m_builder.string_view().ends_with(' '))
                    collapsed.append(' ');
                append_collapsed_text(collapsed, string);
                m_builder.append(escape_html_entities(collapsed.string_view()));
            }
            return;
        }

        auto const* element = as_if<DOM::Element>(node);
        if (!element || should_skip(*element))
            return;

        auto name = element->lowercased_local_name().to_utf16_string().to_utf8();

        // NB: The reader view shows the article's title above it, so the heading that is the title is not repeated.
        if (name == "h1"sv && plain_text_of(*element) == m_title)
            return;

        // A heading of the article. Its first level is the reader view's title, so headings start at the second.
        if (name.is_one_of("h1"sv, "h2"sv, "h3"sv, "h4"sv, "h5"sv, "h6"sv)) {
            auto level = clamp(name.bytes_as_string_view()[1] - '0' + (name == "h1"sv ? 1 : 0), 2, 6);
            write_wrapped(*element, MUST(String::formatted("h{}", level)));
            return;
        }

        // NB: A block inside a paragraph, which the page's markup can have though HTML has none, only adds its text.
        if (m_phrasing_depth > 0 && name.is_one_of("p"sv, "ul"sv, "ol"sv, "blockquote"sv, "figure"sv, "table"sv, "dl"sv)) {
            write_children(*element, preformatted);
            return;
        }

        // NB: A figure whose picture is gone would leave its caption alone.
        if (name == "figure"sv && !has_image(*element))
            return;

        if (name.is_one_of("p"sv, "ul"sv, "ol"sv, "li"sv, "blockquote"sv, "figure"sv, "figcaption"sv, "em"sv,
                "strong"sv, "sub"sv, "sup"sv, "code"sv, "dl"sv, "dt"sv, "dd"sv, "table"sv, "thead"sv, "tbody"sv, "tr"sv,
                "td"sv, "th"sv, "caption"sv, "mark"sv, "q"sv, "cite"sv, "small"sv, "s"sv, "del"sv, "ins"sv, "abbr"sv)) {
            // NB: A list of links inside the article, such as "read more" lists, is left out.
            if (name.is_one_of("ul"sv, "ol"sv) && measure(*element).link_density() > 0.7)
                return;
            write_wrapped(*element, name);
            return;
        }
        if (name.is_one_of("b"sv)) {
            write_wrapped(*element, "strong"_string);
            return;
        }
        if (name.is_one_of("i"sv)) {
            write_wrapped(*element, "em"_string);
            return;
        }
        if (name == "pre"sv) {
            m_builder.append("<pre>"sv);
            write_children(*element, true);
            m_builder.append("</pre>"sv);
            return;
        }
        // NB: Pages break lines to lay text out, often several times in a row; one break at most is kept, and none at the
        //     start of a block.
        if (name.is_one_of("br"sv)) {
            if (!is_at_line_start())
                m_builder.append("<br>"sv);
            return;
        }
        if (name.is_one_of("hr"sv)) {
            m_builder.append("<hr>"sv);
            return;
        }
        if (name == "a"sv) {
            write_link(*element, preformatted);
            return;
        }
        if (name.is_one_of("img"sv)) {
            write_image(*element);
            return;
        }
        if (name == "picture"sv) {
            // NB: The <img> in it names the picture, and its alternative text describes it.
            write_children(*element, preformatted);
            return;
        }

        // Any other element only groups its contents, whose text runs become paragraphs.
        write_children(*element, preformatted);
    }

    // The article without the empty blocks and the line breaks that end blocks, which the page's markup leaves.
    String take_html()
    {
        auto html = m_builder.to_byte_string();
        bool changed = true;
        while (changed) {
            changed = false;
            for (auto const& replacement : Array { Array { "<br></p>"sv, "</p>"sv }, Array { "<br></li>"sv, "</li>"sv }, Array { "<br></h2>"sv, "</h2>"sv },
                     Array { "<br></h3>"sv, "</h3>"sv }, Array { "<br></blockquote>"sv, "</blockquote>"sv }, Array { "<br><br>"sv, "<br>"sv },
                     Array { "<p></p>"sv, ""sv }, Array { "<p> </p>"sv, ""sv }, Array { "<li></li>"sv, ""sv }, Array { "<strong></strong>"sv, ""sv },
                     Array { "<em></em>"sv, ""sv }, Array { "<ul></ul>"sv, ""sv }, Array { "<ol></ol>"sv, ""sv }, Array { "<h2></h2>"sv, ""sv },
                     Array { "<h3></h3>"sv, ""sv }, Array { "<figure></figure>"sv, ""sv } }) {
                if (html.contains(replacement[0])) {
                    html = html.replace(replacement[0], replacement[1], ReplaceMode::All);
                    changed = true;
                }
            }
        }
        return MUST(String::from_byte_string(html));
    }

private:
    static constexpr Array block_tags { "<p>"sv, "<li>"sv, "<h2>"sv, "<h3>"sv, "<h4>"sv, "<h5>"sv, "<h6>"sv, "<blockquote>"sv,
        "<figcaption>"sv, "<td>"sv, "<th>"sv, "<dd>"sv, "<dt>"sv, "<br>"sv, "</p>"sv, "</li>"sv, "</h2>"sv, "</h3>"sv };

    bool is_at_line_start() const
    {
        auto view = m_builder.string_view();
        if (view.is_empty())
            return true;
        for (auto tag : block_tags) {
            if (view.ends_with(tag))
                return true;
        }
        return false;
    }

    // Text and the elements that sit in a line of text, which a run of them makes up a paragraph of.
    static bool is_inline_content(DOM::Node const& node)
    {
        if (is<DOM::Text>(node))
            return true;
        auto const* element = as_if<DOM::Element>(node);
        if (!element || should_skip(*element))
            return false;
        auto const& name = element->lowercased_local_name();
        if (is_block_name(name) || name.is_one_of("img"sv, "picture"sv, "figcaption"sv, "video"sv, "dt"sv, "dd"sv))
            return false;
        // NB: An element that groups blocks, such as a <span> some pages wrap paragraphs in, is not inline.
        return !has_block_descendant(*element);
    }

    static bool has_block_descendant(DOM::Element const& element)
    {
        bool found = false;
        element.for_each_in_subtree_of_type<DOM::Element>([&](DOM::Element const& descendant) {
            if (is_block_name(descendant.lowercased_local_name())) {
                found = true;
                return TraversalDecision::Break;
            }
            return TraversalDecision::Continue;
        });
        return found;
    }

    // NB: A picture in a link has no text, but is content all the same.
    static bool run_has_text(Vector<DOM::Node const*> const& run)
    {
        for (auto const* node : run) {
            if (measure(*node).length > 0 || has_image(*node))
                return true;
        }
        return false;
    }

    static bool has_image(DOM::Node const& node)
    {
        if (auto const* element = as_if<DOM::Element>(node); element && element->lowercased_local_name() == "img"sv)
            return true;
        bool found = false;
        node.for_each_in_subtree_of_type<DOM::Element>([&](DOM::Element const& descendant) {
            if (descendant.lowercased_local_name() == "img"sv) {
                found = true;
                return TraversalDecision::Break;
            }
            return TraversalDecision::Continue;
        });
        return found;
    }

    void write_wrapped(DOM::Element const& element, String const& tag)
    {
        auto is_phrasing = tag.is_one_of("p"sv, "li"sv, "h2"sv, "h3"sv, "h4"sv, "h5"sv, "h6"sv, "figcaption"sv, "td"sv, "th"sv,
            "caption"sv, "dt"sv, "dd"sv, "em"sv, "strong"sv, "sub"sv, "sup"sv, "code"sv, "mark"sv, "q"sv, "cite"sv, "small"sv,
            "s"sv, "del"sv, "ins"sv, "abbr"sv);
        // NB: A list item, cell or caption may hold blocks of its own, which it then keeps.
        if (tag.is_one_of("li"sv, "td"sv, "th"sv, "dd"sv) && has_block_descendant(element))
            is_phrasing = false;
        m_builder.appendff("<{}>", tag);
        if (is_phrasing)
            ++m_phrasing_depth;
        write_children(element);
        if (is_phrasing)
            --m_phrasing_depth;
        m_builder.appendff("</{}>", tag);
    }

    Optional<URL::URL> resolved_url(DOM::Element const& element, Utf16FlyString const& attribute_name)
    {
        auto value = element.get_attribute(attribute_name);
        if (!value.has_value() || value->is_empty())
            return {};
        return m_document.encoding_parse_url(value->utf16_view());
    }

    void write_link(DOM::Element const& element, bool preformatted)
    {
        auto url = resolved_url(element, HTML::AttributeNames::href);
        // NB: Only a link to another page is kept, not one that would run script or point into the original page.
        if (!url.has_value() || !url->scheme().is_one_of("http"sv, "https"sv, "mailto"sv)) {
            write_children(element, preformatted);
            return;
        }
        m_builder.appendff("<a href=\"{}\">", escape_html_entities(url->serialize()));
        write_children(element, preformatted);
        m_builder.append("</a>"sv);
    }

    void write_image(DOM::Element const& element)
    {
        // NB: Pages that load their pictures late keep the address in an attribute of their own until then.
        Optional<URL::URL> url;
        for (auto attribute_name : { "data-src"_utf16_fly_string, "data-original"_utf16_fly_string, "data-lazy-src"_utf16_fly_string, HTML::AttributeNames::src }) {
            auto candidate = resolved_url(element, attribute_name);
            if (candidate.has_value() && candidate->scheme().is_one_of("http"sv, "https"sv)) {
                url = move(candidate);
                break;
            }
        }
        if (!url.has_value())
            return;

        auto alt = attribute(element, HTML::AttributeNames::alt);
        m_builder.appendff("<img src=\"{}\" alt=\"{}\" loading=\"lazy\">", escape_html_entities(url->serialize()), escape_html_entities(alt));
    }

    static bool is_block_name(Utf16FlyString const& name)
    {
        return name.is_one_of("p"sv, "div"sv, "section"sv, "article"sv, "main"sv, "ul"sv, "ol"sv, "li"sv, "table"sv,
            "blockquote"sv, "pre"sv, "figure"sv, "h1"sv, "h2"sv, "h3"sv, "h4"sv, "h5"sv, "h6"sv, "dl"sv, "header"sv, "hr"sv);
    }

    DOM::Document& m_document;
    String m_title;
    StringBuilder m_builder;
    // How many paragraphs, headings and other blocks of text the writer is in.
    size_t m_phrasing_depth { 0 };
};

static Optional<String> meta_content(DOM::Document& document, StringView attribute_name, StringView value)
{
    Optional<String> result;
    auto name = Utf16FlyString::from_utf8(attribute_name);
    document.for_each_in_subtree_of_type<DOM::Element>([&](DOM::Element const& element) {
        if (element.lowercased_local_name() != "meta"sv)
            return TraversalDecision::Continue;
        if (!attribute(element, name).equals_ignoring_ascii_case(value))
            return TraversalDecision::Continue;
        auto content_attribute = attribute(element, HTML::AttributeNames::content);
        auto content = content_attribute.bytes_as_string_view().trim_whitespace();
        if (content.is_empty())
            return TraversalDecision::Continue;
        result = MUST(String::from_utf8(content));
        return TraversalDecision::Break;
    });
    return result;
}

static size_t count_words(StringView text)
{
    size_t words = 0;
    bool in_word = false;
    for (auto code_point : Utf8View { text }) {
        if (is_ascii_space(code_point) || code_point == 0xa0 || (code_point >= 0x2000 && code_point <= 0x200a) || code_point == 0x3000) {
            in_word = false;
            continue;
        }
        if (!in_word)
            ++words;
        in_word = true;
    }
    return words;
}


// The blocks that make up the article: the block with the highest score, and blocks beside it that read like it, such
// as a lead paragraph kept apart from the rest.
static Vector<DOM::Element*> find_article_parts(DOM::Document& document)
{
    if (!document.is_html_document() || !document.body())
        return {};

    HashMap<DOM::Element*, double> scores;
    auto* root = find_article_root(document, scores);
    if (!root)
        return {};

    Vector<DOM::Element*> parts;
    auto root_score = scores.get(root).value_or(0);
    if (auto* parent = root->parent_element().ptr()) {
        for (auto* sibling = parent->first_child(); sibling; sibling = sibling->next_sibling()) {
            auto* element = as_if<DOM::Element>(*sibling);
            if (!element || should_skip(*element))
                continue;
            if (element == root) {
                parts.append(element);
                continue;
            }
            auto sibling_score = scores.get(element).value_or(0);
            auto text = measure(*element);
            // NB: A lead kept in a section of its own, as encyclopaedias do, reads like the article without scoring like it.
            auto reads_like_article = sibling_score >= max(10.0, root_score * 0.2)
                || (element->lowercased_local_name() == "p"sv && text.length > 80 && text.link_density() < 0.25)
                || (text.length > 200 && text.link_density() < 0.3);
            if (reads_like_article)
                parts.append(element);
        }
    }
    if (parts.is_empty())
        parts.append(root);

    // An article reads as paragraphs of text, not as lists of links or a few lines: it has enough text, little of it in
    // links, and at least a few paragraphs of some length.
    TextMeasure total;
    size_t paragraphs = 0;
    for (auto* part : parts) {
        auto part_measure = measure(*part);
        total.length += part_measure.length;
        total.link_length += part_measure.link_length;
        part->for_each_in_inclusive_subtree_of_type<DOM::Element>([&](DOM::Element const& element) {
            if (should_skip(element))
                return TraversalDecision::SkipChildrenAndContinue;
            if (!element.lowercased_local_name().is_one_of("p"sv, "pre"sv, "blockquote"sv))
                return TraversalDecision::Continue;
            auto paragraph = measure(element);
            if (paragraph.length >= MINIMUM_READABLE_PARAGRAPH_LENGTH && paragraph.link_density() < 0.3)
                ++paragraphs;
            return TraversalDecision::SkipChildrenAndContinue;
        });
    }
    if (total.length < MINIMUM_ARTICLE_LENGTH || total.link_density() > 0.4)
        return {};
    if (paragraphs < 3 && !(paragraphs >= 1 && total.length >= MINIMUM_ARTICLE_LENGTH * 3))
        return {};
    return parts;
}

bool is_probably_readerable(DOM::Document& document)
{
    return !find_article_parts(document).is_empty();
}

Optional<ReaderArticle> extract_reader_article(DOM::Document& document)
{
    auto parts = find_article_parts(document);
    if (parts.is_empty())
        return {};
    auto* root = parts.size() == 1 ? parts.first() : nullptr;
    for (auto* part : parts) {
        if (!root || measure(*part).length > measure(*root).length)
            root = part;
    }

    ReaderArticle article;

    // The article's own heading is its title, where it has one. Otherwise the title the page gives for sharing, and
    // then the document's, which often has the site's name added to it.
    Optional<String> heading;
    root->for_each_in_inclusive_subtree_of_type<DOM::Element>([&](DOM::Element const& element) {
        if (element.lowercased_local_name() != "h1"sv)
            return TraversalDecision::Continue;
        heading = plain_text_of(element);
        return TraversalDecision::Break;
    });
    if (!heading.has_value() || heading->is_empty()) {
        if (auto const* body = document.body()) {
            body->for_each_in_inclusive_subtree_of_type<DOM::Element>([&](DOM::Element const& element) {
                if (element.lowercased_local_name() != "h1"sv || has_skipped_ancestor(element))
                    return TraversalDecision::Continue;
                heading = plain_text_of(element);
                return TraversalDecision::Break;
            });
        }
    }
    if (heading.has_value() && !heading->is_empty())
        article.title = heading.release_value();
    else if (auto og_title = meta_content(document, "property"sv, "og:title"sv); og_title.has_value())
        article.title = og_title.release_value();
    else
    {
        auto document_title = document.title().to_utf8();
        article.title = MUST(String::from_utf8(document_title.bytes_as_string_view().trim_whitespace()));
    }

    article.byline = meta_content(document, "name"sv, "author"sv);
    if (!article.byline.has_value()) {
        if (auto const* body = document.body()) {
            body->for_each_in_inclusive_subtree_of_type<DOM::Element>([&](DOM::Element const& element) {
                auto is_author = attribute(element, HTML::AttributeNames::rel) == "author"sv
                    || contains_any(class_and_id(element), Array { "byline"sv, "author"sv });
                if (!is_author || has_skipped_ancestor(element))
                    return TraversalDecision::Continue;
                auto text = plain_text_of(element);
                if (text.is_empty() || text.bytes().size() > 100)
                    return TraversalDecision::Continue;
                article.byline = move(text);
                return TraversalDecision::Break;
            });
        }
    }
    article.site_name = meta_content(document, "property"sv, "og:site_name"sv);

    ArticleWriter writer { document, article.title };
    for (auto* part : parts)
        writer.write(*part);
    auto content_html = writer.take_html();

    size_t word_count = 0;
    for (auto* part : parts)
        word_count += count_words(plain_text_of(*part));
    article.word_count = static_cast<u32>(word_count);
    article.content_html = move(content_html);
    return article;
}

}
