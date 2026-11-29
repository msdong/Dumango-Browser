/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/Base64.h>
#include <AK/HashMap.h>
#include <AK/StringBuilder.h>
#include <AK/Time.h>
#include <LibCore/Environment.h>
#include <LibCore/EventLoop.h>
#include <LibHTTP/HeaderList.h>
#include <LibRequests/Request.h>
#include <LibRequests/RequestClient.h>
#include <LibURL/Parser.h>
#include <LibWebCommon/Loader/UserAgent.h>
#include <LibWebView/Application.h>
#include <LibWebView/NewTabServices.h>

namespace WebView::NewTabServices {

using FetchCallback = Function<void(Optional<ByteBuffer> body, ByteString content_type)>;

static HashMap<u64, NonnullRefPtr<Requests::Request>>& requests_in_flight()
{
    static HashMap<u64, NonnullRefPtr<Requests::Request>> requests;
    return requests;
}

// NB: RequestServer leaves redirects to its client, so a few are followed here, and only to the web.
static void fetch(URL::URL const& url, size_t max_size, FetchCallback callback, int redirects_left = 5)
{
    static u64 next_request_id = 0;

    auto client = Application::request_server_client();
    if (client.is_error() || !url.scheme().is_one_of("http"sv, "https"sv)) {
        callback({}, {});
        return;
    }
    auto headers = HTTP::HeaderList::create();
    headers->set({ "User-Agent"sv, Web::default_user_agent });
    auto request = client.value()->start_request("GET"sv, url, {}, *headers, {}, HTTP::CacheMode::NoStore, HTTP::Cookie::IncludeCredentials::No);
    if (!request) {
        callback({}, {});
        return;
    }
    auto request_id = next_request_id++;
    requests_in_flight().set(request_id, *request);
    request->set_buffered_request_finished_callback([request_id, url, max_size, redirects_left, callback = move(callback)](u64, Requests::RequestTimingInfo const&, Optional<Requests::NetworkError> const& network_error, NonnullRefPtr<HTTP::HeaderList> response_headers, Optional<u32> response_code, Optional<String>, Requests::CacheState, Core::ImmutableBytes payload) mutable {
        Core::deferred_invoke([request_id] { requests_in_flight().remove(request_id); });
        if (network_error.has_value() || !response_code.has_value()) {
            callback({}, {});
            return;
        }
        if (first_is_one_of(*response_code, 301u, 302u, 303u, 307u, 308u)) {
            auto location = response_headers->get("Location"sv);
            auto target = location.has_value() ? URL::Parser::basic_parse(*location, url) : Optional<URL::URL> {};
            if (redirects_left == 0 || !target.has_value()) {
                callback({}, {});
                return;
            }
            fetch(*target, max_size, move(callback), redirects_left - 1);
            return;
        }
        if (*response_code != 200u || payload.bytes().size() > max_size) {
            callback({}, {});
            return;
        }
        auto body = ByteBuffer::copy(payload.bytes());
        if (body.is_error()) {
            callback({}, {});
            return;
        }
        callback(body.release_value(), response_headers->get("Content-Type"sv).value_or({}));
    });
}

static Optional<StringView> attribute(StringView tag, StringView lowercase_tag, StringView name)
{
    size_t offset = 0;
    while (true) {
        auto found = lowercase_tag.find(name, offset);
        if (!found.has_value())
            return {};
        offset = *found + name.length();
        // The name must stand on its own, as in rel= and not in data-rel=.
        if (*found > 0 && !is_ascii_space(lowercase_tag[*found - 1]))
            continue;
        auto rest = lowercase_tag.substring_view(offset).trim_whitespace(TrimMode::Left);
        if (!rest.starts_with('='))
            continue;
        auto value_start = lowercase_tag.length() - rest.length() + 1;
        while (value_start < tag.length() && is_ascii_space(tag[value_start]))
            ++value_start;
        if (value_start >= tag.length())
            return {};
        auto quote = tag[value_start];
        if (quote == '"' || quote == '\'') {
            auto end = tag.find(quote, value_start + 1);
            if (!end.has_value())
                return {};
            return tag.substring_view(value_start + 1, *end - value_start - 1);
        }
        auto end = value_start;
        while (end < tag.length() && !is_ascii_space(tag[end]) && tag[end] != '>')
            ++end;
        return tag.substring_view(value_start, end - value_start);
    }
}

Optional<URL::URL> best_icon_url(StringView html, URL::URL const& page_url)
{
    auto lowercase = html.to_ascii_lowercase_string();
    StringView lowercase_html = lowercase;
    auto head_end = lowercase_html.find("</head"sv).value_or(lowercase_html.length());

    Optional<URL::URL> best;
    int best_score = -1;
    size_t offset = 0;
    while (offset < head_end) {
        auto start = lowercase_html.find("<link"sv, offset);
        if (!start.has_value() || *start >= head_end)
            break;
        auto end = lowercase_html.find('>', *start);
        if (!end.has_value())
            break;
        offset = *end + 1;
        auto tag = html.substring_view(*start, *end - *start);
        auto lowercase_tag = lowercase_html.substring_view(*start, *end - *start);

        auto rel = attribute(tag, lowercase_tag, "rel"sv);
        auto href = attribute(tag, lowercase_tag, "href"sv);
        if (!rel.has_value() || !href.has_value() || href->is_empty())
            continue;
        auto rel_lower = rel->to_ascii_lowercase_string();
        auto is_touch_icon = rel_lower.contains("apple-touch-icon"sv);
        auto is_icon = is_touch_icon || rel_lower.bytes_as_string_view().split_view(" "sv).contains_slow("icon"sv);
        if (!is_icon)
            continue;

        int size = 16;
        if (auto sizes = attribute(tag, lowercase_tag, "sizes"sv); sizes.has_value()) {
            if (sizes->equals_ignoring_ascii_case("any"sv))
                size = 512;
            else if (auto width = sizes->split_view('x').first().to_number<int>(); width.has_value())
                size = *width;
        }
        if (auto type = attribute(tag, lowercase_tag, "type"sv); (type.has_value() && type->contains("svg"sv)) || href->ends_with(".svg"sv, CaseSensitivity::CaseInsensitive))
            size = max(size, 512);
        else if (is_touch_icon)
            size = max(size, 180);

        auto score = size + (is_touch_icon ? 1 : 0);
        if (score <= best_score)
            continue;
        if (auto url = URL::Parser::basic_parse(*href, page_url); url.has_value() && url->scheme().is_one_of("http"sv, "https"sv)) {
            best = url.release_value();
            best_score = score;
        }
    }
    return best;
}

static Optional<String> data_url_for_icon(ByteBuffer const& body, ByteString const& content_type, URL::URL const& url)
{
    if (body.is_empty())
        return {};
    auto type = content_type.view().find(';').has_value() ? content_type.view().substring_view(0, *content_type.view().find(';')).trim_whitespace() : content_type.view().trim_whitespace();
    if (!type.starts_with("image/"sv, CaseSensitivity::CaseInsensitive)) {
        // Servers often send an icon file without a type, or as a download.
        auto path = url.serialize_path();
        if (path.ends_with(".ico"sv, CaseSensitivity::CaseInsensitive))
            type = "image/x-icon"sv;
        else if (path.ends_with(".png"sv, CaseSensitivity::CaseInsensitive))
            type = "image/png"sv;
        else if (path.ends_with(".svg"sv, CaseSensitivity::CaseInsensitive))
            type = "image/svg+xml"sv;
        else
            return {};
    }
    auto encoded = encode_base64(body.bytes());
    if (encoded.is_error())
        return {};
    return MUST(String::formatted("data:{};base64,{}", type.to_ascii_lowercase_string(), encoded.value()));
}

struct CachedIcon {
    Optional<String> data_url;
    MonotonicTime fetched_at;
};

static HashMap<String, CachedIcon>& icon_cache()
{
    static HashMap<String, CachedIcon> cache;
    return cache;
}

static constexpr size_t MAX_PAGE_SIZE = 2 * MiB;
static constexpr size_t MAX_ICON_SIZE = 512 * KiB;

static void fetch_icon_file(URL::URL const& icon_url, Function<void(Optional<String>)> callback)
{
    fetch(icon_url, MAX_ICON_SIZE, [icon_url, callback = move(callback)](Optional<ByteBuffer> body, ByteString content_type) mutable {
        callback(body.has_value() ? data_url_for_icon(*body, content_type, icon_url) : Optional<String> {});
    });
}

void fetch_site_icon(URL::URL const& site, Function<void(Optional<String>)> callback)
{
    if (!site.scheme().is_one_of("http"sv, "https"sv) || !site.host().has_value()) {
        callback({});
        return;
    }
    // The logo is fetched again once a while has passed, so a site's new logo shows up soon.
    auto origin = site.origin().serialize();
    if (auto cached = icon_cache().get(origin); cached.has_value() && MonotonicTime::now() - cached->fetched_at < AK::Duration::from_seconds(30 * 60)) {
        callback(cached->data_url);
        return;
    }
    auto remember = [origin](Optional<String> data_url) {
        icon_cache().set(origin, { data_url, MonotonicTime::now() });
    };

    auto page_url = URL::Parser::basic_parse(MUST(String::formatted("{}/", origin))).value_or(site);
    fetch(page_url, MAX_PAGE_SIZE, [page_url, remember = move(remember), callback = move(callback)](Optional<ByteBuffer> body, ByteString) mutable {
        auto fallback = URL::Parser::basic_parse("/favicon.ico"sv, page_url);
        auto finish = [remember = move(remember), callback = move(callback)](Optional<String> data_url) mutable {
            remember(data_url);
            callback(move(data_url));
        };
        auto named = body.has_value() ? best_icon_url(StringView { body->bytes() }, page_url) : Optional<URL::URL> {};
        if (!named.has_value()) {
            if (!fallback.has_value())
                return finish({});
            return fetch_icon_file(*fallback, move(finish));
        }
        fetch_icon_file(*named, [fallback, finish = move(finish)](Optional<String> data_url) mutable {
            if (data_url.has_value() || !fallback.has_value())
                return finish(move(data_url));
            fetch_icon_file(*fallback, move(finish));
        });
    });
}

// NB: Tests point the weather at a server of their own.
static String open_meteo_url(StringView default_host, StringView path_and_query)
{
    if (auto endpoint = Core::Environment::get("DUMANGO_OPEN_METEO_ENDPOINT"sv); endpoint.has_value())
        return MUST(String::formatted("{}{}", *endpoint, path_and_query));
    return MUST(String::formatted("https://{}{}", default_host, path_and_query));
}

void search_places(String const& query, Function<void(JsonArray)> callback)
{
    auto trimmed = query.bytes_as_string_view().trim_whitespace();
    if (trimmed.length() < 2) {
        callback({});
        return;
    }
    auto url = URL::Parser::basic_parse(open_meteo_url("geocoding-api.open-meteo.com"sv, MUST(String::formatted("/v1/search?name={}&count=6&language=de&format=json", URL::percent_encode(trimmed, URL::PercentEncodeSet::Component)))));
    if (!url.has_value()) {
        callback({});
        return;
    }
    fetch(*url, 256 * KiB, [callback = move(callback)](Optional<ByteBuffer> body, ByteString) mutable {
        JsonArray places;
        if (body.has_value()) {
            if (auto json = JsonValue::from_string(StringView { body->bytes() }); !json.is_error() && json.value().is_object()) {
                if (auto results = json.value().as_object().get_array("results"sv); results.has_value()) {
                    results->for_each([&](JsonValue const& result) {
                        if (!result.is_object())
                            return;
                        auto const& object = result.as_object();
                        auto name = object.get_string("name"sv);
                        auto latitude = object.get_double_with_precision_loss("latitude"sv);
                        auto longitude = object.get_double_with_precision_loss("longitude"sv);
                        if (!name.has_value() || !latitude.has_value() || !longitude.has_value())
                            return;
                        JsonObject place;
                        place.set("name"sv, *name);
                        place.set("latitude"sv, *latitude);
                        place.set("longitude"sv, *longitude);
                        if (auto region = object.get_string("admin1"sv); region.has_value())
                            place.set("region"sv, *region);
                        if (auto country = object.get_string("country"sv); country.has_value())
                            place.set("country"sv, *country);
                        places.must_append(move(place));
                    });
                }
            }
        }
        callback(move(places));
    });
}

struct CachedWeather {
    MonotonicTime fetched_at;
    JsonObject weather;
};

static HashMap<String, CachedWeather>& weather_cache()
{
    static HashMap<String, CachedWeather> cache;
    return cache;
}

static HashMap<String, Vector<Function<void(Optional<JsonObject>)>>>& weather_waiters()
{
    static HashMap<String, Vector<Function<void(Optional<JsonObject>)>>> waiters;
    return waiters;
}

static constexpr auto weather_cache_lifetime = AK::Duration::from_seconds(10 * 60);

void fetch_weather(double latitude, double longitude, WeatherFreshness freshness, Function<void(Optional<JsonObject>)> callback)
{
    if (latitude < -90 || latitude > 90 || longitude < -180 || longitude > 180) {
        callback({});
        return;
    }
    auto place = MUST(String::formatted("{:.4},{:.4}", latitude, longitude));
    if (auto cached = weather_cache().get(place); freshness == WeatherFreshness::MayBeCached && cached.has_value() && MonotonicTime::now() - cached->fetched_at < weather_cache_lifetime) {
        callback(cached->weather);
        return;
    }
    // NB: A fetch for the place that is already on its way answers this one too.
    if (auto waiters = weather_waiters().find(place); waiters != weather_waiters().end()) {
        waiters->value.append(move(callback));
        return;
    }
    weather_waiters().set(place, {});
    weather_waiters().find(place)->value.append(move(callback));
    callback = [place](Optional<JsonObject> weather) {
        if (weather.has_value())
            weather_cache().set(place, { MonotonicTime::now(), *weather });
        for (auto& waiter : weather_waiters().take(place).value_or({}))
            waiter(weather);
    };
    auto url = URL::Parser::basic_parse(open_meteo_url("api.open-meteo.com"sv, MUST(String::formatted(
        "/v1/forecast?latitude={:.4}&longitude={:.4}&current=temperature_2m,apparent_temperature,relative_humidity_2m,weather_code,is_day,wind_speed_10m&daily=temperature_2m_max,temperature_2m_min&forecast_days=1&timezone=auto&temperature_unit=celsius&wind_speed_unit=kmh",
        latitude, longitude))));
    if (!url.has_value()) {
        callback({});
        return;
    }
    fetch(*url, 256 * KiB, [callback = move(callback)](Optional<ByteBuffer> body, ByteString) mutable {
        if (!body.has_value())
            return callback({});
        auto json = JsonValue::from_string(StringView { body->bytes() });
        if (json.is_error() || !json.value().is_object())
            return callback({});
        auto current = json.value().as_object().get_object("current"sv);
        if (!current.has_value())
            return callback({});
        JsonObject weather;
        for (auto key : { "temperature_2m"sv, "apparent_temperature"sv, "relative_humidity_2m"sv, "weather_code"sv, "is_day"sv, "wind_speed_10m"sv }) {
            if (auto value = current->get_double_with_precision_loss(key); value.has_value())
                weather.set(key, *value);
        }
        if (auto daily = json.value().as_object().get_object("daily"sv); daily.has_value()) {
            for (auto key : { "temperature_2m_max"sv, "temperature_2m_min"sv }) {
                if (auto values = daily->get_array(key); values.has_value() && !values->is_empty() && values->at(0).is_number())
                    weather.set(key, values->at(0).get_double_with_precision_loss().value_or(0));
            }
        }
        if (!weather.has("temperature_2m"sv) || !weather.has("weather_code"sv))
            return callback({});
        callback(move(weather));
    });
}

}
