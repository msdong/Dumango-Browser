/*
 * Copyright (c) 2027-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/Vector.h>
#include <LibTest/TestCase.h>
#include <UI/Qt/GeolocationProviderQt.h>
#include <UI/Qt/GeolocationSourceThread.h>

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QGeoCoordinate>
#include <QSemaphore>
#include <QThread>

using RestartsSource = Ladybird::GeolocationProviderQt::RestartsSource;

namespace {

class FakeSource final : public QGeoPositionInfoSource {
public:
    explicit FakeSource(bool may_restart)
        : QGeoPositionInfoSource(nullptr)
        , may_restart(may_restart)
    {
        ++created;
        current = this;
    }

    virtual ~FakeSource() override
    {
        if (current == this)
            current = nullptr;
    }

    virtual QGeoPositionInfo lastKnownPosition(bool) const override { return {}; }
    virtual PositioningMethods supportedPositioningMethods() const override { return AllPositioningMethods; }
    virtual int minimumUpdateInterval() const override { return 0; }
    virtual Error error() const override { return NoError; }

    virtual void startUpdates() override
    {
        EXPECT(!is_running);
        EXPECT(may_restart || !was_stopped);
        is_running = true;
        if (answers_on_start)
            emit_position(50.0);
        if (fails_on_start)
            emit errorOccurred(AccessError);
    }

    virtual void stopUpdates() override
    {
        is_running = false;
        was_stopped = true;
    }

    virtual void requestUpdate(int) override { FAIL("Single requests are served by running updates"); }

    void emit_position(double latitude)
    {
        QGeoPositionInfo position { QGeoCoordinate { latitude, 8.0 }, QDateTime::currentDateTimeUtc() };
        position.setAttribute(QGeoPositionInfo::HorizontalAccuracy, 20.0);
        emit positionUpdated(position);
    }

    bool may_restart { false };
    bool is_running { false };
    bool was_stopped { false };

    static inline FakeSource* current { nullptr };
    static inline int created { 0 };
    static inline bool answers_on_start { false };
    static inline bool fails_on_start { false };
};

// Waits for the system in startUpdates(), as Qt's Windows source does.
class WaitingSource final : public QGeoPositionInfoSource {
public:
    WaitingSource()
        : QGeoPositionInfoSource(nullptr)
    {
    }

    virtual QGeoPositionInfo lastKnownPosition(bool) const override { return {}; }
    virtual PositioningMethods supportedPositioningMethods() const override { return AllPositioningMethods; }
    virtual int minimumUpdateInterval() const override { return 0; }
    virtual Error error() const override { return NoError; }
    virtual void stopUpdates() override { }
    virtual void requestUpdate(int) override { }

    virtual void startUpdates() override
    {
        is_in_own_thread = QThread::currentThread() != QCoreApplication::instance()->thread();
        started.release();
        decided.acquire();
        emit errorOccurred(AccessError);
    }

    static inline QSemaphore started { 0 };
    static inline QSemaphore decided { 0 };
    static inline Atomic<bool> is_in_own_thread { false };
};

struct Answers {
    Vector<double> latitudes;
    Vector<Core::GeolocationError::Type> errors;

    Core::GeolocationProvider::SuccessCallback on_success()
    {
        return [this](auto coordinates) { latitudes.append(coordinates.latitude); };
    }
    Core::GeolocationProvider::ErrorCallback on_error()
    {
        return [this](auto error) { errors.append(error.type); };
    }
};

void process_events()
{
    QCoreApplication::processEvents();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
}

void process_events_until(Function<bool()> condition)
{
    QElapsedTimer timer;
    timer.start();
    while (!condition() && timer.elapsed() < 10'000)
        QCoreApplication::processEvents(QEventLoop::AllEvents, 10);
}

NonnullOwnPtr<Ladybird::GeolocationProviderQt> make_provider(RestartsSource restarts_source = RestartsSource::No, bool answers_on_start = false)
{
    FakeSource::created = 0;
    FakeSource::answers_on_start = answers_on_start;
    FakeSource::fails_on_start = false;
    return make<Ladybird::GeolocationProviderQt>([may_restart = restarts_source == RestartsSource::Yes] { return new FakeSource(may_restart); }, restarts_source);
}

}

TEST_CASE(a_second_watch_gets_the_position_the_first_one_has)
{
    auto provider = make_provider();
    Answers first;
    Answers second;
    Answers request;

    (void)provider->start_watching_position(first.on_success(), first.on_error());
    FakeSource::current->emit_position(48.0);
    process_events();
    EXPECT_EQ(first.latitudes, Vector<double> { 48.0 });

    // The source says nothing more, as the computer doesn't move.
    (void)provider->start_watching_position(second.on_success(), second.on_error());
    (void)provider->request_current_position(request.on_success(), request.on_error());
    EXPECT(second.latitudes.is_empty());
    process_events();
    EXPECT_EQ(second.latitudes, Vector<double> { 48.0 });
    EXPECT_EQ(request.latitudes, Vector<double> { 48.0 });
    EXPECT_EQ(first.latitudes.size(), 1u);
    EXPECT(FakeSource::current->is_running);
}

TEST_CASE(a_stopped_geoclue_source_is_not_used_again)
{
    auto provider = make_provider(RestartsSource::No, true);
    Answers answers;

    for (size_t i = 0; i < 3; ++i) {
        auto watch = MUST(provider->start_watching_position(answers.on_success(), answers.on_error()));
        process_events();
        provider->stop_watching_position(watch);
        (void)provider->request_current_position(answers.on_success(), answers.on_error());
        process_events();
        EXPECT_EQ(answers.latitudes.size(), (i + 1) * 2);
    }
    EXPECT_EQ(FakeSource::created, 6);
    EXPECT(!FakeSource::current);
}

TEST_CASE(a_source_that_can_restart_is_kept)
{
    auto provider = make_provider(RestartsSource::Yes, true);
    Answers answers;
    for (size_t i = 0; i < 3; ++i) {
        (void)provider->request_current_position(answers.on_success(), answers.on_error());
        process_events();
        EXPECT(!FakeSource::current->is_running);
    }
    EXPECT_EQ(answers.latitudes.size(), 3u);
    EXPECT_EQ(FakeSource::created, 1);
}

TEST_CASE(a_cancelled_request_stops_the_source)
{
    auto provider = make_provider();
    Answers answers;
    auto request = MUST(provider->request_current_position(answers.on_success(), answers.on_error()));
    EXPECT(FakeSource::current->is_running);
    provider->cancel_current_position_request(request);
    process_events();
    EXPECT(!FakeSource::current);

    (void)provider->request_current_position(answers.on_success(), answers.on_error());
    FakeSource::current->emit_position(49.0);
    process_events();
    EXPECT_EQ(answers.latitudes, Vector<double> { 49.0 });
}

TEST_CASE(a_position_of_an_earlier_run_is_skipped)
{
    auto provider = make_provider();
    Answers answers;
    (void)provider->request_current_position(answers.on_success(), answers.on_error());

    // Qt's GeoClue source reads it from a file, without its accuracy.
    emit FakeSource::current->positionUpdated({ QGeoCoordinate { 1.0, 1.0 }, QDateTime::currentDateTimeUtc().addDays(-1) });
    process_events();
    EXPECT(answers.latitudes.is_empty());

    FakeSource::current->emit_position(48.0);
    process_events();
    EXPECT_EQ(answers.latitudes, Vector<double> { 48.0 });
}

TEST_CASE(a_refusal_ends_watches_and_the_next_request_asks_again)
{
    auto provider = make_provider();
    FakeSource::fails_on_start = true;
    Answers watch;
    Answers request;
    (void)provider->start_watching_position(watch.on_success(), watch.on_error());
    (void)provider->request_current_position(request.on_success(), request.on_error());
    EXPECT(watch.errors.is_empty());
    process_events();
    EXPECT_EQ(watch.errors, Vector { Core::GeolocationError::Type::PermissionDenied });
    EXPECT_EQ(request.errors, Vector { Core::GeolocationError::Type::PermissionDenied });

    FakeSource::fails_on_start = false;
    (void)provider->request_current_position(request.on_success(), request.on_error());
    FakeSource::current->emit_position(48.0);
    process_events();
    EXPECT_EQ(request.latitudes, Vector<double> { 48.0 });
    EXPECT(watch.latitudes.is_empty());
}

TEST_CASE(a_watch_may_end_itself_when_it_is_answered)
{
    auto provider = make_provider();
    size_t answers = 0;
    Core::GeolocationProvider::WatchId watch = 0;
    watch = MUST(provider->start_watching_position([&](auto) { ++answers; provider->stop_watching_position(watch); }, [](auto) {}));
    FakeSource::current->emit_position(48.0);
    FakeSource::current->emit_position(48.1);
    process_events();
    EXPECT_EQ(answers, 1u);
    EXPECT(!FakeSource::current);
}

TEST_CASE(a_system_that_takes_its_time_does_not_stop_the_browser)
{
    Ladybird::GeolocationProviderQt provider([] { return new Ladybird::GeolocationSourceThread([] { return new WaitingSource; }); }, RestartsSource::Yes);
    Answers given_up;
    Answers answers;

    // The call returns while the system is still deciding.
    auto request = MUST(provider.request_current_position(given_up.on_success(), given_up.on_error()));
    EXPECT(WaitingSource::started.tryAcquire(1, 10'000));
    EXPECT(WaitingSource::is_in_own_thread.load());
    process_events();
    EXPECT(given_up.errors.is_empty());

    // The page gives up and asks again, and the late answer to its first request is not taken for the second one.
    provider.cancel_current_position_request(request);
    (void)provider.request_current_position(answers.on_success(), answers.on_error());
    WaitingSource::decided.release();
    EXPECT(WaitingSource::started.tryAcquire(1, 10'000));
    process_events();
    EXPECT(answers.errors.is_empty());

    WaitingSource::decided.release();
    process_events_until([&] { return !answers.errors.is_empty(); });
    EXPECT_EQ(answers.errors, Vector { Core::GeolocationError::Type::PermissionDenied });
    EXPECT(given_up.errors.is_empty());
}
