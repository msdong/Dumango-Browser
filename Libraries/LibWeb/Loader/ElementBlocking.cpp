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

// An id such as "sp_message_container_1173394" changes its number from one visit to the next, but keeps its start.
static Optional<StringView> stable_id_prefix(StringView id)
{
    size_t digits = 0;
    for (size_t index = 0; index < id.length(); ++index) {
        digits = is_ascii_digit(id[index]) ? digits + 1 : 0;
        if (digits < 4)
            continue;
        auto prefix = id.substring_view(0, index + 1 - digits);
        if (prefix.length() < 5 || !(prefix.ends_with('_') || prefix.ends_with('-')) || !is_plain_css_identifier(prefix) || looks_generated(prefix))
            return {};
        return prefix;
    }
    return {};
}

static String simple_blocking_selector(DOM::Element const& element)
{
    auto tag = MUST(element.lowercased_local_name().view().to_utf8());

    if (auto const& id = element.id(); id.has_value()) {
        auto id_string = MUST(id->view().to_utf8());
        if (is_plain_css_identifier(id_string) && !looks_generated(id_string))
            return MUST(String::formatted("{}#{}", tag, id_string));
        if (auto prefix = stable_id_prefix(id_string); prefix.has_value())
            return MUST(String::formatted("{}[id^=\"{}\"]", tag, *prefix));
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

    auto window = document.window();
    auto computed_value = [&](DOM::Element& candidate_element, StringView property) -> String {
        if (!window)
            return {};
        return window->get_computed_style(candidate_element, {})->get_property_value(Utf16FlyString::from_utf8(property)).to_utf8();
    };
    auto viewport = document.viewport_rect();
    auto viewport_area = viewport.width().to_double() * viewport.height().to_double();

    // NB: A source is named for frames and pictures, so that the user can tell what they hide.
    auto source_host = [&](DOM::Element& candidate_element) -> Optional<String> {
        auto tag = candidate_element.lowercased_local_name();
        if (!tag.is_one_of("iframe"_utf16_fly_string, "img"_utf16_fly_string, "embed"_utf16_fly_string, "object"_utf16_fly_string, "video"_utf16_fly_string))
            return {};
        auto value = candidate_element.get_attribute(tag == "object"_utf16_fly_string ? "data"_utf16_fly_string : "src"_utf16_fly_string);
        if (!value.has_value())
            return {};
        auto source = candidate_element.document().encoding_parse_url(value->utf16_view());
        if (!source.has_value() || !source->scheme().is_one_of("http"sv, "https"sv) || !source->host().has_value())
            return {};
        return MUST(String::from_utf8(source->serialized_host()));
    };

    enum class Kind {
        Element,
        Background,
        Overlay,
    };
    auto add_candidate = [&](DOM::Element& candidate_element, String const& selector, Kind kind) {
        auto matches = document.query_selector_all(Utf16String::from_utf8(selector));
        if (matches.is_error())
            return;
        auto rect = candidate_element.get_bounding_client_rect();

        // NB: An area much taller than the window, or a rule that hides a great many elements, is most likely the page
        //     itself or a large part of it, which the user does not mean to hide.
        if (kind == Kind::Element && (rect.height().to_double() > 3 * viewport.height().to_double() || matches.value()->length() > 50))
            return;

        JsonObject candidate;
        candidate.set("node"sv, candidate_element.unique_id().value());
        candidate.set("host"sv, MUST(String::from_byte_string(host)));
        // NB: A background ad, such as a "skin" around the page, goes with its image only, not with the element.
        candidate.set("selector"sv, kind == Kind::Background ? MUST(String::formatted("{}:style(background-image: none !important)", selector)) : selector);
        candidate.set("background"sv, kind == Kind::Background);
        auto tag = candidate_element.lowercased_local_name();
        StringView kind_name = "element"sv;
        if (kind == Kind::Background)
            kind_name = "background"sv;
        else if (kind == Kind::Overlay)
            kind_name = "overlay"sv;
        else if (tag.is_one_of("iframe"_utf16_fly_string, "embed"_utf16_fly_string, "object"_utf16_fly_string))
            kind_name = "frame"sv;
        else if (tag == "img"_utf16_fly_string)
            kind_name = "image"sv;
        else if (tag == "video"_utf16_fly_string)
            kind_name = "video"sv;
        candidate.set("kind"sv, kind_name);
        if (auto source = source_host(candidate_element); source.has_value())
            candidate.set("source"sv, source.release_value());
        candidate.set("matches"sv, matches.value()->length());
        candidate.set("width"sv, rect.width().to_int());
        candidate.set("height"sv, rect.height().to_int());

        // A page that shows a layer over itself, such as a cookie notice, mostly stops scrolling meanwhile. Once the
        // layer is hidden, the page would stay stuck, so rules that let it scroll again go with the layer's.
        if (kind == Kind::Overlay) {
            JsonArray unlock;
            for (auto* root : { static_cast<DOM::Element*>(document.document_element()), static_cast<DOM::Element*>(document.body()) }) {
                if (!root)
                    continue;
                // NB: Pages stop scrolling with overflow, and some also fix the body in place.
                Vector<StringView> declarations;
                if (computed_value(*root, "overflow-y"sv).is_one_of("hidden"sv, "clip"sv))
                    declarations.append("overflow: auto !important"sv);
                if (computed_value(*root, "position"sv) == "fixed"sv)
                    declarations.append("position: static !important"sv);
                if (!declarations.is_empty())
                    unlock.must_append(MUST(String::formatted("{}:style({})", MUST(root->lowercased_local_name().view().to_utf8()), MUST(String::join("; "sv, declarations)))));
            }
            if (!unlock.is_empty())
                candidate.set("unlockScroll"sv, move(unlock));
        }
        candidates.must_append(move(candidate));
    };
    auto has_background_image = [&](DOM::Element& candidate_element) {
        return computed_value(candidate_element, "background-image"sv).contains("url("sv);
    };

    HashTable<String> seen;

    // The outermost layer fixed over a large part of the window, such as a cookie notice or a newsletter box, comes
    // first: hiding only a frame or a box inside it would leave an invisible layer over the page that takes its clicks.
    GC::Ptr<DOM::Element> overlay;
    for (auto ancestor = element; ancestor; ancestor = ancestor->parent_element()) {
        if (ancestor->lowercased_local_name().is_one_of("html"_utf16_fly_string, "body"_utf16_fly_string))
            break;
        if (computed_value(*ancestor, "position"sv) != "fixed"sv)
            continue;
        auto rect = ancestor->get_bounding_client_rect();
        if (viewport_area > 0 && rect.width().to_double() * rect.height().to_double() >= 0.4 * viewport_area)
            overlay = ancestor;
    }
    if (overlay) {
        auto selector = blocking_selector(*overlay);
        if (!selector.is_empty() && seen.set(selector) == HashSetResult::InsertedNewEntry)
            add_candidate(*overlay, selector, Kind::Overlay);
    }

    for (; element && candidates.size() < 8; element = element->parent_element()) {
        bool is_root = element->lowercased_local_name().is_one_of("html"_utf16_fly_string, "body"_utf16_fly_string);
        auto selector = is_root ? MUST(element->lowercased_local_name().view().to_utf8()) : blocking_selector(*element);
        if (selector.is_empty() || seen.set(selector) != HashSetResult::InsertedNewEntry)
            continue;
        // The page itself is never hidden, but an ad picture behind it can be taken away.
        if (has_background_image(*element))
            add_candidate(*element, selector, Kind::Background);
        if (!is_root)
            add_candidate(*element, selector, Kind::Element);
    }
    return candidates.serialized();
}

}
