/*
 * Copyright (c) 2026, Dumango Browser contributors
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <QObject>

namespace Ladybird {

// Once the user has left the browser for a while, the window process gives back the memory its allocators hold free.
// Qt allocates with the C library, which keeps what it frees, so a long session leaves tens of megabytes behind that the
// system would swap out.
class InactiveMemoryRelease final : public QObject {
public:
    static void start(QObject* parent);

private:
    explicit InactiveMemoryRelease(QObject* parent);
};

}
