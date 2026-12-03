/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/Types.h>

namespace RequestServer {

// How RequestServer protects a response from the client that asked for it, which may be a compromised renderer.
enum class ResponseProtection : u8 {
    // The client may read the response: it is the UI process's, or it hosts documents of the response's site.
    None,
    // The response is from another site. It reaches the client only if CORS lets it read the response, or if
    // opaque-response blocking lets it embed the response.
    OpaqueResponseBlocking,
    // The response is that of a navigation to another site, which a process hosting that site adopts. Until then, the
    // client gets the response's header fields and the bytes a navigation sniffs, no more.
    HoldBodyUntilAdopted,
};

}
