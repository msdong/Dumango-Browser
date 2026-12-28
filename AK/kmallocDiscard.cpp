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
#        include <unistd.h>
#    endif

namespace AK::Detail {

static FlatPtr system_page_size()
{
#    ifdef AK_OS_WINDOWS
    static FlatPtr const size = [] {
        SYSTEM_INFO info;
        GetSystemInfo(&info);
        return static_cast<FlatPtr>(info.dwPageSize);
    }();
#    else
    static FlatPtr const size = static_cast<FlatPtr>(sysconf(_SC_PAGESIZE));
#    endif
    return size;
}

static void discard_whole_pages(FlatPtr begin, FlatPtr end)
{
    auto page_size = system_page_size();
    begin = (begin + page_size - 1) & ~(page_size - 1);
    end &= ~(page_size - 1);
    if (begin >= end)
        return;
    auto* address = reinterpret_cast<void*>(begin);
    // NB: If this fails, the memory just stays.
#    if defined(AK_OS_WINDOWS)
    (void)DiscardVirtualMemory(address, end - begin);
#    elif defined(AK_OS_MACOS)
    (void)madvise(address, end - begin, MADV_FREE);
#    else
    (void)madvise(address, end - begin, MADV_DONTNEED);
#    endif
}

struct AreaWalk {
    FlatPtr next_block { 0 };
    FlatPtr end_of_blocks { 0 };
    size_t block_size { 0 };

    // The allocator links free blocks through their first word, so that one has to stay.
    void discard_free_blocks_before(FlatPtr used_block)
    {
        for (; next_block < used_block; next_block += block_size)
            discard_whole_pages(next_block + sizeof(void*), next_block + block_size);
    }
};

static bool visit(mi_heap_t const*, mi_heap_area_t const* area, void* block, size_t, void* argument)
{
    auto& walk = *static_cast<AreaWalk*>(argument);
    if (!block) {
        // The visit of an area starts without a block. What is left of the area before it is free.
        walk.discard_free_blocks_before(walk.end_of_blocks);
        walk = {};
        // NB: Smaller blocks have no whole page after their first word.
        if (area->full_block_size <= system_page_size())
            return true;
        walk.next_block = reinterpret_cast<FlatPtr>(area->blocks);
        walk.end_of_blocks = walk.next_block + area->committed;
        walk.block_size = area->full_block_size;
        return true;
    }

    // Used blocks come in the order of their addresses, and the ones that are left out are free.
    if (walk.block_size != 0) {
        walk.discard_free_blocks_before(reinterpret_cast<FlatPtr>(block));
        walk.next_block = reinterpret_cast<FlatPtr>(block) + walk.block_size;
    }
    return true;
}

void discard_free_blocks(mi_heap_t* heap)
{
    AreaWalk walk;
    mi_heap_visit_blocks(heap, true, visit, &walk);
    walk.discard_free_blocks_before(walk.end_of_blocks);
}

}

#endif
