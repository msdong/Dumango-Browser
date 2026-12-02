/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/CharacterTypes.h>
#include <AK/HashTable.h>
#include <AK/JsonArray.h>
#include <AK/JsonObject.h>
#include <AK/StringBuilder.h>
#include <LibWeb/CSS/CSSStyleProperties.h>
#include <LibWeb/DOM/Document.h>
#include <LibWeb/DOM/Element.h>
#include <LibWeb/DOM/NodeList.h>
#include <LibWeb/HTML/LocalNavigable.h>
#include <LibWeb/HTML/NavigableContainer.h>
#include <LibWeb/HTML/Window.h>
#include <LibWeb/Loader/ElementBlocking.h>

namespace Web {

// Selectors for hiding an element with a cosmetic rule. Ids and classes that look generated, such as those with long runs
// of digits, change from one visit to the next, so they are left out.
static bool looks_generated(StringView token)
{
    if (token.length() > 40)
        return true;
    size_t digits = 0;
    for (auto character : token) {
        digits = is_ascii_digit(character) ? digits + 1 : 0;
        if (digits >= 4)
            return true;
    }
    return false;
}

static bool is_plain_css_identifier(StringView token)
{
    if (token.is_empty() || is_ascii_digit(token[0]) || (token[0] == '-' && (token.length() < 2 || is_ascii_digit(token[1]))))
        return false;
    return all_of(token, [](char character) { return is_ascii_alphanumeric(character) || character == '-' || character == '_'; });
}

static String css_string_escaped(StringView text)
{
    StringBuilder builder;
    for (auto character : text) {
        if (character == '"' || character == '\\')
            builder.append('\\');
        if (character == '\n' || character == '\r')
            continue;
        builder.append(character);
    }
    return builder.to_string_without_validation();
}

static String simple_blocking_selector(DOM::Element const& element)
{
    auto tag = MUST(element.lowercased_local_name().view().to_utf8());

    if (auto const& id = element.id(); id.has_value()) {
        auto id_string = MUST(id->view().to_utf8());
        if (is_plain_css_identifier(id_string) && !looks_generated(id_string))
            return MUST(String::formatted("{}#{}", tag, id_string));
    }

    Vector<String> classes;
    for (auto const& class_name : element.class_names()) {
        auto class_string = MUST(class_name.view().to_utf8());
        if (!is_plain_css_identifier(class_string) || looks_generated(class_string))
            continue;
        classes.append(move(class_string));
        if (classes.size() == 3)
            break;
    }
    if (!classes.is_empty())
        return MUST(String::formatted("{}.{}", tag, MUST(String::join('.', classes))));

    // Embedded content is told apart by where it comes from, without the query, which often changes.
    for (auto attribute : { "src"_utf16_fly_string, "data"_utf16_fly_string }) {
        if (!tag.is_one_of("iframe"sv, "img"sv, "embed"sv, "object"sv, "video"sv))
            break;
        auto value = element.get_attribute(attribute);
        if (!value.has_value())
            continue;
        auto url = element.document().encoding_parse_url(value->utf16_view());
        if (!url.has_value() || !url->scheme().is_one_of("http"sv, "https"sv))
            continue;
        auto prefix = url->serialize(URL::ExcludeFragment::Yes);
        if (auto question_mark = prefix.find_byte_offset('?'); question_mark.has_value())
            prefix = MUST(prefix.substring_from_byte_offset(0, *question_mark));
        return MUST(String::formatted("{}[{}^=\"{}\"]", tag, MUST(attribute.view().to_utf8()), css_string_escaped(prefix)));
    }

    return {};
}

static String blocking_selector(DOM::Element const& element)
{
    if (auto selector = simple_blocking_selector(element); !selector.is_empty())
        return selector;

    // Without a name of its own, an element is found by its place under the nearest ancestor that has one.
    Vector<String> parts;
    GC::Ptr<DOM::Element const> current = element;
    for (size_t depth = 0; current && depth < 4; ++depth) {
        auto parent = current->parent_element();
        auto tag = MUST(current->lowercased_local_name().view().to_utf8());
        if (!parent) {
            parts.prepend(tag);
            break;
        }
        size_t index = 1;
        for (auto sibling = current->previous_element_sibling(); sibling; sibling = sibling->previous_element_sibling()) {
            if (sibling->lowercased_local_name() == current->lowercased_local_name())
                ++index;
        }
        parts.prepend(MUST(String::formatted("{}:nth-of-type({})", tag, index)));
        if (parent->lowercased_local_name() == "body"_utf16_fly_string) {
            parts.prepend("body"_string);
            break;
        }
        if (auto parent_selector = simple_blocking_selector(*parent); !parent_selector.is_empty()) {
            parts.prepend(parent_selector);
            break;
        }
        current = parent;
    }
    return MUST(String::join(" > "sv, parts));
}String element_blocking_candidates(DOM::Node& hit, DOM::Document& top_level_document)
{
    JsonArray candidates;
    GC::Ptr<DOM::Element> element = is<DOM::Element>(hit) ? &as<DOM::Element>(hit) : hit.parent_element();

    // Ads mostly sit in frames, often of about:blank, whose rules would not apply to the page. A hit inside a frame is
    // taken to the frame element in the page itself, which the rule then hides.
    while (element && &element->document() != &top_level_document) {
        auto navigable = element->document().navigable();
        element = navigable ? static_cast<DOM::Element*>(navigable->container().ptr()) : nullptr;
    }
    if (!element)
        return candidates.serialized();

    auto& document = top_level_document;
    auto const& url = document.url();
    if (!url.scheme().is_one_of("http"sv, "https"sv) || !url.host().has_value())
        return candidates.serialized();
    // NB: A rule for the site without "www." also covers its other subdomains, as the user expects of a site.
    auto host = url.serialized_host().to_byte_string();
    if (host.starts_with("www."sv))
        host = host.substring(4);

    auto add_candidate = [&](DOM::Element& candidate_element, String const& selector, bool background) {
        auto matches = document.query_selector_all(Utf16String::from_utf8(selector));
        if (matches.is_error())
            return;
        auto rect = candidate_element.get_bounding_client_rect();

        JsonObject candidate;
        candidate.set("node"sv, candidate_element.unique_id().value());
        candidate.set("host"sv, MUST(String::from_byte_string(host)));
        // NB: A background ad, such as a "skin" around the page, goes with its image only, not with the element.
        candidate.set("selector"sv, background ? MUST(String::formatted("{}:style(background-image: none !important)", selector)) : selector);
        candidate.set("background"sv, background);
        candidate.set("matches"sv, matches.value()->length());
        candidate.set("width"sv, rect.width().to_int());
        candidate.set("height"sv, rect.height().to_int());
        candidates.must_append(move(candidate));
    };
    auto has_background_image = [&](DOM::Element& candidate_element) {
        auto window = document.window();
        if (!window)
            return false;
        auto value = window->get_computed_style(candidate_element, {})->get_property_value("background-image"_utf16_fly_string);
        return value.contains("url("sv);
    };

    HashTable<String> seen;
    for (; element && candidates.size() < 8; element = element->parent_element()) {
        bool is_root = element->lowercased_local_name().is_one_of("html"_utf16_fly_string, "body"_utf16_fly_string);
        auto selector = is_root ? MUST(element->lowercased_local_name().view().to_utf8()) : blocking_selector(*element);
        if (selector.is_empty() || seen.set(selector) != HashSetResult::InsertedNewEntry)
            continue;
        // The page itself is never hidden, but an ad picture behind it can be taken away.
        if (has_background_image(*element))
            add_candidate(*element, selector, true);
        if (!is_root)
            add_candidate(*element, selector, false);
    }
    return candidates.serialized();
}

}
