/*
 * Copyright (c) 2026, Jelle Raaijmakers <jelle@ladybird.org>
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/Function.h>
#include <AK/HashMap.h>
#include <AK/NonnullRefPtr.h>
#include <AK/Optional.h>
#include <AK/RefCounted.h>
#include <LibCore/GeolocationProvider.h>
#include <QDateTime>
#include <QGeoPositionInfo>
#include <QGeoPositionInfoSource>
#include <QObject>
#include <QTimer>

namespace Ladybird {

class GeolocationProviderQt final
    : public QObject
    , public Core::GeolocationProvider {
    Q_OBJECT

public:
    AK_ALLOC_WITH_KMALLOC;

    using CreateSource = Function<QGeoPositionInfoSource*()>;

    static ErrorOr<NonnullOwnPtr<GeolocationProviderQt>> create();

    enum class RestartsSource : bool {
        No,
        Yes,
    };
    GeolocationProviderQt(CreateSource, RestartsSource);
    virtual ~GeolocationProviderQt() override = default;

    virtual ErrorOr<RequestId, Core::GeolocationError> request_current_position(SuccessCallback, ErrorCallback) override;
    virtual void cancel_current_position_request(RequestId) override;
    virtual ErrorOr<WatchId, Core::GeolocationError> start_watching_position(SuccessCallback, ErrorCallback) override;
    virtual void stop_watching_position(WatchId) override;

private:
    struct PositionRequest {
        SuccessCallback on_success;
        ErrorCallback on_error;
    };

    // Counted, so that a watch may end itself from inside its own callback.
    struct Watcher : public RefCounted<Watcher> {
        AK_ALLOC_WITH_KMALLOC;

        explicit Watcher(PositionRequest request)
            : request(move(request))
        {
        }
        PositionRequest request;
    };

    static Core::GeolocationCoordinates coordinates_from_position(QGeoPositionInfo const&);
    static Core::GeolocationError error_from_positioning_error(QGeoPositionInfoSource::Error);

    void did_update_position(QGeoPositionInfo const&);
    void did_error(QGeoPositionInfoSource::Error);
    bool has_listeners() const { return !m_current_position_requests.is_empty() || !m_watchers.is_empty(); }
    bool ensure_source();
    void start_source();
    void stop_source();
    void stop_source_if_unused();
    void drop_source();

    CreateSource m_create_source;
    RestartsSource m_restarts_source { RestartsSource::No };
    QGeoPositionInfoSource* m_source { nullptr };
    HashMap<RequestId, PositionRequest> m_current_position_requests;
    HashMap<WatchId, NonnullRefPtr<Watcher>> m_watchers;
    Optional<Core::GeolocationCoordinates> m_last_coordinates;
    QDateTime m_running_since;
    QTimer m_request_timer;
    QTimer m_restart_timer;
    bool m_is_running { false };
    RequestId m_next_request_id { 1 };
    WatchId m_next_watch_id { 1 };
};

void install_qt_geolocation_provider();

}
