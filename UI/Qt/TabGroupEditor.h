/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/Function.h>
#include <AK/kmalloc.h>
#include <UI/Qt/TabGroup.h>

#include <QDialog>

class QButtonGroup;
class QLineEdit;

namespace Ladybird {

// Names a tab group and gives it a color. What is typed and picked shows on the group's chip at once.
class TabGroupEditor final : public QDialog {
public:
    AK_ALLOC_WITH_KMALLOC;

    TabGroupEditor(QWidget* parent, TabGroup const&, Function<void(QString const& title, TabGroupColor)> on_change);

private:
    void report_change();

    QLineEdit* m_title { nullptr };
    QButtonGroup* m_colors { nullptr };
    Function<void(QString const&, TabGroupColor)> m_on_change;
};

}
