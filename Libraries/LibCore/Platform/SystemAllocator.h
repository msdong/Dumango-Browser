/*
 * Copyright (c) 2026, Dumango Browser contributors
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <LibCore/Export.h>

namespace Core::Platform {

// Gives the memory that the system's own allocator holds free back to the system. Our code allocates with mimalloc, but
// the libraries of the system, such as Qt, the GPU driver and Skia, allocate with the C library, which keeps what they
// free for later. After a long session that is tens of megabytes per process, which the system swaps out rather than
// takes back. NB: This walks the allocator's heaps, so it is meant for a process that has gone idle, not for hot paths.
CORE_API void release_unused_system_allocator_memory();

}
