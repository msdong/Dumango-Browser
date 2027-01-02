/*
 * Copyright (c) 2027, Goozerin <goozerin@mailbox.org>
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <LibRequests/RequestClient.h>
#include <LibWeb/CSS/CachedFontPreparation.h>
#include <LibWeb/CSS/Fetch.h>
#include <LibWeb/CSS/StyleSheetState.h>
#include <LibWeb/DOM/Document.h>
#include <LibWeb/Fetch/Infrastructure/NetworkPartitionKey.h>
#include <LibWeb/HTML/Scripting/Environments.h>
#include <LibWeb/HTML/Scripting/TemporaryExecutionContext.h>
#include <LibWeb/Loader/ResourceLoader.h>
#include <LibWeb/Page/Page.h>
#include <LibWeb/Platform/Timer.h>

namespace Web::CSS {

GC_DEFINE_ALLOCATOR(CachedFontPreparation);

// Some pages declare hundreds of fonts, and a site's pages need not all use the same ones.
static constexpr size_t maximum_looked_up_fonts = 128;
static constexpr size_t maximum_prepared_fonts = 16;

// The same bound a font in use has to get from the cache into the first paint.
static constexpr auto maximum_wait = AK::Duration::from_milliseconds(100);

CachedFontPreparation::CachedFontPreparation(DOM::Document& document)
    : m_document(document)
{
}

CachedFontPreparation::~CachedFontPreparation() = default;

void CachedFontPreparation::visit_edges(Visitor& visitor)
{
    Base::visit_edges(visitor);
    visitor.visit(m_document);
    visitor.visit(m_loaders);
    visitor.visit(m_wait_timer);
    for (auto& lookup : m_lookups) {
        for (auto& candidate : lookup.candidates)
            visitor.visit(candidate.style_sheet);
    }
}

void CachedFontPreparation::prepare(ReadonlySpan<NonnullRefPtr<FontFaceState>> faces)
{
    auto& font_computer = m_document->font_computer();
    if (faces.is_empty() || font_computer.has_completed_initial_paint() || !m_document->is_fully_active())
        return;

    // NB: A service worker answers the fetches of its clients itself, and would see one for a font the page may not use.
    auto& settings = m_document->relevant_settings_object();
    if (settings.active_service_worker || !ResourceLoader::is_initialized())
        return;

    auto network_isolation_key = Fetch::Infrastructure::determine_the_network_partition_key(settings);
    if (!network_isolation_key.has_value())
        return;
    auto request_client = ResourceLoader::the().request_client_for(network_isolation_key);
    if (!request_client)
        return;

    // NB: The cache keeps responses to requests with and without credentials apart. A font is requested with them only
    //     where it has the origin of the document.
    struct Request {
        HTTP::Cookie::IncludeCredentials include_credentials;
        Vector<Candidate> candidates {};
        Vector<::URL::URL> urls {};
    };
    Request same_origin_request { .include_credentials = HTTP::Cookie::IncludeCredentials::Yes };
    Request cross_origin_request { .include_credentials = HTTP::Cookie::IncludeCredentials::No };
    for (auto const& face : faces) {
        if (m_looked_up_font_count >= maximum_looked_up_fonts)
            break;
        // NB: A local() source before the URL may be the one that is used.
        auto const& sources = face->sources();
        if (face->status() != Bindings::FontFaceLoadStatus::Unloaded || sources.is_empty() || !sources.first().has<URL>())
            continue;
        RuleOrDeclaration rule {
            .environment_settings_object = settings,
            .value = RuleOrDeclaration::Rule { .parent_style_sheet = face->source_style_sheet() },
            .style_resource_base_url = {},
            .parent_style_sheet_origin_clean = {},
        };
        auto url = resolve_a_style_resource_url(sources.first().get<URL>(), move(rule));
        if (!url.has_value() || !url->scheme().is_one_of("http"sv, "https"sv))
            continue;
        auto& request = url->origin().is_same_origin(settings.origin()) ? same_origin_request : cross_origin_request;
        request.urls.append(url.release_value());
        request.candidates.append({ sources, face->source_style_sheet() });
        ++m_looked_up_font_count;
    }
    if (same_origin_request.urls.is_empty() && cross_origin_request.urls.is_empty())
        return;

    if (!m_started_at.has_value()) {
        m_started_at = MonotonicTime::now();
        m_wait_timer = Platform::Timer::create_single_shot(heap(), maximum_wait, GC::create_function(heap(), GC::captures(this), [](auto& self) {
            self->request_first_layout();
        }));
        m_wait_timer->start();
    }

    for (auto* request : { &same_origin_request, &cross_origin_request }) {
        if (request->urls.is_empty())
            continue;
        auto lookup_id = m_next_lookup_id++;
        m_lookups.append({ .id = lookup_id, .candidates = move(request->candidates) });
        request_client->find_fresh_responses(*network_isolation_key, request->include_credentials, request->urls, [self = GC::make_root(*this), lookup_id](Vector<u32> fresh_indices) {
            self->did_look_up(lookup_id, fresh_indices);
        });
    }
}

void CachedFontPreparation::did_look_up(u64 lookup_id, ReadonlySpan<u32> fresh_indices)
{
    auto index = m_lookups.find_first_index_if([&](auto const& lookup) { return lookup.id == lookup_id; });
    VERIFY(index.has_value());
    auto candidates = move(m_lookups[*index].candidates);
    m_lookups.remove(*index);

    if (!m_document->is_fully_active())
        return;

    auto& font_computer = m_document->font_computer();
    if (!font_computer.has_completed_initial_paint()) {
        HTML::TemporaryExecutionContext context { m_document->relevant_settings_object(), HTML::TemporaryExecutionContext::CallbacksEnabled::Yes };
        auto on_load = GC::create_function(heap(), GC::captures(this), [](auto& self, RefPtr<Gfx::Typeface const>) {
            self->request_first_layout();
        });
        for (auto fresh_index : fresh_indices) {
            if (fresh_index >= candidates.size() || m_loaders.size() >= maximum_prepared_fonts)
                break;
            auto const& candidate = candidates[fresh_index];
            auto loader = font_computer.load_font_face(candidate.sources, candidate.style_sheet, on_load);
            if (!loader || m_loaders.contains_slow(GC::Ref { *loader }))
                continue;
            m_loaders.append(*loader);
            loader->start_loading_next_source();
        }
    }
    request_first_layout();
}

bool CachedFontPreparation::first_layout_should_wait() const
{
    if (!m_started_at.has_value() || m_document->font_computer().has_completed_initial_paint())
        return false;
    if (MonotonicTime::now() - *m_started_at >= maximum_wait)
        return false;
    return !m_lookups.is_empty() || any_of(m_loaders, [](auto const& loader) {
        return !loader->has_completed() && loader->may_finish_from_cache();
    });
}

void CachedFontPreparation::request_first_layout()
{
    if (!first_layout_should_wait() && m_document->is_fully_active())
        m_document->page().client().request_frame();
}

}
