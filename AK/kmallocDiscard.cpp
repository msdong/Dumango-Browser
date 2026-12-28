/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/Platform.h>
#include <AK/Types.h>

#if !__has_feature(address_sanitizer) && !defined(__SANITIZE_ADDRESS__) && !defined(HAS_THREAD_SANITIZER)
#    include <AK/kmallocDiscard.h>

#    ifdef AK_OS_WINDOWS
#        include <AK/Windows.h>
#    else
#        include <sys/mman.h>
#    endif

namespace AK::Detail {

static void discard_system_pages(void* address, size_t size)
{
    // NB: If this fails, the memory just stays.
#    if defined(AK_OS_WINDOWS)
    (void)DiscardVirtualMemory(address, size);
#    elif defined(AK_OS_MACOS)
    (void)madvise(address, size, MADV_FREE);
#    else
    (void)madvise(address, size, MADV_DONTNEED);
#    endif
}

void discard_free_blocks(mi_heap_t* heap)
{
    mi_heap_discard_free_blocks(heap, discard_system_pages);
}

}

#endif
