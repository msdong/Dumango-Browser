/*
 * Copyright (c) 2027-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/Atomic.h>
#include <AK/Function.h>

#include <QGeoPositionInfoSource>

namespace Ladybird {

// The part of GeolocationSourceThread that lives in the sources' own thread.
class GeolocationSourceWorker final : public QObject {
    Q_OBJECT

public:
    using CreateSource = Function<QGeoPositionInfoSource*()>;

    explicit GeolocationSourceWorker(CreateSource create_source)
        : m_create_source(move(create_source))
    {
    }

    // Called from the browser's thread. Each start and each stop makes the run before it outdated.
    u32 begin_run() { return ++m_wanted_run; }

    void start(u32 run);
    void stop();

signals:
    void positionUpdated(QGeoPositionInfo const&);
    void errorOccurred(QGeoPositionInfoSource::Error);

private:
    bool is_outdated() const { return m_run != m_wanted_run; }

    CreateSource m_create_source;
    QGeoPositionInfoSource* m_source { nullptr };
    u32 m_run { 0 };
    Atomic<u32> m_wanted_run { 0 };
};

// Runs a source of positions in a thread of its own. Qt's Windows source waits in startUpdates() until Windows has decided
// whether the browser may know the location. That can take many seconds, in which the whole browser would stand still.
class GeolocationSourceThread final : public QGeoPositionInfoSource {
    Q_OBJECT

public:
    // The function is called in the sources' thread.
    explicit GeolocationSourceThread(GeolocationSourceWorker::CreateSource);
    virtual ~GeolocationSourceThread() override;

    virtual QGeoPositionInfo lastKnownPosition(bool) const override { return {}; }
    virtual PositioningMethods supportedPositioningMethods() const override { return AllPositioningMethods; }
    virtual int minimumUpdateInterval() const override { return 0; }
    virtual Error error() const override { return NoError; }

    virtual void startUpdates() override;
    virtual void stopUpdates() override;
    virtual void requestUpdate(int timeout) override;

private:
    GeolocationSourceWorker* m_worker { nullptr };
};

}
