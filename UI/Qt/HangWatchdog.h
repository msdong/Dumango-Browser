/*
 * Copyright (c) 2026, Dumango Browser contributors
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <QObject>

namespace Ladybird {

// Notes in the log when the window stops answering for seconds, with what it was doing and how loaded the system was.
// A hang that the desktop reports as "not responding" can then be told apart from a system that stalled as a whole.
class HangWatchdog final : public QObject {
public:
    static void start(QObject* parent);

    // What the window is busy with, for the note on a hang. The text must outlive the scope, as string literals do.
    class Activity {
    public:
        explicit Activity(char const* description);
        ~Activity();

    private:
        char const* m_previous { nullptr };
    };

private:
    explicit HangWatchdog(QObject* parent);
};

}
