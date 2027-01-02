/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/HashTable.h>
#include <AK/Noncopyable.h>
#include <AK/Optional.h>
#include <AK/RefPtr.h>
#include <AK/String.h>
#include <AK/Utf16String.h>
#include <AK/Vector.h>
#include <LibWeb/Forward.h>

namespace Web {

// Consent-O-Matic's rules for cookie banners, which its engine follows to answer a banner with "reject all". The engine
// runs in a document only once the document holds what the rule of a banner looks for, so that pages without a banner
// neither parse nor keep the rules.
class CookieBannerRules {
    AK_MAKE_NONCOPYABLE(CookieBannerRules);
    AK_MAKE_NONMOVABLE(CookieBannerRules);

public:
    static WEB_API CookieBannerRules& the();

    // Loads the rules ahead of the first document that is looked at. The document only serves to parse their selectors.
    WEB_API void prepare(DOM::Document&);

    // The banners whose rules may match the document, as far as what must be in it tells. The engine then checks the
    // rest of each rule, such as whether the banner shows.
    // Banners in `skipped` are not asked about again.
    Vector<size_t> banners_in(DOM::Document&, StringView top_level_host, HashTable<size_t> const& skipped);

    // The engine with the rules of the banners, called with the host the rules for URLs compare.
    Utf16String script_for(ReadonlySpan<size_t> banners, StringView top_level_host) const;

private:
    CookieBannerRules() = default;

    struct Detector {
        // Indices into m_selectors, each of which must match an element of the document.
        Vector<size_t> selectors;
        // For each selector, the texts of which an element it matches must contain one, lowercase; empty for none.
        Vector<Vector<Utf16String>> texts;
        // For each URL matcher, the strings of which the host must contain one.
        Vector<Vector<String>> urls;
    };
    struct Banner {
        // The rule as a member of the object the engine is called with: its name, a colon and the rule itself.
        String member;
        Vector<Detector> detectors;
    };

    bool load();
    void parse_selectors(DOM::Document&);
    bool detector_may_match(Detector const&, DOM::Document&, StringView top_level_host) const;
    static bool is_checked_alone(Detector const&);
    RefPtr<DOM::SelectorQuery const> combined_query_for(DOM::Document&, ReadonlySpan<Banner>) const;

    static constexpr size_t banners_per_group = 16;

    Optional<bool> m_loaded;
    String m_engine;
    Vector<Banner> m_banners;
    Vector<String> m_selectors;
    // NB: The queries are the process's own, not from the document's cache, which they would crowd out of the page's.
    bool m_selectors_parsed { false };
    Vector<RefPtr<DOM::SelectorQuery const>> m_selector_queries;
    // Every valid selector of a detector without URL matchers, which a document matches before any of them is asked.
    RefPtr<DOM::SelectorQuery const> m_combined_query;
    // The same for each group of banners_per_group banners.
    Vector<RefPtr<DOM::SelectorQuery const>> m_group_queries;
};

}
