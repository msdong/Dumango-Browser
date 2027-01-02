/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/HashMap.h>
#include <AK/JsonArray.h>
#include <AK/JsonObject.h>
#include <AK/JsonValue.h>
#include <AK/StringBuilder.h>
#include <AK/Utf16StringBuilder.h>
#include <LibCore/Resource.h>
#include <LibWeb/CSS/Parser/Parser.h>
#include <LibWeb/DOM/Document.h>
#include <AK/CharacterTypes.h>
#include <LibWeb/DOM/Element.h>
#include <LibWeb/DOM/NodeList.h>
#include <LibWeb/DOM/SelectorQuery.h>
#include <LibWeb/Loader/CookieBannerRules.h>

namespace Web {

CookieBannerRules& CookieBannerRules::the()
{
    static CookieBannerRules rules;
    return rules;
}

bool CookieBannerRules::load()
{
    if (m_loaded.has_value())
        return *m_loaded;
    m_loaded = false;

    auto engine = Core::Resource::load_from_uri("resource://ladybird/cookie-banners/engine.js"sv);
    auto rules = Core::Resource::load_from_uri("resource://ladybird/cookie-banners/rules.json"sv);
    if (engine.is_error() || rules.is_error()) {
        dbgln("Cookie banners: the rules are not installed");
        return false;
    }

    auto engine_source = String::from_utf8(StringView { engine.value()->data() });
    auto json = JsonValue::from_string(StringView { rules.value()->data() });
    if (engine_source.is_error() || json.is_error() || !json.value().is_object()) {
        dbgln("Cookie banners: the rules do not parse");
        return false;
    }
    m_engine = engine_source.release_value();

    auto cmps = json.value().as_object().get_array("cmps"sv);
    if (!cmps.has_value())
        return false;

    HashMap<String, size_t> selector_indices;
    for (auto const& cmp : cmps->values()) {
        if (!cmp.is_object())
            continue;
        auto const& object = cmp.as_object();
        auto name = object.get_string("name"sv);
        auto rule = object.get_object("rule"sv);
        auto detectors = object.get_array("detectors"sv);
        if (!name.has_value() || !rule.has_value() || !detectors.has_value())
            continue;

        Banner banner;
        for (auto const& detector_value : detectors->values()) {
            if (!detector_value.is_object())
                continue;
            Detector detector;
            if (auto selectors = detector_value.as_object().get_array("selectors"sv); selectors.has_value()) {
                for (auto const& selector : selectors->values()) {
                    if (!selector.is_string())
                        continue;
                    auto index = selector_indices.ensure(selector.as_string(), [&] {
                        m_selectors.append(selector.as_string());
                        return m_selectors.size() - 1;
                    });
                    detector.selectors.append(index);
                }
            }
            auto texts = detector_value.as_object().get_array("texts"sv);
            for (size_t i = 0; i < detector.selectors.size(); ++i) {
                Vector<Utf16String> alternatives;
                if (texts.has_value() && i < texts->size() && texts->at(i).is_array()) {
                    for (auto const& text : texts->at(i).as_array().values()) {
                        if (text.is_string())
                            alternatives.append(Utf16String::from_utf8(text.as_string()));
                    }
                }
                detector.texts.append(move(alternatives));
            }
            if (auto urls = detector_value.as_object().get_array("urls"sv); urls.has_value()) {
                for (auto const& alternatives : urls->values()) {
                    if (!alternatives.is_array())
                        continue;
                    Vector<String> strings;
                    for (auto const& url : alternatives.as_array().values()) {
                        if (url.is_string())
                            strings.append(url.as_string());
                    }
                    detector.urls.append(move(strings));
                }
            }
            if (!detector.selectors.is_empty() || !detector.urls.is_empty())
                banner.detectors.append(move(detector));
        }
        if (banner.detectors.is_empty())
            continue;

        StringBuilder member;
        member.append(JsonValue { *name }.serialized());
        member.append(':');
        member.append(rule->serialized());
        banner.member = member.to_string_without_validation();
        m_banners.append(move(banner));
    }

    m_loaded = !m_banners.is_empty();
    return *m_loaded;
}

// NB: A selector that this engine cannot parse would make the whole list of them fail, so it is left out. Its rule then
//     only runs through its other detectors, if it has any.
void CookieBannerRules::parse_selectors(DOM::Document& document)
{
    if (m_selectors_parsed)
        return;
    m_selectors_parsed = true;

    CSS::Parser::ParsingParams parsing_params { document };
    m_selector_queries.ensure_capacity(m_selectors.size());
    for (auto const& selector : m_selectors) {
        auto list = parse_selector(parsing_params, Utf16String::from_utf8(selector));
        m_selector_queries.append(list.has_value() ? DOM::SelectorQuery::create(list.release_value()).ptr() : nullptr);
    }

    m_combined_query = combined_query_for(document, m_banners);
    for (size_t i = 0; i < m_banners.size(); i += banners_per_group)
        m_group_queries.append(combined_query_for(document, m_banners.span().slice(i, min(banners_per_group, m_banners.size() - i))));
}

RefPtr<DOM::SelectorQuery const> CookieBannerRules::combined_query_for(DOM::Document& document, ReadonlySpan<Banner> banners) const
{
    HashTable<size_t> in_combined_selector;
    StringBuilder combined;
    for (auto const& banner : banners) {
        for (auto const& detector : banner.detectors) {
            if (is_checked_alone(detector))
                continue;
            for (auto index : detector.selectors) {
                if (!m_selector_queries[index] || in_combined_selector.set(index) != AK::HashSetResult::InsertedNewEntry)
                    continue;
                if (!combined.is_empty())
                    combined.append(", "sv);
                combined.append(m_selectors[index]);
            }
        }
    }
    if (combined.is_empty())
        return nullptr;
    CSS::Parser::ParsingParams parsing_params { document };
    auto list = parse_selector(parsing_params, Utf16String::from_utf8(combined.string_view()));
    if (!list.has_value())
        return nullptr;
    return DOM::SelectorQuery::create(list.release_value());
}

// NB: A detector for some URLs, or for an element with a text such as a <title>, which every page has, is asked about on
//     its own rather than through the selector that tells whether any banner may be there.
bool CookieBannerRules::is_checked_alone(Detector const& detector)
{
    return !detector.urls.is_empty() || any_of(detector.texts, [](auto const& texts) { return !texts.is_empty(); });
}

// What \s matches in a JavaScript regular expression.
static bool is_javascript_whitespace(u32 code_point)
{
    return is_ascii_space(code_point) || code_point == 0xA0 || code_point == 0x1680 || (code_point >= 0x2000 && code_point <= 0x200A)
        || code_point == 0x2028 || code_point == 0x2029 || code_point == 0x202F || code_point == 0x205F || code_point == 0x3000 || code_point == 0xFEFF;
}

// As the engine does, the text is lowercase and every run of whitespace in it is one space.
static Utf16String normalized_text_of(DOM::Element const& element)
{
    auto text = element.descendant_text_content().to_lowercase();
    Utf16StringBuilder builder;
    bool in_whitespace = false;
    for (auto code_point : text.utf16_view()) {
        if (is_javascript_whitespace(code_point)) {
            in_whitespace = true;
            continue;
        }
        if (in_whitespace && !builder.is_empty())
            builder.append_code_point(' ');
        in_whitespace = false;
        builder.append_code_point(code_point);
    }
    return builder.to_string();
}

bool CookieBannerRules::detector_may_match(Detector const& detector, DOM::Document& document, StringView top_level_host) const
{
    for (auto const& alternatives : detector.urls) {
        if (!any_of(alternatives, [&](auto const& url) { return top_level_host.contains(url); }))
            return false;
    }
    for (size_t i = 0; i < detector.selectors.size(); ++i) {
        auto const& query = m_selector_queries[detector.selectors[i]];
        if (!query)
            return false;
        auto const& texts = detector.texts[i];
        if (texts.is_empty()) {
            if (!query->query_first(document))
                return false;
            continue;
        }
        bool found = false;
        auto elements = query->query_all(document);
        for (size_t j = 0; j < elements->length() && !found; ++j) {
            auto const* element = as_if<DOM::Element>(elements->item(j));
            if (!element)
                continue;
            auto text = normalized_text_of(*element);
            found = any_of(texts, [&](auto const& filter) { return text.utf16_view().contains(filter.utf16_view()); });
        }
        if (!found)
            return false;
    }
    return true;
}

void CookieBannerRules::prepare(DOM::Document& document)
{
    if (load())
        parse_selectors(document);
}

Vector<size_t> CookieBannerRules::banners_in(DOM::Document& document, StringView top_level_host, HashTable<size_t> const& skipped)
{
    if (!load())
        return {};
    parse_selectors(document);

    // NB: Nearly every page lacks every banner, which one query tells for all detectors without URL matchers.
    bool combined_selector_matches = m_combined_query && m_combined_query->query_first(document);

    // OPTIMIZATION: Where something is found, which a banner that was answered already still does on each later look,
    //               the same question is asked of a few banners at a time, before it is asked of each alone.
    Vector<Optional<bool>> group_matches;
    group_matches.resize(m_group_queries.size());
    auto group_of_banner_matches = [&](size_t banner) {
        auto group = banner / banners_per_group;
        if (!group_matches[group].has_value())
            group_matches[group] = m_group_queries[group] && m_group_queries[group]->query_first(document);
        return *group_matches[group];
    };

    Vector<size_t> banners;
    for (size_t i = 0; i < m_banners.size(); ++i) {
        if (skipped.contains(i))
            continue;
        auto const& banner = m_banners[i];
        bool may_match = any_of(banner.detectors, [&](auto const& detector) {
            if (!is_checked_alone(detector) && (!combined_selector_matches || !group_of_banner_matches(i)))
                return false;
            return detector_may_match(detector, document, top_level_host);
        });
        if (may_match)
            banners.append(i);
    }
    return banners;
}

Utf16String CookieBannerRules::script_for(ReadonlySpan<size_t> banners, StringView top_level_host) const
{
    StringBuilder script;
    script.append(m_engine.bytes_as_string_view().trim_whitespace());
    script.append("({"sv);
    bool first = true;
    for (auto index : banners) {
        if (!first)
            script.append(',');
        first = false;
        script.append(m_banners[index].member);
    }
    script.append("}, "sv);
    script.append(JsonValue { MUST(String::from_utf8(top_level_host)) }.serialized());
    script.append(");\n"sv);
    return Utf16String::from_utf8(script.string_view());
}

}
