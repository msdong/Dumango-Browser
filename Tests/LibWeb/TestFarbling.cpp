/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/Array.h>
#include <AK/Vector.h>
#include <LibTest/TestCase.h>
#include <LibWeb/Fingerprinting/Farbling.h>

static u64 mix(u64 value)
{
    value += 0x9e3779b97f4a7c15ULL;
    value = (value ^ (value >> 30)) * 0xbf58476d1ce4e5b9ULL;
    value = (value ^ (value >> 27)) * 0x94d049bb133111ebULL;
    return value ^ (value >> 31);
}

// What farbling did before it remembered positions: each opaque pixel whose noise is a multiple of 32 changes.
static Vector<u8> farbled_by_hashing_every_pixel(Vector<u8> pixels, size_t width, size_t height, u64 seed)
{
    for (size_t y = 0; y < height; ++y) {
        for (size_t x = 0; x < width; ++x) {
            auto noise = mix(seed ^ (static_cast<u64>(y) << 32 | x));
            auto* pixel = pixels.data() + (y * width + x) * 4;
            if ((noise & 31) == 0 && pixel[3] == 255)
                pixel[(noise >> 8) % 3] ^= 1;
        }
    }
    return pixels;
}

static Vector<u8> test_pixels(size_t width, size_t height)
{
    Vector<u8> pixels;
    for (size_t i = 0; i < width * height; ++i) {
        pixels.append(static_cast<u8>(i));
        pixels.append(static_cast<u8>(i * 7));
        pixels.append(static_cast<u8>(i * 13));
        pixels.append(static_cast<u8>(i % 3 == 0 ? 128 : 255));
    }
    return pixels;
}

TEST_CASE(farbling_changes_the_same_pixels_every_time_for_a_size_and_seed)
{
    struct Case {
        size_t width;
        size_t height;
        u64 seed;
    };
    for (auto [width, height, seed] : Array { Case { 50, 50, 7 }, Case { 50, 50, 8 }, Case { 33, 17, 7 }, Case { 50, 50, 7 } }) {
        auto pixels = test_pixels(width, height);
        auto expected = farbled_by_hashing_every_pixel(pixels, width, height, seed);
        for (int time = 0; time < 2; ++time) {
            auto farbled = pixels;
            Web::Fingerprinting::farble_pixels(farbled.data(), width, height, width * 4, seed);
            EXPECT(farbled == expected);
        }
        EXPECT(pixels != expected);
    }
}
