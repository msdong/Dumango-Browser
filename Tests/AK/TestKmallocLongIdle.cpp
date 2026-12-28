/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/Vector.h>
#include <AK/kmalloc.h>
#include <LibTest/TestCase.h>
#include <string.h>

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
            ak_kmalloc_collect_for_long_idle();

            Vector<Block> kept;
            for (size_t i = 0; i < blocks.size(); i += 5)
                kept.append(blocks[i]);
            for (size_t i = 0; i < 60; ++i)
                kept.append(allocate(size, static_cast<u8>(i + 100), partition));
            ak_kmalloc_collect_for_long_idle();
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
    ak_kmalloc_collect_for_long_idle();
    for (size_t i = 0; i < blocks.size(); i += 2) {
        blocks[i] = static_cast<u8*>(ak_kcalloc(1, 20000));
        for (size_t offset = 0; offset < 20000; ++offset)
            VERIFY(blocks[i][offset] == 0);
    }
    for (auto* block : blocks)
        ak_kfree(block);
}
