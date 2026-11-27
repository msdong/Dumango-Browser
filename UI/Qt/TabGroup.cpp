/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <UI/Qt/TabGroup.h>

namespace Ladybird {

TabGroupColor tab_group_color_from_number(u8 number)
{
    if (number < ALL_TAB_GROUP_COLORS.size())
        return ALL_TAB_GROUP_COLORS[number];
    return TabGroupColor::Grey;
}

QString tab_group_color_name(TabGroupColor color)
{
    switch (color) {
    case TabGroupColor::Grey:
        return QStringLiteral("Grau");
    case TabGroupColor::Blue:
        return QStringLiteral("Blau");
    case TabGroupColor::Red:
        return QStringLiteral("Rot");
    case TabGroupColor::Yellow:
        return QStringLiteral("Gelb");
    case TabGroupColor::Green:
        return QStringLiteral("Grün");
    case TabGroupColor::Pink:
        return QStringLiteral("Rosa");
    case TabGroupColor::Purple:
        return QStringLiteral("Lila");
    case TabGroupColor::Cyan:
        return QStringLiteral("Türkis");
    case TabGroupColor::Orange:
        return QStringLiteral("Orange");
    }
    VERIFY_NOT_REACHED();
}

struct TabGroupColorPair {
    QColor light;
    QColor dark;
};

static TabGroupColorPair color_pair(TabGroupColor color)
{
    switch (color) {
    case TabGroupColor::Grey:
        return { QColor(0x5F, 0x63, 0x68), QColor(0xBD, 0xC1, 0xC6) };
    case TabGroupColor::Blue:
        return { QColor(0x1A, 0x73, 0xE8), QColor(0x8A, 0xB4, 0xF8) };
    case TabGroupColor::Red:
        return { QColor(0xD9, 0x30, 0x25), QColor(0xF2, 0x8B, 0x82) };
    case TabGroupColor::Yellow:
        return { QColor(0xF9, 0xAB, 0x00), QColor(0xFD, 0xD6, 0x63) };
    case TabGroupColor::Green:
        return { QColor(0x18, 0x80, 0x38), QColor(0x81, 0xC9, 0x95) };
    case TabGroupColor::Pink:
        return { QColor(0xD0, 0x18, 0x84), QColor(0xFF, 0x8B, 0xCB) };
    case TabGroupColor::Purple:
        return { QColor(0xA1, 0x42, 0xF4), QColor(0xD7, 0xAE, 0xFB) };
    case TabGroupColor::Cyan:
        return { QColor(0x00, 0x7B, 0x83), QColor(0x78, 0xD9, 0xEC) };
    case TabGroupColor::Orange:
        return { QColor(0xC2, 0x5E, 0x00), QColor(0xFC, 0xAD, 0x70) };
    }
    VERIFY_NOT_REACHED();
}

QColor tab_group_color(TabGroupColor color, bool dark)
{
    auto pair = color_pair(color);
    return dark ? pair.dark : pair.light;
}

QColor tab_group_chip_text_color(TabGroupColor color, bool dark)
{
    // NB: Every dark-strip color is light enough for near-black text, and every light-strip color but yellow is deep
    //     enough for white text.
    if (dark || color == TabGroupColor::Yellow)
        return QColor(0x20, 0x21, 0x24);
    return QColor(Qt::white);
}

}
