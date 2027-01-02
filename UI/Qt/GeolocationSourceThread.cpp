/*
 * Copyright (c) 2027-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <UI/Qt/GeolocationSourceThread.h>

#include <QCoreApplication>
#include <QThread>

namespace Ladybird {

static QThread& thread_of_sources()
{
    // NB: Never deleted, and not waited for when the browser ends: the thread may be waiting for the system just then.
    static QThread* thread = [] {
        auto* thread = new QThread;
        thread->setObjectName("Geolocation");
        QObject::connect(QCoreApplication::instance(), &QCoreApplication::aboutToQuit, thread, &QThread::quit, Qt::DirectConnection);
        thread->start();
        return thread;
    }();
    return *thread;
}

void GeolocationSourceWorker::start(u32 run)
{
    m_run = run;
    // NB: The page may have given up while an earlier run was still waiting for the system.
    if (is_outdated())
        return;

    if (!m_source) {
        m_source = m_create_source();
        if (!m_source) {
            emit errorOccurred(QGeoPositionInfoSource::UnknownSourceError);
            return;
        }
        m_source->setParent(this);
        connect(m_source, &QGeoPositionInfoSource::positionUpdated, this, [this](QGeoPositionInfo const& position) {
            if (!is_outdated())
                emit positionUpdated(position);
        });
        connect(m_source, &QGeoPositionInfoSource::errorOccurred, this, [this](QGeoPositionInfoSource::Error error) {
            if (!is_outdated())
                emit errorOccurred(error);
        });
    }
    m_source->startUpdates();
}

void GeolocationSourceWorker::stop()
{
    if (m_source)
        m_source->stopUpdates();
}

GeolocationSourceThread::GeolocationSourceThread(GeolocationSourceWorker::CreateSource create_source)
    : QGeoPositionInfoSource(nullptr)
    , m_worker(new GeolocationSourceWorker(move(create_source)))
{
    qRegisterMetaType<QGeoPositionInfo>();
    qRegisterMetaType<QGeoPositionInfoSource::Error>();

    m_worker->moveToThread(&thread_of_sources());
    connect(m_worker, &GeolocationSourceWorker::positionUpdated, this, &QGeoPositionInfoSource::positionUpdated, Qt::QueuedConnection);
    connect(m_worker, &GeolocationSourceWorker::errorOccurred, this, &QGeoPositionInfoSource::errorOccurred, Qt::QueuedConnection);
}

GeolocationSourceThread::~GeolocationSourceThread()
{
    m_worker->disconnect(this);
    m_worker->begin_run();
    // NB: Its source ends with it, in the thread that created it.
    m_worker->deleteLater();
}

void GeolocationSourceThread::startUpdates()
{
    QMetaObject::invokeMethod(m_worker, [worker = m_worker, run = m_worker->begin_run()] { worker->start(run); }, Qt::QueuedConnection);
}

void GeolocationSourceThread::stopUpdates()
{
    m_worker->begin_run();
    QMetaObject::invokeMethod(m_worker, [worker = m_worker] { worker->stop(); }, Qt::QueuedConnection);
}

void GeolocationSourceThread::requestUpdate(int)
{
    // GeolocationProviderQt serves single requests by running updates.
    emit errorOccurred(UnknownSourceError);
}

}
