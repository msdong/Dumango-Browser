/*
 * Copyright (c) 2026, Goozerin
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/Debug.h>
#include <RequestServer/AlternativeServiceProbe.h>
#include <RequestServer/CURL.h>
#include <RequestServer/Resolver.h>

namespace RequestServer {

// NB: Nothing waits for a probe, so it can take longer than a request would wait.
static constexpr long probe_connect_timeout_seconds = 5L;

AlternativeServiceProbe::AlternativeServiceProbe(void* multi_handle, IsPrivate is_private, URL::URL const& origin, AlternativeService alternative)
    : m_multi_handle(multi_handle)
    , m_is_private(is_private)
    , m_origin(origin)
    , m_alternative(move(alternative))
    , m_aia_collector(make_ref_counted<AIACollector>(is_private))
{
    m_aia_collector->host = origin.serialized_host().to_byte_string();
    m_aia_collector->port = origin.port_or_default();
}

AlternativeServiceProbe::~AlternativeServiceProbe()
{
    if (m_is_in_multi)
        curl_multi_remove_handle(m_multi_handle, m_easy_handle);
    if (m_easy_handle)
        curl_easy_cleanup(m_easy_handle);
    // NB: curl reads the lists while the handle is attached, so they outlive it.
    curl_slist_free_all(m_resolve_list);
    curl_slist_free_all(m_connect_to_list);

    AlternativeServiceCache::the().end_probe(m_is_private, m_origin, m_alternative);
}

OwnPtr<AlternativeServiceProbe> AlternativeServiceProbe::start(void* multi_handle, IsPrivate is_private, URL::URL const& origin, AlternativeService alternative, DNS::LookupResult const& addresses)
{
    auto probe = adopt_own(*new AlternativeServiceProbe(multi_handle, is_private, origin, move(alternative)));
    probe->m_easy_handle = curl_easy_init();
    if (!probe->m_easy_handle)
        return nullptr;

    bool ok = true;
    auto set_option = [&](auto option, auto value) {
        if (auto result = curl_easy_setopt(probe->m_easy_handle, option, value); result != CURLE_OK) {
            dbgln("AlternativeServiceProbe: Failed to set curl option: {}", curl_easy_strerror(result));
            ok = false;
        }
    };

    auto origin_host = origin.serialized_host().to_byte_string();
    auto host = probe->m_alternative.host.is_empty() ? origin_host : probe->m_alternative.host;
    auto port = probe->m_alternative.port;

    set_option(CURLOPT_PRIVATE, reinterpret_cast<void*>(reinterpret_cast<uintptr_t>(probe.ptr()) | alternative_service_probe_private_tag));
    set_option(CURLOPT_NOSIGNAL, 1L);
    if (auto const& path = default_certificate_path(); !path.is_empty())
        set_option(CURLOPT_CAINFO, path.characters());
    if (configure_certificate_verification(probe->m_easy_handle, *probe->m_aia_collector) != CURLE_OK)
        return nullptr;

    // NB: Only the origin is named, without the path a page asked for. Nothing is requested, so none would be sent.
    auto url = ByteString::formatted("https://{}:{}/", origin_host, origin.port_or_default());
    set_option(CURLOPT_URL, url.characters());
    set_option(CURLOPT_PROTOCOLS_STR, "https");
    set_option(CURLOPT_PROXY, "");
    set_option(CURLOPT_HTTP_VERSION, CURL_HTTP_VERSION_3ONLY);
    set_option(CURLOPT_CONNECT_ONLY, 1L);
    set_option(CURLOPT_CONNECTTIMEOUT, probe_connect_timeout_seconds);

    probe->m_resolve_list = curl_slist_append(nullptr, build_curl_resolve_list(addresses, host, port).characters());
    if (!probe->m_resolve_list)
        return nullptr;
    set_option(CURLOPT_RESOLVE, probe->m_resolve_list);

    // libcurl authenticates the alternative as the origin.
    if (host != origin_host || port != origin.port_or_default()) {
        auto bracketed_host = host.contains(':') && !host.starts_with('[') ? ByteString::formatted("[{}]", host) : host;
        auto connect_to = ByteString::formatted("{}:{}:{}:{}", origin_host, origin.port_or_default(), bracketed_host, port);
        probe->m_connect_to_list = curl_slist_append(nullptr, connect_to.characters());
        if (!probe->m_connect_to_list)
            return nullptr;
        set_option(CURLOPT_CONNECT_TO, probe->m_connect_to_list);
    }

    if (!ok || curl_multi_add_handle(multi_handle, probe->m_easy_handle) != CURLM_OK)
        return nullptr;
    probe->m_is_in_multi = true;
    return probe;
}

void AlternativeServiceProbe::finish(int curl_result_code)
{
    dbgln_if(REQUESTSERVER_DEBUG, "AlternativeServiceProbe: {} port {}: {}", m_origin.serialized_host(), m_alternative.port, curl_easy_strerror(static_cast<CURLcode>(curl_result_code)));
    if (curl_result_code == CURLE_OK)
        AlternativeServiceCache::the().mark_reachable(m_is_private, m_origin, m_alternative);
    else
        AlternativeServiceCache::the().mark_broken(m_is_private, m_origin, m_alternative, UnixDateTime::now());
}

}
