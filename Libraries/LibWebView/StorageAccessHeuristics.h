/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/Optional.h>
#include <AK/String.h>
#include <AK/Time.h>
#include <AK/Vector.h>
#include <LibURL/Forward.h>
#include <LibWebCommon/HTML/CrossProcessId.h>
#include <LibWebView/Export.h>
#include <LibWebView/Forward.h>

namespace WebView {

// The cookies of a site embedded in another are kept apart for each top-level site. Single sign-on breaks under that:
// a site signs the user in by sending them to an identity provider, or by opening it in a pop-up, and afterwards asks
// it for the sign-in in a hidden frame, which would only see cookies of its own partition. As Firefox does, a site the
// user interacted with as a top-level page in such a flow gets its own cookies in frames of the site it served, for
// 30 days, as if it had asked with the Storage Access API and the user had allowed it.
// https://developer.mozilla.org/en-US/docs/Web/Privacy/Guides/State_Partitioning#storage_access_heuristics
class WEBVIEW_API StorageAccessHeuristics {
public:
    // Opener heuristic: a pop-up remembers the top-level site of the document that opened it.
    void set_opener_top_level_site(Optional<String> site) { m_opener_top_level_site = move(site); }

    // Navigation heuristic: a.example sends the user to b.example in the same tab, the user interacts with b.example,
    // and b.example sends them back to a.example soon after. b.example then gets storage access on a.example.
    // Redirect heuristic: b.example sends the user straight back to a.example, through HTTP redirects or a page that
    // forwards itself, without the user's interaction this time. That is a silent single sign-on, which grants the
    // same access if the user interacted with b.example as a top-level page within the last 45 days, as Firefox does.
    void did_activate_top_level_document(URL::Origin const&, Web::HTML::CrossProcessId document_id, Vector<URL::URL> const& redirected_from_urls, CookieJar&, bool is_private);

    // Genuine user input reached the tab's top-level document.
    void did_interact_with_top_level_document(URL::Origin const&, CookieJar&, bool is_private);

    static Optional<String> site_for(URL::Origin const&);

private:
    struct Visit {
        String site;
        Optional<Web::HTML::CrossProcessId> document_id;
        MonotonicTime started_at;
        Optional<MonotonicTime> last_interaction;
    };
    void visit_site(String const& site, Optional<Web::HTML::CrossProcessId> document_id, CookieJar&, bool is_private);

    void grant(String const& top_level_site, String const& embedded_site, CookieJar&, bool is_private) const;

    Vector<Visit> m_visits;
    Optional<String> m_opener_top_level_site;
    Optional<String> m_first_site_of_pop_up;
};

}
