/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/Function.h>
#include <AK/Vector.h>

#include <QWidget>
#include <QString>

namespace Ladybird {

// The answer to a check for updates: a round, softly colored symbol that says how it went at a glance, a title, a line
// of explanation, the installed and the new version, and the buttons.
class UpdateDialog final {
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
    // Shows at once that the browser is looking for updates; the result replaces it.
    static void show_checking(QWidget* parent);
    static void close_checking();

    // Shows how far the download and installation of an update has come; cancelling stops the download.
    static void show_installing(QWidget* parent, QString const& versions, Function<void()> on_cancel);
    static void set_install_progress(u64 received, u64 total);
    static void set_install_step(QString const& text);
    static void close_installing();
};

}
