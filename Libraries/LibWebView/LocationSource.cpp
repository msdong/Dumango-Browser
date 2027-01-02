/*
 * Copyright (c) 2027-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/Math.h>
#include <LibCore/EventLoop.h>
#include <LibWebView/Application.h>
#include <LibWebView/LocationSource.h>
#include <LibWebView/Settings.h>

namespace WebView {

// The user points at a house on a map, which is about this exact.
static constexpr double OWN_LOCATION_ACCURACY_IN_METERS = 20;

Optional<Core::GeolocationCoordinates> parse_own_location(StringView value)
{
    auto parts = value.split_view(',', SplitBehavior::KeepEmpty);
    if (parts.size() != 2)
        return {};
    auto latitude = parts[0].to_number<double>(TrimWhitespace::No);
    auto longitude = parts[1].to_number<double>(TrimWhitespace::No);
    if (!latitude.has_value() || !longitude.has_value())
        return {};
    // NB: Written so that NaN is refused as well.
    if (!(AK::abs(*latitude) <= 90) || !(AK::abs(*longitude) <= 180))
        return {};

    Core::GeolocationCoordinates coordinates;
    coordinates.latitude = *latitude;
    coordinates.longitude = *longitude;
    coordinates.accuracy = OWN_LOCATION_ACCURACY_IN_METERS;
    return coordinates;
}

Optional<Core::GeolocationCoordinates> own_location_from_settings()
{
    auto const& value = Application::settings().config_variable(ConfigVariableID::OwnLocation);
    if (!value.is_string())
        return {};
    return parse_own_location(value.as_string());
}

LocationSource::LocationSource(Optional<Core::GeolocationCoordinates> own_location, CreateSystemProvider create_system_provider)
    : m_own_location(move(own_location))
    , m_create_system_provider(move(create_system_provider))
{
    // NB: Creating it now lets its authorization be known before a site asks.
    if (!m_own_location.has_value())
        (void)ensure_system_provider();
}

Core::GeolocationProvider* LocationSource::ensure_system_provider()
{
    if (m_system_provider)
        return m_system_provider.ptr();

    auto provider = m_create_system_provider();
    if (provider.is_error()) {
        dbgln("Unable to create the geolocation provider: {}", provider.error());
        return nullptr;
    }
    m_system_provider = provider.release_value();
    m_system_provider->on_authorization_change = [this] {
        if (on_authorization_change)
            on_authorization_change();
    };
    return m_system_provider.ptr();
}

Core::GeolocationAuthorization LocationSource::authorization() const
{
    // The user's own place needs no leave of the system.
    if (m_own_location.has_value() || !m_system_provider)
        return Core::GeolocationAuthorization::Unknown;
    return m_system_provider->authorization();
}

void LocationSource::set_own_location(Optional<Core::GeolocationCoordinates> own_location)
{
    for (auto& listener : m_listeners)
        detach(*listener.value);
    m_own_location = move(own_location);
    if (!m_own_location.has_value())
        (void)ensure_system_provider();
    for (auto& listener : m_listeners)
        attach(listener.key, *listener.value);

    if (on_authorization_change)
        on_authorization_change();
}

void LocationSource::attach(u64 id, Listener& listener)
{
    if (m_own_location.has_value()) {
        // NB: Deferred, so that the answer comes after the caller knows the id of its request.
        Core::deferred_invoke([weak_this = make_weak_ptr(), id] {
            if (weak_this && weak_this->m_own_location.has_value())
                weak_this->did_get_position(id, *weak_this->m_own_location);
        });
        return;
    }

    auto fail = [&](Core::GeolocationError error) {
        Core::deferred_invoke([weak_this = make_weak_ptr(), id, error = move(error)] {
            if (weak_this)
                weak_this->did_get_error(id, error);
        });
    };

    auto* provider = ensure_system_provider();
    if (!provider) {
        fail({ Core::GeolocationError::Type::PositionUnavailable, "The location provider is not available"_string });
        return;
    }

    // NB: The system's provider belongs to this object, so its callbacks can't outlive it.
    auto on_success = [this, id](Core::GeolocationCoordinates coordinates) { did_get_position(id, coordinates); };
    auto on_error = [this, id](Core::GeolocationError error) { did_get_error(id, error); };
    auto system_id = listener.is_watch
        ? provider->start_watching_position(move(on_success), move(on_error))
        : provider->request_current_position(move(on_success), move(on_error));
    if (system_id.is_error()) {
        fail(system_id.release_error());
        return;
    }
    listener.system_id = system_id.release_value();
}

void LocationSource::detach(Listener& listener)
{
    auto system_id = listener.system_id;
    listener.system_id.clear();
    if (!system_id.has_value() || !m_system_provider)
        return;
    if (listener.is_watch)
        m_system_provider->stop_watching_position(*system_id);
    else
        m_system_provider->cancel_current_position_request(*system_id);
}

u64 LocationSource::add_listener(SuccessCallback on_success, ErrorCallback on_error, bool is_watch)
{
    auto id = m_next_id++;
    auto listener = make_ref_counted<Listener>(move(on_success), move(on_error), is_watch);
    m_listeners.set(id, listener);
    attach(id, *listener);
    return id;
}

void LocationSource::remove_listener(u64 id)
{
    if (auto listener = m_listeners.take(id); listener.has_value())
        detach(**listener);
}

void LocationSource::did_get_position(u64 id, Core::GeolocationCoordinates const& coordinates)
{
    auto entry = m_listeners.get(id);
    if (!entry.has_value())
        return;
    NonnullRefPtr<Listener> listener = **entry;
    if (!listener->is_watch)
        m_listeners.remove(id);
    listener->on_success(coordinates);
}

void LocationSource::did_get_error(u64 id, Core::GeolocationError const& error)
{
    auto entry = m_listeners.get(id);
    if (!entry.has_value())
        return;
    NonnullRefPtr<Listener> listener = **entry;
    if (!listener->is_watch)
        m_listeners.remove(id);
    listener->on_error(error);
}

ErrorOr<Core::GeolocationProvider::RequestId, Core::GeolocationError> LocationSource::request_current_position(SuccessCallback on_success, ErrorCallback on_error)
{
    return add_listener(move(on_success), move(on_error), false);
}

void LocationSource::cancel_current_position_request(RequestId id)
{
    remove_listener(id);
}

ErrorOr<Core::GeolocationProvider::WatchId, Core::GeolocationError> LocationSource::start_watching_position(SuccessCallback on_success, ErrorCallback on_error)
{
    return add_listener(move(on_success), move(on_error), true);
}

void LocationSource::stop_watching_position(WatchId id)
{
    remove_listener(id);
}

}
