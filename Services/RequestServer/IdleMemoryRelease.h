/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

namespace RequestServer {

// Has the process give the memory it freed back to the system once no request has ended for a few seconds. curl and
// OpenSSL allocate with the C library, which keeps what they free, about 1 MiB for each connection that was opened.
void release_memory_once_idle();

}
