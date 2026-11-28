/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/Function.h>
#include <AK/Vector.h>

#include <QDialog>
#include <QString>

namespace Ladybird {

// The answer to a check for updates: a round, softly colored symbol that says how it went at a glance, a title, a line
// of explanation, the installed and the new version, and the buttons.
class UpdateDialog final : public QDialog {
public:
    enum class Kind {
        UpToDate,
        UpdateAvailable,
        Information,
        Failed,
    };

    struct Button {
        QString text;
        bool primary { false };
        Function<void()> on_click;
    };

    static void show(QWidget* parent, Kind, QString const& title, QString const& text, QString const& versions, Vector<Button>);

private:
    UpdateDialog(QWidget* parent, Kind, QString const& title, QString const& text, QString const& versions, Vector<Button>);
};

}
