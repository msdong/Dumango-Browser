/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <LibURL/Origin.h>
#include <LibURL/Site.h>
#include <LibURL/URL.h>
#include <LibWebCommon/SecureContexts/AbstractOperations.h>
#include <LibWebView/CookieJar.h>
#include <LibWebView/StorageAccessHeuristics.h>

namespace WebView {

// Firefox lets the user return within a short time; ten minutes leave room for a sign-in with a second factor.
static constexpr auto time_to_return_after_interaction = AK::Duration::from_seconds(10 * 60);
// A silent sign-in sends the user back within seconds; a minute leaves room for a slow connection.
static constexpr auto time_to_return_without_interaction = AK::Duration::from_seconds(60);
// Only the last few top-level sites of a tab count, enough for a provider that hands over to another of its sites.
static constexpr size_t visits_to_remember = 6;

Optional<String> StorageAccessHeuristics::site_for(URL::Origin const& origin)
{
    // As with the Storage Access API, only secure sites get access, and never an opaque origin.
    if (origin.is_opaque())
        return {};
    if (Web::SecureContexts::is_origin_potentially_trustworthy(origin) != Web::SecureContexts::Trustworthiness::PotentiallyTrustworthy)
        return {};
    auto site = URL::Site::serialize_for_partitioning(origin);
    if (!site.has_value())
        return {};
    return site->to_utf8();
}

void StorageAccessHeuristics::grant(String const& top_level_site, String const& embedded_site, CookieJar& cookie_jar, bool is_private) const
{
    if (top_level_site == embedded_site)
        return;
    // A private window's grants end with it, as its cookies do.
    cookie_jar.grant_storage_access(top_level_site, embedded_site, is_private ? CookieJar::StorageAccessGrantLasts::No : CookieJar::StorageAccessGrantLasts::Yes);
}

void StorageAccessHeuristics::did_activate_top_level_document(URL::Origin const& origin, Web::HTML::CrossProcessId document_id, Vector<URL::URL> const& redirected_from_urls, CookieJar& cookie_jar, bool is_private)
{
    auto site = site_for(origin);
    if (!site.has_value())
        return;
    if (!m_first_site_of_pop_up.has_value() && m_opener_top_level_site.has_value())
        m_first_site_of_pop_up = *site;

    // The sites the navigation redirected through were top-level for a moment, without a document of their own.
    // NB: The process that fetched the response reports them. The redirect heuristic trusts them only for sites the
    //     user interacted with, which the UI process saw itself.
    for (auto const& url : redirected_from_urls) {
        if (auto redirect_site = site_for(url.origin()); redirect_site.has_value())
            visit_site(*redirect_site, {}, cookie_jar, is_private);
    }
    visit_site(*site, document_id, cookie_jar, is_private);
}

void StorageAccessHeuristics::visit_site(String const& site, Optional<Web::HTML::CrossProcessId> document_id, CookieJar& cookie_jar, bool is_private)
{
    // A new document of the same site continues the visit, so that the user's interaction carries over its pages.
    if (!m_visits.is_empty() && m_visits.last().site == site) {
        if (document_id.has_value())
            m_visits.last().document_id = document_id;
        return;
    }

    // The user came back to a site they left. The sites on the way get access on it if the user interacted with them
    // just now (navigation heuristic), or if they sent the user back at once and the user interacted with them as
    // top-level pages before (redirect heuristic).
    auto now = MonotonicTime::now();
    for (size_t i = m_visits.size(); i-- > 0;) {
        if (m_visits[i].site != site)
            continue;
        for (size_t j = i + 1; j < m_visits.size(); ++j) {
            auto const& visit = m_visits[j];
            auto interacted_on_the_way = visit.last_interaction.has_value() && now - *visit.last_interaction <= time_to_return_after_interaction;
            auto sent_back_at_once = now - visit.started_at <= time_to_return_without_interaction && cookie_jar.had_top_level_interaction(visit.site);
            if (interacted_on_the_way || sent_back_at_once)
                grant(site, visit.site, cookie_jar, is_private);
        }
        break;
    }

    m_visits.append({ site, document_id, now, {} });
    if (m_visits.size() > visits_to_remember)
        m_visits.remove(0);
}

void StorageAccessHeuristics::did_interact_with_top_level_document(URL::Origin const& origin, CookieJar& cookie_jar, bool is_private)
{
    auto site = site_for(origin);
    if (!site.has_value())
        return;
    if (!m_visits.is_empty() && m_visits.last().site == *site)
        m_visits.last().last_interaction = MonotonicTime::now();
    cookie_jar.record_top_level_interaction(*site, is_private ? CookieJar::StorageAccessGrantLasts::No : CookieJar::StorageAccessGrantLasts::Yes);

    // Opener heuristic: the user interacts with a pop-up, so the site it first loaded gets storage access on the
    // top-level site of the document that opened it.
    if (m_opener_top_level_site.has_value() && m_first_site_of_pop_up.has_value())
        grant(*m_opener_top_level_site, *m_first_site_of_pop_up, cookie_jar, is_private);
}

}
