/*
 * Copyright (c) 2026, Goozerin
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/Noncopyable.h>
#include <AK/NonnullRefPtr.h>
#include <AK/OwnPtr.h>
#include <LibDNS/Resolver.h>
#include <LibURL/URL.h>
#include <RequestServer/AIA.h>
#include <RequestServer/AlternativeServices.h>

struct curl_slist;

namespace RequestServer {

// Connects to an alternative service on the side, to learn whether it can be reached before any request relies on it.
// Servers and content delivery networks often advertise HTTP/3 where a firewall drops its packets, and such a
// connection only fails by not answering for a while.
class AlternativeServiceProbe {
    AK_MAKE_NONCOPYABLE(AlternativeServiceProbe);
    AK_MAKE_NONMOVABLE(AlternativeServiceProbe);
    AK_ALLOC_WITH_KMALLOC;

public:
    // Null if the connection could not be set up.
    static OwnPtr<AlternativeServiceProbe> start(void* multi_handle, IsPrivate, URL::URL const& origin, AlternativeService, DNS::LookupResult const&);
    ~AlternativeServiceProbe();

    void* easy_handle() const { return m_easy_handle; }

    // Tells the cache of alternative services what became of the connection.
    void finish(int curl_result_code);

private:
    AlternativeServiceProbe(void* multi_handle, IsPrivate, URL::URL const& origin, AlternativeService);

    void* m_multi_handle { nullptr };
    void* m_easy_handle { nullptr };
    bool m_is_in_multi { false };
    curl_slist* m_resolve_list { nullptr };
    curl_slist* m_connect_to_list { nullptr };

    IsPrivate m_is_private;
    URL::URL m_origin;
    AlternativeService m_alternative;
    NonnullRefPtr<AIACollector> m_aia_collector;
};

constexpr inline uintptr_t alternative_service_probe_private_tag = 0x8;

}
