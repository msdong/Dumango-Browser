/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/Array.h>
#include <AK/Types.h>

#include <QColor>
#include <QString>

namespace Ladybird {

using TabGroupId = u64;

// The colors a tab group can have, in the order the group editor offers them. They are saved by their number, so new
// colors only ever go at the end.
enum class TabGroupColor : u8 {
    Grey,
    Blue,
    Red,
    Yellow,
    Green,
    Pink,
    Purple,
    Cyan,
    Orange,
};

static constexpr Array ALL_TAB_GROUP_COLORS {
    TabGroupColor::Grey,
    TabGroupColor::Blue,
    TabGroupColor::Red,
    TabGroupColor::Yellow,
    TabGroupColor::Green,
    TabGroupColor::Pink,
    TabGroupColor::Purple,
    TabGroupColor::Cyan,
    TabGroupColor::Orange,
};

TabGroupColor tab_group_color_from_number(u8);
QString tab_group_color_name(TabGroupColor);
// The group's color as the tab strip shows it: deeper on a light strip, lighter on a dark one.
QColor tab_group_color(TabGroupColor, bool dark);
// The color of a group's name on its chip, which is filled with the group's color.
QColor tab_group_chip_text_color(TabGroupColor, bool dark);

struct TabGroup {
    TabGroupId id { 0 };
    QString title;
    TabGroupColor color { TabGroupColor::Blue };
    bool collapsed { false };
};

}
