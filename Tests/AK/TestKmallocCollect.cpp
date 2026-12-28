/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/Vector.h>
#include <AK/kmalloc.h>
#include <LibTest/TestCase.h>
#include <string.h>

#ifdef AK_OS_LINUX
#    include <sys/mman.h>
#    include <unistd.h>
#endif

struct Block {
    u8* data { nullptr };
    size_t size { 0 };
    u8 value { 0 };
};

static Block allocate(size_t size, u8 value, HeapPartition partition)
{
    auto* data = static_cast<u8*>(ak_kmalloc(partition, size));
    VERIFY(data);
    memset(data, value, size);
    return { data, size, value };
}

static bool is_intact(Block const& block)
{
    for (size_t i = 0; i < block.size; ++i) {
        if (block.data[i] != block.value)
            return false;
    }
    return true;
}

// Blocks that are in use keep their contents, and the free ones among them can be used again.
TEST_CASE(used_blocks_survive_the_release_of_free_ones)
{
    for (auto partition : { HeapPartition::General, HeapPartition::String }) {
        for (size_t size : { 48uz, 1000uz, 4096uz, 5000uz, 8192uz, 10000uz, 20480uz, 65536uz, 100000uz, 300000uz, 2000000uz }) {
            Vector<Block> blocks;
            for (size_t i = 0; i < 60; ++i)
                blocks.append(allocate(size, static_cast<u8>(i + 1), partition));
            for (size_t i = 0; i < blocks.size(); ++i) {
                if (i % 5 != 0)
                    ak_kfree(blocks[i].data);
            }
            ak_kmalloc_collect();

            Vector<Block> kept;
            for (size_t i = 0; i < blocks.size(); i += 5)
                kept.append(blocks[i]);
            for (size_t i = 0; i < 60; ++i)
                kept.append(allocate(size, static_cast<u8>(i + 100), partition));
            ak_kmalloc_collect();
            for (auto const& block : kept) {
                EXPECT(is_intact(block));
                ak_kfree(block.data);
            }
        }
    }
}

TEST_CASE(cleared_allocations_stay_cleared)
{
    Vector<u8*> blocks;
    for (size_t i = 0; i < 40; ++i) {
        blocks.append(static_cast<u8*>(ak_kcalloc(1, 20000)));
        memset(blocks.last(), 0xAB, 20000);
    }
    for (size_t i = 0; i < blocks.size(); i += 2)
        ak_kfree(blocks[i]);
    ak_kmalloc_collect();
    for (size_t i = 0; i < blocks.size(); i += 2) {
        blocks[i] = static_cast<u8*>(ak_kcalloc(1, 20000));
        for (size_t offset = 0; offset < 20000; ++offset)
            VERIFY(blocks[i][offset] == 0);
    }
    for (auto* block : blocks)
        ak_kfree(block);
}

// Small blocks share their system pages, and those have to survive releases that come between any use of the blocks.
TEST_CASE(scattered_blocks_survive_repeated_releases)
{
    for (size_t size : { 16uz, 48uz, 200uz, 900uz, 1500uz, 7000uz, 30000uz }) {
        Vector<Block> blocks;
        for (size_t i = 0; i < 3000; ++i)
            blocks.append(allocate(size, static_cast<u8>(i), HeapPartition::General));
        for (size_t round = 0; round < 6; ++round) {
            for (size_t i = 0; i < blocks.size(); ++i) {
                if ((i / 70 + round) % 3 != 0 && blocks[i].data) {
                    EXPECT(is_intact(blocks[i]));
                    ak_kfree(blocks[i].data);
                    blocks[i].data = nullptr;
                }
            }
            ak_kmalloc_collect();
            for (size_t i = round; i < blocks.size(); i += 4) {
                if (!blocks[i].data)
                    blocks[i] = allocate(size, static_cast<u8>(i + round), HeapPartition::General);
            }
            ak_kmalloc_collect();
        }
        for (auto const& block : blocks) {
            if (!block.data)
                continue;
            EXPECT(is_intact(block));
            ak_kfree(block.data);
        }
    }
}

#if defined(AK_OS_LINUX) && !__has_feature(address_sanitizer) && !defined(__SANITIZE_ADDRESS__) && !defined(HAS_THREAD_SANITIZER)
TEST_CASE(system_pages_without_a_used_block_go_back_to_the_system)
{
    auto page_size = static_cast<FlatPtr>(sysconf(_SC_PAGESIZE));
    for (size_t size : { 48uz, 900uz, 3000uz, 20000uz }) {
        // Enough blocks to fill many allocator pages, of which each keeps a used block.
        auto count = 4 * MiB / size;
        auto blocks_per_used_block = 32 * KiB / size + 1;
        Vector<Block> blocks;
        for (size_t i = 0; i < count; ++i)
            blocks.append(allocate(size, 1, HeapPartition::Buffer));
        Vector<FlatPtr> pages_of_free_blocks;
        for (size_t i = 0; i < count; ++i) {
            if (i % blocks_per_used_block == 0)
                continue;
            pages_of_free_blocks.append(reinterpret_cast<FlatPtr>(blocks[i].data) & ~(page_size - 1));
            ak_kfree(blocks[i].data);
        }
        ak_kmalloc_collect();

        size_t resident = 0;
        for (auto page : pages_of_free_blocks) {
            unsigned char is_resident = 0;
            if (mincore(reinterpret_cast<void*>(page), page_size, &is_resident) == 0 && (is_resident & 1))
                ++resident;
        }
        // The pages that a used block shares with free ones stay.
        EXPECT(resident < pages_of_free_blocks.size() / 2);

        for (size_t i = 0; i < count; i += blocks_per_used_block) {
            EXPECT(is_intact(blocks[i]));
            ak_kfree(blocks[i].data);
        }
    }
}
#endif
