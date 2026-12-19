/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <LibTest/TestCase.h>
#include <UI/Qt/BackgroundTabLoader.h>

using Ladybird::BackgroundTabLoader;
using Decision = BackgroundTabLoader::Decision;
using Core::Platform::MemoryPressure;
using WebView::MemorySaverMode;

TEST_CASE(background_tabs_load_while_memory_is_plentiful)
{
    for (auto mode : { MemorySaverMode::Off, MemorySaverMode::Moderate, MemorySaverMode::Balanced })
        EXPECT_EQ(BackgroundTabLoader::decide(mode, false, false, MemoryPressure::Normal), Decision::Load);
}

TEST_CASE(maximum_memory_saver_loads_only_kept_active_sites_and_pinned_tabs)
{
    EXPECT_EQ(BackgroundTabLoader::decide(MemorySaverMode::Maximum, false, false, MemoryPressure::Normal), Decision::Skip);
    EXPECT_EQ(BackgroundTabLoader::decide(MemorySaverMode::Maximum, true, false, MemoryPressure::Normal), Decision::Load);
    EXPECT_EQ(BackgroundTabLoader::decide(MemorySaverMode::Maximum, false, true, MemoryPressure::Normal), Decision::Load);
}

TEST_CASE(pinned_tabs_wait_too_when_memory_runs_short)
{
    EXPECT_EQ(BackgroundTabLoader::decide(MemorySaverMode::Maximum, false, true, MemoryPressure::Warning), Decision::StopLoading);
    EXPECT_EQ(BackgroundTabLoader::decide(MemorySaverMode::Maximum, false, true, MemoryPressure::Critical), Decision::StopLoading);
}

TEST_CASE(short_memory_stops_all_but_kept_active_sites)
{
    for (auto mode : { MemorySaverMode::Off, MemorySaverMode::Balanced, MemorySaverMode::Maximum }) {
        EXPECT_EQ(BackgroundTabLoader::decide(mode, false, false, MemoryPressure::Warning), Decision::StopLoading);
        EXPECT_EQ(BackgroundTabLoader::decide(mode, true, false, MemoryPressure::Warning), Decision::Load);
    }
}

TEST_CASE(nearly_exhausted_memory_stops_every_background_load)
{
    for (auto mode : { MemorySaverMode::Off, MemorySaverMode::Maximum }) {
        EXPECT_EQ(BackgroundTabLoader::decide(mode, false, false, MemoryPressure::Critical), Decision::StopLoading);
        EXPECT_EQ(BackgroundTabLoader::decide(mode, true, false, MemoryPressure::Critical), Decision::StopLoading);
    }
}

TEST_CASE(concurrent_loads_stay_between_two_and_four)
{
    EXPECT_EQ(BackgroundTabLoader::concurrent_loads_for(1), 2u);
    EXPECT_EQ(BackgroundTabLoader::concurrent_loads_for(12), 3u);
    EXPECT_EQ(BackgroundTabLoader::concurrent_loads_for(64), 4u);
}
