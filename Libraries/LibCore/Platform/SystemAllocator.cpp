/*
 * Copyright (c) 2026, Dumango Browser contributors
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/Platform.h>
#include <LibCore/Platform/SystemAllocator.h>

#if defined(AK_OS_WINDOWS)
#    include <malloc.h>
#elif defined(__GLIBC__)
#    include <malloc.h>
#endif

namespace Core::Platform {

void release_unused_system_allocator_memory()
{
#if defined(AK_OS_WINDOWS)
    // The C runtime's heap gives its free pages back to the system.
    _heapmin();
#elif defined(__GLIBC__)
    // Every arena gives back the free pages at its top and the whole free pages in between.
    malloc_trim(0);
#endif
}

}
