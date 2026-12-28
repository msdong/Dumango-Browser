/*
 * Copyright (c) 2018-2020, Andreas Kling <andreas@ladybird.org>
 * Copyright (c) 2021, Daniel Bertalan <dani@danielbertalan.dev>
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/Assertions.h>
#include <AK/Atomic.h>
#include <AK/FFIHelpers.h>
#include <AK/Platform.h>
#include <AK/StdLibExtras.h>
#include <AK/kmalloc.h>

#if __has_feature(address_sanitizer) || defined(__SANITIZE_ADDRESS__) || defined(HAS_THREAD_SANITIZER)
// LeakSanitizer does not reliably trace references stored in mimalloc-managed
// AK containers, and ThreadSanitizer cannot see memory being freed on one thread
// and reused on another inside mimalloc, so sanitizer builds fall back to the
// system allocator.
#    define AK_USE_SYSTEM_ALLOCATOR_INSTRUMENTED 1
#else
#    include <AK/kmallocDiscard.h>
#    include <mimalloc.h>
#    ifdef AK_OS_MACOS
#        include <mach/vm_statistics.h>
#    endif
#endif

#ifdef AK_USE_SYSTEM_ALLOCATOR_INSTRUMENTED

#    ifdef AK_OS_MACOS
#        include <malloc/malloc.h>
#    else
#        include <malloc.h>
#    endif

void* ak_kcalloc(size_t count, size_t size)
{
    return calloc(count, size);
}

void* ak_kmalloc(size_t size)
{
    return malloc(size);
}

void* ak_kmalloc(HeapPartition, size_t size)
{
    return ak_kmalloc(size);
}

void* ak_kmalloc_aligned(size_t size, size_t alignment)
{
    void* ptr = nullptr;
    if (posix_memalign(&ptr, alignment, size) != 0)
        return nullptr;
    return ptr;
}

void* ak_kmalloc_aligned(HeapPartition, size_t size, size_t alignment)
{
    return ak_kmalloc_aligned(size, alignment);
}

void* ak_krealloc(void* ptr, size_t size)
{
    return realloc(ptr, size);
}

void* ak_krealloc(HeapPartition, void* ptr, size_t size)
{
    return ak_krealloc(ptr, size);
}

size_t ak_kmalloc_usable_size(void const* ptr)
{
#    ifdef AK_OS_MACOS
    return malloc_size(ptr);
#    else
    return malloc_usable_size(const_cast<void*>(ptr));
#    endif
}

void ak_kfree(void* ptr)
{
    free(ptr);
}

void ak_kmalloc_collect()
{
}

void ak_kmalloc_collect_for_long_idle()
{
}

void ak_kmalloc_set_process_is_in_background(bool)
{
}

extern "C" void ladybird_did_start_short_lived_thread()
{
}

extern "C" void ladybird_did_end_short_lived_thread()
{
}

#else

#    if defined(AK_OS_LINUX) || defined(AK_OS_MACOS)
static struct MimallocConfiguration {
    MimallocConfiguration()
    {
#        ifdef AK_OS_MACOS
        // Keep mimalloc allocations separate from IOAccelerator, which uses mimalloc's default tag of 100.
        mi_option_set_default(mi_option_os_tag, VM_MEMORY_APPLICATION_SPECIFIC_1);
#        else
        // Memory that mimalloc purges goes back to the system with MADV_DONTNEED. MADV_FREE would keep it counted in the
        // process until the system runs short of memory, so that a long session looks hundreds of megabytes bigger than
        // what it uses, and the system swaps before it takes those pages back. A purge waits a second, which keeps the
        // pages that a busy process frees and takes again, so that it takes no page fault for them.
        mi_option_set_default(mi_option_purge_decommits, 1);
        mi_option_set_default(mi_option_purge_delay, 1000);
#        endif
    }
} s_mimalloc_configuration;
#    endif

void* ak_kcalloc(size_t count, size_t size)
{
    return mi_calloc(count, size);
}

void* ak_kmalloc(size_t size)
{
    return mi_malloc(size);
}

// A mimalloc heap belongs to the thread that made it: only that thread may allocate from it, but any thread may free
// its memory. When the thread exits, mimalloc deletes its heaps, and what is still allocated stays valid until freed.
static constexpr size_t PARTITION_COUNT = to_underlying(HeapPartition::String) + 1;
AK_TLS_INITIAL_EXEC static thread_local constinit mi_heap_t* s_partition_heaps[PARTITION_COUNT] {};

static mi_heap_t* heap_for_partition(HeapPartition partition)
{
    if (partition == HeapPartition::General)
        return mi_heap_get_default();
    auto*& heap = s_partition_heaps[to_underlying(partition)];
    if (!heap) [[unlikely]]
        heap = mi_heap_new();
    return heap;
}

void* ak_kmalloc(HeapPartition partition, size_t size)
{
    return mi_heap_malloc(heap_for_partition(partition), size);
}

void* ak_kmalloc_aligned(size_t size, size_t alignment)
{
    return mi_malloc_aligned(size, alignment);
}

void* ak_kmalloc_aligned(HeapPartition partition, size_t size, size_t alignment)
{
    return mi_heap_malloc_aligned(heap_for_partition(partition), size, alignment);
}

void* ak_krealloc(void* ptr, size_t size)
{
    return mi_realloc(ptr, size);
}

void* ak_krealloc(HeapPartition partition, void* ptr, size_t size)
{
    return mi_heap_realloc(heap_for_partition(partition), ptr, size);
}

size_t ak_kmalloc_usable_size(void const* ptr)
{
    return mi_usable_size(ptr);
}

void ak_kfree(void* ptr)
{
    mi_free(ptr);
}

static Atomic<bool, AK::MemoryOrder::memory_order_relaxed> s_process_is_in_background { false };

void ak_kmalloc_set_process_is_in_background(bool is_in_background)
{
    s_process_is_in_background = is_in_background;
}

void ak_kmalloc_collect()
{
    if (s_process_is_in_background) {
        ak_kmalloc_collect_for_long_idle();
        return;
    }

    // mi_collect() only visits the calling thread's default heap, so its partitions have to be collected separately.
    for (auto* heap : s_partition_heaps) {
        if (heap)
            mi_heap_collect(heap, true);
    }

    mi_collect(true);
}

void ak_kmalloc_collect_for_long_idle()
{
    for (auto* heap : s_partition_heaps) {
        if (heap) {
            mi_heap_collect(heap, true);
            AK::Detail::discard_free_blocks(heap);
        }
    }

    mi_collect(true);
    AK::Detail::discard_free_blocks(mi_heap_get_default());
}

// NB: Every purge returns its pages to the system, also for a thread that ends, so a short-lived thread needs nothing.
extern "C" void ladybird_did_start_short_lived_thread()
{
}

extern "C" void ladybird_did_end_short_lived_thread()
{
}

#endif

// NB: Each library that links a Rust crate with a per-thread pool has a copy of that pool, and each copy adds its own
//     release function.
static Atomic<void (*)(), AK::MemoryOrder::memory_order_relaxed> s_idle_thread_memory_releases[8] {};

extern "C" void ladybird_add_idle_thread_memory_release(void (*release)())
{
    for (auto& slot : s_idle_thread_memory_releases) {
        void (*expected)() = nullptr;
        if (slot.compare_exchange_strong(expected, release) || expected == release)
            return;
    }
    VERIFY_NOT_REACHED();
}

void ak_release_idle_thread_memory()
{
    for (auto& slot : s_idle_thread_memory_releases) {
        auto* release = slot.load();
        if (!release)
            return;
        release();
    }
}

extern "C" void ladybird_release_idle_thread_memory()
{
    ak_release_idle_thread_memory();
}
