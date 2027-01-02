/*
 * Copyright (c) 2026, Jelle Raaijmakers <jelle@ladybird.org>
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/Platform.h>
#include <UI/Qt/GeolocationProviderQt.h>
#include <UI/Qt/GeolocationSourceThread.h>

#include <QGeoCoordinate>

namespace Ladybird {

// The longest a page that set no limit of its own waits for a position.
static constexpr int REQUEST_TIMEOUT_MS = 120'000;

// How long a watch rests after its source failed, so a source that keeps failing isn't restarted without a pause.
static constexpr int RESTART_DELAY_MS = 2'000;

static QGeoPositionInfoSource* create_default_source()
{
    return QGeoPositionInfoSource::createDefaultSource(nullptr);
}

ErrorOr<NonnullOwnPtr<GeolocationProviderQt>> GeolocationProviderQt::create()
{
#if defined(AK_OS_WINDOWS)
    // NB: This also loads Qt's list of sources before the sources' thread uses it.
    if (QGeoPositionInfoSource::availableSources().isEmpty())
        return Error::from_string_literal("Qt Positioning does not have an available geolocation source");
    // NB: Qt's Windows source may be started again after a stop, and its callbacks come from other threads, so it is kept.
    auto provider = make<GeolocationProviderQt>([] { return new GeolocationSourceThread(create_default_source); }, RestartsSource::Yes);
#else
    // NB: Qt's GeoClue source deletes its connection once GeoClue confirms a stop, even if it was started again
    //     meanwhile. It then never answers, or crashes on the deleted connection.
    auto provider = make<GeolocationProviderQt>(create_default_source, RestartsSource::No);
#endif
    if (!provider->ensure_source())
        return Error::from_string_literal("Qt Positioning does not have an available geolocation source");
    return provider;
}

GeolocationProviderQt::GeolocationProviderQt(CreateSource create_source, RestartsSource restarts_source)
    : m_create_source(move(create_source))
    , m_restarts_source(restarts_source)
{
    m_request_timer.setSingleShot(true);
    m_request_timer.setInterval(REQUEST_TIMEOUT_MS);
    connect(&m_request_timer, &QTimer::timeout, this, [this] { did_error(QGeoPositionInfoSource::UpdateTimeoutError); });

    m_restart_timer.setSingleShot(true);
    m_restart_timer.setInterval(RESTART_DELAY_MS);
    connect(&m_restart_timer, &QTimer::timeout, this, [this] {
        if (has_listeners())
            start_source();
    });
}

bool GeolocationProviderQt::ensure_source()
{
    if (m_source)
        return true;

    m_source = m_create_source();
    if (!m_source)
        return false;

    m_source->setParent(this);
    // NB: Some sources answer from inside startUpdates(): Qt's Windows source reports a refused access right there. The
    //     answer then arrived before the caller knew the id of its request, and was lost, so the page waited until its
    //     own timeout. Queued, every answer comes after the request is known.
    connect(m_source, &QGeoPositionInfoSource::positionUpdated, this, &GeolocationProviderQt::did_update_position, Qt::QueuedConnection);
    connect(m_source, &QGeoPositionInfoSource::errorOccurred, this, &GeolocationProviderQt::did_error, Qt::QueuedConnection);
    return true;
}

// NB: Single requests are served by running updates as well. requestUpdate() keeps a timer that outlives a cancelled or
//     failed request, and ignores every further request until it ends.
void GeolocationProviderQt::start_source()
{
    if (m_is_running)
        return;
    m_restart_timer.stop();

    if (!ensure_source()) {
        QMetaObject::invokeMethod(this, [this] { did_error(QGeoPositionInfoSource::UnknownSourceError); }, Qt::QueuedConnection);
        return;
    }

    m_is_running = true;
    m_running_since = QDateTime::currentDateTimeUtc();
    m_source->startUpdates();
}

void GeolocationProviderQt::stop_source()
{
    m_restart_timer.stop();
    m_last_coordinates.clear();
    if (!m_source)
        return;

    if (m_is_running)
        m_source->stopUpdates();
    m_is_running = false;

    if (m_restarts_source == RestartsSource::No)
        drop_source();
}

void GeolocationProviderQt::drop_source()
{
    if (!m_source)
        return;
    m_source->disconnect(this);
    m_source->deleteLater();
    m_source = nullptr;
    m_is_running = false;
}

void GeolocationProviderQt::stop_source_if_unused()
{
    if (m_current_position_requests.is_empty())
        m_request_timer.stop();
    if (!has_listeners())
        stop_source();
}

Core::GeolocationCoordinates GeolocationProviderQt::coordinates_from_position(QGeoPositionInfo const& position)
{
    auto coordinate = position.coordinate();

    Core::GeolocationCoordinates coordinates;
    coordinates.latitude = coordinate.latitude();
    coordinates.longitude = coordinate.longitude();
    coordinates.accuracy = position.hasAttribute(QGeoPositionInfo::HorizontalAccuracy)
        ? position.attribute(QGeoPositionInfo::HorizontalAccuracy)
        : 0.0;

    if (coordinate.type() == QGeoCoordinate::Coordinate3D)
        coordinates.altitude = coordinate.altitude();
    if (position.hasAttribute(QGeoPositionInfo::VerticalAccuracy))
        coordinates.altitude_accuracy = position.attribute(QGeoPositionInfo::VerticalAccuracy);
    if (position.hasAttribute(QGeoPositionInfo::GroundSpeed))
        coordinates.speed = position.attribute(QGeoPositionInfo::GroundSpeed);
    if (position.hasAttribute(QGeoPositionInfo::Direction))
        coordinates.heading = position.attribute(QGeoPositionInfo::Direction);

    return coordinates;
}

Core::GeolocationError GeolocationProviderQt::error_from_positioning_error(QGeoPositionInfoSource::Error error)
{
    switch (error) {
    case QGeoPositionInfoSource::AccessError:
        return {
            .type = Core::GeolocationError::Type::PermissionDenied,
            .message = "Location services are not authorized"_string,
        };
    case QGeoPositionInfoSource::UpdateTimeoutError:
        return {
            .type = Core::GeolocationError::Type::Timeout,
            .message = "Location acquisition timed out"_string,
        };
    case QGeoPositionInfoSource::ClosedError:
    case QGeoPositionInfoSource::UnknownSourceError:
    case QGeoPositionInfoSource::NoError:
        return {
            .type = Core::GeolocationError::Type::PositionUnavailable,
            .message = "Location acquisition failed"_string,
        };
    }

    VERIFY_NOT_REACHED();
}

ErrorOr<Core::GeolocationProvider::RequestId, Core::GeolocationError> GeolocationProviderQt::request_current_position(SuccessCallback on_success, ErrorCallback on_error)
{
    auto request_id = m_next_request_id++;
    if (m_current_position_requests.is_empty())
        m_request_timer.start();
    m_current_position_requests.set(request_id, PositionRequest { move(on_success), move(on_error) });
    start_source();

    // NB: A source that is running only reports changes, so whoever joins it is told the position it has by now. That
    //     position is current: the source would have reported a newer one.
    if (m_last_coordinates.has_value()) {
        QMetaObject::invokeMethod(this, [this, request_id] {
            if (!m_last_coordinates.has_value())
                return;
            if (auto request = m_current_position_requests.take(request_id); request.has_value())
                request->on_success(*m_last_coordinates);
            stop_source_if_unused(); }, Qt::QueuedConnection);
    }

    return request_id;
}

void GeolocationProviderQt::cancel_current_position_request(RequestId request_id)
{
    m_current_position_requests.remove(request_id);
    stop_source_if_unused();
}

ErrorOr<Core::GeolocationProvider::WatchId, Core::GeolocationError> GeolocationProviderQt::start_watching_position(SuccessCallback on_success, ErrorCallback on_error)
{
    auto watch_id = m_next_watch_id++;
    m_watchers.set(watch_id, make_ref_counted<Watcher>(PositionRequest { move(on_success), move(on_error) }));
    start_source();

    if (m_last_coordinates.has_value()) {
        QMetaObject::invokeMethod(this, [this, watch_id] {
            if (!m_last_coordinates.has_value())
                return;
            if (auto watcher = m_watchers.get(watch_id); watcher.has_value())
                NonnullRefPtr { **watcher }->request.on_success(*m_last_coordinates); }, Qt::QueuedConnection);
    }

    return watch_id;
}

void GeolocationProviderQt::stop_watching_position(WatchId watch_id)
{
    m_watchers.remove(watch_id);
    stop_source_if_unused();
}

void GeolocationProviderQt::did_update_position(QGeoPositionInfo const& position)
{
    // NB: A queued position may arrive after the source was stopped.
    if (!m_is_running || !position.isValid())
        return;

    // NB: On start, Qt's GeoClue source first repeats the position of an earlier run, which it reads from a file without
    //     its accuracy. The computer may be elsewhere by now.
    if (!position.hasAttribute(QGeoPositionInfo::HorizontalAccuracy) && position.timestamp() < m_running_since)
        return;

    auto coordinates = coordinates_from_position(position);
    m_last_coordinates = coordinates;

    auto current_position_requests = move(m_current_position_requests);
    for (auto& request : current_position_requests)
        request.value.on_success(coordinates);

    for (auto watch_id : m_watchers.keys()) {
        if (auto watcher = m_watchers.get(watch_id); watcher.has_value())
            NonnullRefPtr { **watcher }->request.on_success(coordinates);
    }

    stop_source_if_unused();
}

void GeolocationProviderQt::did_error(QGeoPositionInfoSource::Error error)
{
    if (error == QGeoPositionInfoSource::NoError)
        return;

    auto geolocation_error = error_from_positioning_error(error);
    auto current_position_requests = move(m_current_position_requests);
    m_request_timer.stop();

    HashMap<WatchId, NonnullRefPtr<Watcher>> failed_watchers;
    if (error != QGeoPositionInfoSource::UpdateTimeoutError) {
        // NB: A source that failed stays in its error state, so the next request or watch gets a new one.
        m_last_coordinates.clear();
        drop_source();
        for (auto const& watcher : m_watchers)
            failed_watchers.set(watcher.key, watcher.value);
        // A refused watch ends. Any other goes on, as the source may recover.
        if (geolocation_error.type == Core::GeolocationError::Type::PermissionDenied)
            m_watchers.clear();
        else if (!m_watchers.is_empty())
            m_restart_timer.start();
    }

    for (auto& request : current_position_requests)
        request.value.on_error(geolocation_error);
    for (auto const& watcher : failed_watchers)
        watcher.value->request.on_error(geolocation_error);

    stop_source_if_unused();
}

static ErrorOr<NonnullOwnPtr<Core::GeolocationProvider>> create_geolocation_provider_qt()
{
    return GeolocationProviderQt::create();
}

static bool is_qt_geolocation_available()
{
    return !QGeoPositionInfoSource::availableSources().isEmpty();
}

void install_qt_geolocation_provider()
{
    Core::GeolocationProvider::set_provider_functions(create_geolocation_provider_qt, is_qt_geolocation_available);
}

}
