/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <LibTest/TestCase.h>
#include <UI/Qt/GermanTranslator.h>

#include <QAction>
#include <QLineEdit>
#include <QMenu>

TEST_CASE(the_context_menu_of_a_text_field_is_german)
{
    Ladybird::install_german_translations();
    QLineEdit line_edit;
    line_edit.setText("Text");
    auto* menu = line_edit.createStandardContextMenu();
    QStringList texts;
    for (auto* action : menu->actions()) {
        if (!action->isSeparator())
            texts.append(action->text().section('\t', 0, 0).remove('&'));
    }
    delete menu;
    EXPECT(texts.contains("Kopieren"));
    EXPECT(texts.contains("Einfügen"));
    EXPECT(texts.contains("Alles auswählen"));
    EXPECT(!texts.contains("Copy"));
    EXPECT(!texts.contains("Select All"));
}
