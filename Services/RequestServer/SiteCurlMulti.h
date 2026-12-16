/*
 * Copyright (c) 2026, Goozerin
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <LibHTTP/Forward.h>
#include <RequestServer/IsPrivate.h>

namespace RequestServer {

// One curl multi, and with it one connection pool and TLS session cache, for each network partition, shared by every
// client of this RequestServer. Each navigation to another site gets a new WebContent and with it a new client; with
// a pool per client, every such navigation opened a fresh TCP and TLS connection to a server the process had just
// talked to. Like Firefox and Chrome, the pools are keyed by the top-level site (and whether a cross-site frame asks),
// and private windows never share one with normal windows.
//
// A whole multi is shared rather than only its connection cache (CURLSH), because curl wakes transfers that wait for a
// connection (the per-host limit, or CURLOPT_PIPEWAIT for HTTP/2) only from events of their own multi. With a shared
// cache, a connection freed in another client's multi left them waiting until they timed out.
class SiteCurlMulti {
public:
    // Returns the CURLM* of the request's partition, or null for requests outside any partition (and when too many
    // partitions are in use at once), which stay in the multi of their client.
    static void* acquire(HTTP::NetworkIsolationKey const&, IsPrivate, int client_id);

    // Every acquired multi is released, for the same client, once the request's easy handle has been removed from it.
    static void release(void*, int client_id);

    // For the multis' own socket and timer callbacks only: runs curl for a socket or timer event of a SiteMulti and
    // hands completed transfers to their requests.
    static void run_socket_action(void* site_multi, int sockfd, int select_flags);
};

}
