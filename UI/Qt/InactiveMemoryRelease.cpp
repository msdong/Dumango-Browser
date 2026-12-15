/*
 * Copyright (c) 2026, Dumango Browser contributors
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/kmalloc.h>
#include <LibCore/Platform/SystemAllocator.h>
#include <UI/Qt/InactiveMemoryRelease.h>

#include <QGuiApplication>
#include <QTimer>

namespace Ladybird {

// A user who switches to another program for a moment usually comes back soon. Releasing memory costs little, but what
// the window needs again afterwards comes back with page faults.
static constexpr int milliseconds_inactive_before_release = 30'000;

void InactiveMemoryRelease::start(QObject* parent)
{
    static bool started = false;
    if (started)
        return;
    started = true;
    new InactiveMemoryRelease(parent);
}

InactiveMemoryRelease::InactiveMemoryRelease(QObject* parent)
    : QObject(parent)
{
    auto* timer = new QTimer(this);
    timer->setSingleShot(true);
    timer->setInterval(milliseconds_inactive_before_release);
    QObject::connect(timer, &QTimer::timeout, this, [] {
        ak_kmalloc_collect();
        Core::Platform::release_unused_system_allocator_memory();
    });
    QObject::connect(qGuiApp, &QGuiApplication::applicationStateChanged, this, [timer](Qt::ApplicationState state) {
        if (state == Qt::ApplicationActive)
            timer->stop();
        else if (!timer->isActive())
            timer->start();
    });
    if (QGuiApplication::applicationState() != Qt::ApplicationActive)
        timer->start();
}

}
