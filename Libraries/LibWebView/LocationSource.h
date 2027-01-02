/*
 * Copyright (c) 2027-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/Function.h>
#include <AK/HashMap.h>
#include <AK/NonnullRefPtr.h>
#include <AK/Optional.h>
#include <AK/OwnPtr.h>
#include <AK/RefCounted.h>
#include <AK/StringView.h>
#include <AK/Weakable.h>
#include <LibCore/GeolocationProvider.h>
#include <LibWebView/Forward.h>

namespace WebView {

// A place the user chose in the settings, as "latitude,longitude" in degrees.
WEBVIEW_API Optional<Core::GeolocationCoordinates> parse_own_location(StringView);
WEBVIEW_API Optional<Core::GeolocationCoordinates> own_location_from_settings();

// Answers sites that may use the location: with the place the user chose, or else with what the system finds.
class WEBVIEW_API LocationSource final
    : public Core::GeolocationProvider
    , public Weakable<LocationSource> {
public:
    AK_ALLOC_WITH_KMALLOC;

    using CreateSystemProvider = Function<ErrorOr<NonnullOwnPtr<Core::GeolocationProvider>>()>;

    LocationSource(Optional<Core::GeolocationCoordinates> own_location, CreateSystemProvider);

    // Whoever is waiting for a position, or watching it, goes on with the new source.
    void set_own_location(Optional<Core::GeolocationCoordinates>);

    virtual ErrorOr<RequestId, Core::GeolocationError> request_current_position(SuccessCallback, ErrorCallback) override;
    virtual void cancel_current_position_request(RequestId) override;
    virtual ErrorOr<WatchId, Core::GeolocationError> start_watching_position(SuccessCallback, ErrorCallback) override;
    virtual void stop_watching_position(WatchId) override;
    virtual Core::GeolocationAuthorization authorization() const override;

private:
    struct Listener : public RefCounted<Listener> {
        AK_ALLOC_WITH_KMALLOC;

        Listener(SuccessCallback on_success, ErrorCallback on_error, bool is_watch)
            : on_success(move(on_success))
            , on_error(move(on_error))
            , is_watch(is_watch)
        {
        }

        SuccessCallback on_success;
        ErrorCallback on_error;
        bool is_watch { false };
        Optional<u64> system_id;
    };

    u64 add_listener(SuccessCallback, ErrorCallback, bool is_watch);
    void remove_listener(u64 id);
    void attach(u64 id, Listener&);
    void detach(Listener&);
    void did_get_position(u64 id, Core::GeolocationCoordinates const&);
    void did_get_error(u64 id, Core::GeolocationError const&);
    Core::GeolocationProvider* ensure_system_provider();

    Optional<Core::GeolocationCoordinates> m_own_location;
    CreateSystemProvider m_create_system_provider;
    OwnPtr<Core::GeolocationProvider> m_system_provider;
    HashMap<u64, NonnullRefPtr<Listener>> m_listeners;
    u64 m_next_id { 1 };
};

}
