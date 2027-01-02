/*
 * Copyright (c) 2027-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/HashMap.h>
#include <AK/Vector.h>
#include <LibCore/EventLoop.h>
#include <LibTest/TestCase.h>
#include <LibWebView/LocationSource.h>

namespace {

struct System {
    HashMap<u64, Core::GeolocationProvider::SuccessCallback> listeners;
    u64 next_id { 100 };
    size_t created { 0 };
};

class FakeProvider final : public Core::GeolocationProvider {
public:
    AK_ALLOC_WITH_KMALLOC;

    explicit FakeProvider(System& system)
        : m_system(system)
    {
        ++system.created;
    }

    virtual ErrorOr<RequestId, Core::GeolocationError> request_current_position(SuccessCallback on_success, ErrorCallback) override
    {
        m_system.listeners.set(m_system.next_id, move(on_success));
        return m_system.next_id++;
    }
    virtual void cancel_current_position_request(RequestId id) override { m_system.listeners.remove(id); }
    virtual ErrorOr<WatchId, Core::GeolocationError> start_watching_position(SuccessCallback on_success, ErrorCallback on_error) override
    {
        return request_current_position(move(on_success), move(on_error));
    }
    virtual void stop_watching_position(WatchId id) override { m_system.listeners.remove(id); }
    virtual Core::GeolocationAuthorization authorization() const override { return Core::GeolocationAuthorization::Denied; }

private:
    System& m_system;
};

WebView::LocationSource::CreateSystemProvider provider_for(System& system)
{
    return [&system]() -> ErrorOr<NonnullOwnPtr<Core::GeolocationProvider>> { return make<FakeProvider>(system); };
}

}

TEST_CASE(own_locations_are_checked)
{
    auto location = WebView::parse_own_location("52.51628,13.37771"sv);
    EXPECT(location.has_value());
    EXPECT_EQ(location->latitude, 52.51628);
    EXPECT_EQ(location->longitude, 13.37771);
    EXPECT(location->accuracy > 0);
    EXPECT(WebView::parse_own_location("-90,-180"sv).has_value());

    for (auto invalid : { ""sv, "52.5"sv, "52.5,"sv, "90.1,0"sv, "0,180.5"sv, "nan,0"sv, "0,inf"sv, "1,2,3"sv, "a,b"sv })
        EXPECT(!WebView::parse_own_location(invalid).has_value());
}

TEST_CASE(the_own_location_answers_without_the_system)
{
    Core::EventLoop loop;
    System system;
    WebView::LocationSource source { WebView::parse_own_location("52.5,13.25"sv), provider_for(system) };
    Vector<double> answers;
    (void)source.request_current_position([&](auto position) { answers.append(position.latitude); }, [](auto) { FAIL("No error expected"); });
    EXPECT(answers.is_empty());
    loop.pump(Core::EventLoop::WaitMode::PollForEvents);
    EXPECT_EQ(answers, Vector<double> { 52.5 });
    EXPECT_EQ(system.created, 0u);
    EXPECT(source.authorization() == Core::GeolocationAuthorization::Unknown);
}

TEST_CASE(a_watch_follows_a_change_of_the_source)
{
    Core::EventLoop loop;
    System system;
    WebView::LocationSource source { {}, provider_for(system) };
    EXPECT(source.authorization() == Core::GeolocationAuthorization::Denied);

    Vector<double> answers;
    auto watch = MUST(source.start_watching_position([&](auto position) { answers.append(position.latitude); }, [](auto) {}));
    EXPECT_EQ(system.listeners.size(), 1u);

    source.set_own_location(WebView::parse_own_location("52.5,13.25"sv));
    loop.pump(Core::EventLoop::WaitMode::PollForEvents);
    EXPECT_EQ(answers, Vector<double> { 52.5 });
    EXPECT(system.listeners.is_empty());

    source.set_own_location({});
    EXPECT_EQ(system.listeners.size(), 1u);
    system.listeners.begin()->value({ .latitude = 48.0, .longitude = 8.0, .accuracy = 30.0, .altitude = {}, .altitude_accuracy = {}, .heading = {}, .speed = {} });
    EXPECT_EQ(answers, (Vector<double> { 52.5, 48.0 }));

    source.stop_watching_position(watch);
    EXPECT(system.listeners.is_empty());
}

TEST_CASE(a_cancelled_request_hears_nothing)
{
    Core::EventLoop loop;
    System system;
    WebView::LocationSource source { WebView::parse_own_location("52.5,13.25"sv), provider_for(system) };
    auto request = MUST(source.request_current_position([](auto) { FAIL("The request was cancelled"); }, [](auto) { FAIL("The request was cancelled"); }));
    source.cancel_current_position_request(request);
    loop.pump(Core::EventLoop::WaitMode::PollForEvents);
}
