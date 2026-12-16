/*
 * Copyright (c) 2026, Goozerin
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <LibHTTP/Forward.h>

namespace RequestServer {

// A connection and TLS session cache for each network partition, shared by every client of this RequestServer.
// Each navigation to another site gets a new WebContent and with it a new client and curl multi; with a pool per
// client, every such navigation opened a fresh TCP and TLS connection to a server the process had just talked to.
// Like Firefox and Chrome, the pools are keyed by the top-level site (and whether a cross-site frame asks), so
// connections never carry over from one site's pages to another's.
// Returns null for requests outside any partition, which keep the pool of their client.
// The share is a CURLSH*; this header leaves curl.h out, which only .cpp files may include (see CURL.h).
void* acquire_connection_share(HTTP::NetworkIsolationKey const&);

// Every acquired share is released once the easy handle that used it has been cleaned up.
void release_connection_share(void*);

}
