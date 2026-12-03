/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/HashMap.h>
#include <AK/OwnPtr.h>
#include <AK/Time.h>
#include <LibCore/AnonymousBuffer.h>
#include <LibCore/Environment.h>
#include <AK/HashTable.h>
#include <AK/RefCounted.h>
#include <UI/Qt/HubConnection.h>
#include <UI/Qt/ModernDialog.h>
#include <UI/Qt/StringUtils.h>
#include <UI/Qt/VideoCapture.h>

#include <AK/AnyOf.h>
#include <QApplication>
#include <QCoreApplication>
#include <QCamera>
#include <QComboBox>
#include <QPushButton>
#include <QVBoxLayout>
#include <QCameraDevice>
#include <QCameraFormat>
#include <QDateTime>
#include <QGuiApplication>
#include <QImage>
#include <QMediaCaptureSession>
#include <QMediaDevices>
#include <QPainter>
#include <QScreen>
#include <QScreenCapture>
#include <QTimer>
#include <QVideoFrame>
#include <QVideoSink>

namespace Ladybird {

struct RefCountedBool : public RefCounted<RefCountedBool> {
    AK_ALLOC_WITH_KMALLOC;
    bool value { false };
};

template<typename... Args>
struct SharedFunction : public RefCounted<SharedFunction<Args...>> {
    AK_ALLOC_WITH_KMALLOC;
    explicit SharedFunction(Function<void(Args...)> function)
        : function(move(function))
    {
    }
    Function<void(Args...)> function;
};

// The largest frame that leaves the UI, whatever the device delivers: enough for a call or a shared screen, small
// enough to keep memory and copying in check.
static constexpr int MAX_FRAME_WIDTH = 1920;
static constexpr int MAX_FRAME_HEIGHT = 1080;
// A device that shows no frame this long after it was opened counts as one that could not be opened.
static constexpr int FIRST_FRAME_TIMEOUT_MS = 10'000;

static constexpr u8 SOURCE_CAMERA = 0;
static constexpr u8 SOURCE_SCREEN = 1;

// A test camera, for automated tests on machines without one: it draws a moving pattern. It exists only while the
// environment asks for it.
static bool fake_camera_enabled()
{
    return Core::Environment::has("DUMANGO_FAKE_CAMERA"sv);
}

static constexpr auto FAKE_CAMERA_ID = "dumango-test-camera"sv;

class VideoCapture final : public QObject {
public:
    AK_ALLOC_WITH_KMALLOC;

    VideoCapture(u64 capture_id, u8 source, ByteString const& device_id, QScreen* screen, u32 ideal_width, u32 ideal_height, u32 ideal_frame_rate)
        : m_capture_id(capture_id)
        , m_ideal_width(ideal_width)
        , m_ideal_height(ideal_height)
        , m_minimum_frame_interval(AK::Duration::from_milliseconds(1000 / max(1u, ideal_frame_rate)) - AK::Duration::from_milliseconds(2))
    {
        m_first_frame_timer.setSingleShot(true);
        m_first_frame_timer.setInterval(FIRST_FRAME_TIMEOUT_MS);
        QObject::connect(&m_first_frame_timer, &QTimer::timeout, this, [this] { fail(); });

        if (source == SOURCE_CAMERA && fake_camera_enabled() && (device_id.is_empty() || device_id == FAKE_CAMERA_ID)) {
            start_fake_camera(ideal_frame_rate);
            return;
        }

        m_sink = new QVideoSink(this);
        QObject::connect(m_sink, &QVideoSink::videoFrameChanged, this, [this](QVideoFrame const& frame) { did_receive_frame(frame); });
        m_session = new QMediaCaptureSession(this);
        m_session->setVideoSink(m_sink);

        if (source == SOURCE_SCREEN) {
            m_screen_capture = new QScreenCapture(this);
            // NB: On Wayland the desktop portal asks the user which screen or window to share, whatever is set here.
            m_screen_capture->setScreen(screen ? screen : QGuiApplication::primaryScreen());
            m_label = "Bildschirm"sv;
            QObject::connect(m_screen_capture, &QScreenCapture::errorOccurred, this, [this](QScreenCapture::Error, QString const& message) {
                warnln("Screen capture failed: {}", ak_byte_string_from_qstring(message));
                fail();
            });
            m_session->setScreenCapture(m_screen_capture);
            m_first_frame_timer.start();
            m_screen_capture->start();
            return;
        }

        auto device = choose_camera(device_id);
        if (device.isNull()) {
            QTimer::singleShot(0, this, [this] { fail(); });
            return;
        }
        m_device_id = ak_byte_string_from_qstring(QString::fromUtf8(device.id()));
        m_label = ak_byte_string_from_qstring(device.description());

        m_camera = new QCamera(device, this);
        if (auto format = choose_format(device, ideal_width, ideal_height, ideal_frame_rate); !format.isNull())
            m_camera->setCameraFormat(format);
        QObject::connect(m_camera, &QCamera::errorOccurred, this, [this](QCamera::Error error, QString const& message) {
            if (error == QCamera::NoError)
                return;
            warnln("Camera failed: {}", ak_byte_string_from_qstring(message));
            fail();
        });
        m_session->setCamera(m_camera);
        m_first_frame_timer.start();
        m_camera->start();
    }

    virtual ~VideoCapture() override
    {
        // NB: The session goes first, so no frame comes in while the devices close.
        if (m_session) {
            m_session->setVideoSink(nullptr);
            m_session->setCamera(nullptr);
            m_session->setScreenCapture(nullptr);
        }
        if (m_camera)
            m_camera->stop();
        if (m_screen_capture)
            m_screen_capture->stop();
    }

private:
    static QCameraDevice choose_camera(ByteString const& device_id)
    {
        auto cameras = QMediaDevices::videoInputs();
        if (!device_id.is_empty()) {
            for (auto const& camera : cameras) {
                if (camera.id() == QByteArray(device_id.characters(), static_cast<qsizetype>(device_id.length())))
                    return camera;
            }
        }
        auto default_camera = QMediaDevices::defaultVideoInput();
        if (!default_camera.isNull())
            return default_camera;
        return cameras.isEmpty() ? QCameraDevice {} : cameras.first();
    }

    // The format nearest to what the page would like: the size closest to the ideal one, at a rate that reaches the ideal
    // rate if one does. Compressed formats are as good as raw ones, since the backend decodes them.
    static QCameraFormat choose_format(QCameraDevice const& device, u32 ideal_width, u32 ideal_height, u32 ideal_frame_rate)
    {
        QCameraFormat best;
        i64 best_score = NumericLimits<i64>::max();
        for (auto const& format : device.videoFormats()) {
            auto size = format.resolution();
            if (size.width() > MAX_FRAME_WIDTH || size.height() > MAX_FRAME_HEIGHT)
                continue;
            i64 size_distance = AK::abs(static_cast<i64>(size.width()) - ideal_width) + AK::abs(static_cast<i64>(size.height()) - ideal_height);
            i64 rate_penalty = format.maxFrameRate() + 0.5f < static_cast<float>(ideal_frame_rate) ? 10'000 : 0;
            auto score = size_distance + rate_penalty;
            if (score < best_score) {
                best_score = score;
                best = format;
            }
        }
        return best;
    }

    void start_fake_camera(u32 frame_rate)
    {
        m_device_id = FAKE_CAMERA_ID;
        m_label = "Dumango-Testkamera"sv;
        m_fake_timer = new QTimer(this);
        m_fake_timer->setInterval(static_cast<int>(1000 / max(1u, min(frame_rate, 30u))));
        QObject::connect(m_fake_timer, &QTimer::timeout, this, [this] {
            QImage image(min<int>(m_ideal_width, 1280), min<int>(m_ideal_height, 720), QImage::Format_RGB32);
            auto phase = static_cast<int>(QDateTime::currentMSecsSinceEpoch() / 20 % image.width());
            QPainter painter(&image);
            static constexpr QRgb bars[] = { 0xffc0c0c0, 0xffc0c000, 0xff00c0c0, 0xff00c000, 0xffc000c0, 0xffc00000, 0xff0000c0 };
            auto bar_width = image.width() / 7 + 1;
            for (int i = 0; i < 7; ++i)
                painter.fillRect(i * bar_width, 0, bar_width, image.height(), QColor::fromRgb(bars[i]));
            painter.fillRect(phase, image.height() / 3, image.width() / 10, image.height() / 3, Qt::white);
            painter.end();
            send_image(image);
        });
        m_fake_timer->start();
    }

    void did_receive_frame(QVideoFrame const& frame)
    {
        if (!frame.isValid())
            return;
        // A frame that comes sooner than the page wants one is skipped, which saves the copy and the conversion.
        auto now = MonotonicTime::now();
        if (m_last_frame_time.has_value() && now - *m_last_frame_time < m_minimum_frame_interval)
            return;
        m_last_frame_time = now;

        auto image = frame.toImage();
        if (image.isNull())
            return;
        send_image(image);
    }

    void send_image(QImage image)
    {
        if (image.width() > MAX_FRAME_WIDTH || image.height() > MAX_FRAME_HEIGHT)
            image = image.scaled(MAX_FRAME_WIDTH, MAX_FRAME_HEIGHT, Qt::KeepAspectRatio, Qt::SmoothTransformation);
        if (image.format() != QImage::Format_RGB32)
            image = image.convertToFormat(QImage::Format_RGB32);
        if (image.isNull() || image.width() <= 0 || image.height() <= 0)
            return;

        auto width = static_cast<u32>(image.width());
        auto height = static_cast<u32>(image.height());
        auto pitch = width * 4;
        auto buffer = Core::AnonymousBuffer::create_with_size(static_cast<size_t>(pitch) * height);
        if (buffer.is_error())
            return;
        auto* destination = buffer.value().data<u8>();
        for (u32 y = 0; y < height; ++y)
            memcpy(destination + static_cast<size_t>(y) * pitch, image.constScanLine(static_cast<int>(y)), pitch);

        auto& hub = HubConnection::the();
        if (!m_started) {
            m_started = true;
            m_first_frame_timer.stop();
            hub.async_video_capture_started(m_capture_id, true, m_device_id, m_label, width, height);
        }
        hub.async_video_capture_frame(m_capture_id, buffer.release_value(), width, height, pitch);
    }

public:
    void fail();

    // Whether this capture films a camera that is no longer plugged in. Not every backend reports that as an error, and
    // the page would otherwise keep showing the last frame.
    bool films_camera_missing_from(QList<QCameraDevice> const& cameras) const
    {
        if (!m_camera)
            return false;
        auto id = m_camera->cameraDevice().id();
        return !any_of(cameras, [&](QCameraDevice const& camera) { return camera.id() == id; });
    }

private:

    u64 m_capture_id { 0 };
    u32 m_ideal_width { 640 };
    u32 m_ideal_height { 480 };
    AK::Duration m_minimum_frame_interval;
    Optional<MonotonicTime> m_last_frame_time;
    bool m_started { false };
    ByteString m_device_id;
    ByteString m_label;
    QTimer m_first_frame_timer;
    QMediaCaptureSession* m_session { nullptr };
    QVideoSink* m_sink { nullptr };
    QCamera* m_camera { nullptr };
    QScreenCapture* m_screen_capture { nullptr };
    QTimer* m_fake_timer { nullptr };
};

static HashMap<u64, OwnPtr<VideoCapture>>& captures()
{
    static HashMap<u64, OwnPtr<VideoCapture>> s_captures;
    return s_captures;
}

void VideoCapture::fail()
{
    auto capture_id = m_capture_id;
    auto was_started = m_started;
    // NB: This deletes the capture, so nothing of it is used past this point.
    QTimer::singleShot(0, [capture_id, was_started] {
        if (!captures().remove(capture_id))
            return;
        auto* hub = HubConnection::the_if_connected();
        if (!hub)
            return;
        if (was_started)
            hub->async_video_capture_ended(capture_id);
        else
            hub->async_video_capture_started(capture_id, false, {}, {}, 0, 0);
    });
}

// Cameras come and go while the browser runs. The system tells the backend (a watch on /dev for V4L2, device
// notifications on Windows), and the Hub hears of it once a burst of changes has settled. The watch only begins once a
// page asked for the cameras, so a browser that never films never watches.
static void watch_camera_devices()
{
    static QMediaDevices* s_media_devices = nullptr;
    static QTimer* s_settle_timer = nullptr;
    if (s_media_devices)
        return;
    s_media_devices = new QMediaDevices(QCoreApplication::instance());
    s_settle_timer = new QTimer(s_media_devices);
    s_settle_timer->setSingleShot(true);
    s_settle_timer->setInterval(300);
    QObject::connect(s_settle_timer, &QTimer::timeout, [] {
        auto cameras = QMediaDevices::videoInputs();
        for (auto const& [capture_id, capture] : captures()) {
            if (capture->films_camera_missing_from(cameras))
                capture->fail();
        }
        if (auto* hub = HubConnection::the_if_connected())
            hub->async_video_capture_devices_changed();
    });
    QObject::connect(s_media_devices, &QMediaDevices::videoInputsChanged, s_settle_timer, [] { s_settle_timer->start(); });
}

void video_capture_list_devices(u64 request_id)
{
    watch_camera_devices();
    Vector<ByteString> ids;
    Vector<ByteString> labels;
    for (auto const& camera : QMediaDevices::videoInputs()) {
        ids.append(ak_byte_string_from_qstring(QString::fromUtf8(camera.id())));
        labels.append(ak_byte_string_from_qstring(camera.description()));
    }
    if (fake_camera_enabled()) {
        ids.append(FAKE_CAMERA_ID);
        labels.append("Dumango-Testkamera"sv);
    }
    HubConnection::the().async_video_capture_devices_listed(request_id, move(ids), move(labels));
}

static HashTable<u64>& screen_questions()
{
    static HashTable<u64> s_questions;
    return s_questions;
}

// Where the desktop has no portal to ask the user (X11, Windows), the browser asks itself, every time, before a screen
// is shared, and lets the user pick the screen.
static void ask_to_share_screen(u64 capture_id, ByteString const& site, Function<void(QScreen*)> on_share, Function<void()> on_cancel)
{
    auto site_text = site.is_empty() ? QStringLiteral("Diese Seite") : QStringLiteral("<b>%1</b>").arg(qstring_from_ak_string(site).toHtmlEscaped());
    auto* dialog = new ModernDialog(QApplication::activeWindow(), ModernDialog::Symbol::Information, QStringLiteral("Bildschirm teilen?"),
        QStringLiteral("%1 möchte sehen, was auf deinem Bildschirm ist. Die Seite sieht dann alles, was dort erscheint, auch Nachrichten und Passwörter.").arg(site_text));
    dialog->setAttribute(Qt::WA_DeleteOnClose);

    auto screens = QGuiApplication::screens();
    QComboBox* screen_choice = nullptr;
    if (screens.size() > 1) {
        screen_choice = new QComboBox(dialog);
        for (int i = 0; i < screens.size(); ++i) {
            auto size = screens[i]->size();
            screen_choice->addItem(QStringLiteral("Bildschirm %1 (%2 × %3)").arg(i + 1).arg(size.width()).arg(size.height()));
        }
        dialog->content().addWidget(screen_choice);
    }

    auto* cancel = dialog->add_button(QStringLiteral("Abbrechen"), ModernDialog::ButtonRole::Secondary);
    auto* share = dialog->add_button(QStringLiteral("Teilen"), ModernDialog::ButtonRole::Primary);
    auto decided = make_ref_counted<RefCountedBool>();
    auto shared_on_share = make_ref_counted<SharedFunction<QScreen*>>(move(on_share));
    auto shared_on_cancel = make_ref_counted<SharedFunction<>>(move(on_cancel));

    screen_questions().set(capture_id);
    QObject::connect(share, &QPushButton::clicked, dialog, [dialog, screen_choice, screens, decided, shared_on_share, capture_id] {
        decided->value = true;
        QScreen* screen = screens.isEmpty() ? nullptr : screens.first();
        if (screen_choice && screen_choice->currentIndex() >= 0 && screen_choice->currentIndex() < screens.size())
            screen = screens[screen_choice->currentIndex()];
        dialog->close();
        if (screen_questions().remove(capture_id))
            shared_on_share->function(screen);
    });
    QObject::connect(cancel, &QPushButton::clicked, dialog, [dialog] { dialog->close(); });
    QObject::connect(dialog, &QObject::destroyed, [decided, shared_on_cancel, capture_id] {
        if (decided->value)
            return;
        if (screen_questions().remove(capture_id))
            shared_on_cancel->function();
    });
    dialog->open();
}

void video_capture_start(u64 capture_id, u8 source, ByteString const& device_id, ByteString const& site, u32 ideal_width, u32 ideal_height, u32 ideal_frame_rate)
{
    if (source > SOURCE_SCREEN || captures().contains(capture_id) || screen_questions().contains(capture_id)) {
        HubConnection::the().async_video_capture_started(capture_id, false, {}, {}, 0, 0);
        return;
    }

    if (source == SOURCE_SCREEN && QGuiApplication::platformName() != QStringLiteral("wayland")) {
        ask_to_share_screen(
            capture_id, site,
            [capture_id, ideal_width, ideal_height, ideal_frame_rate](QScreen* screen) {
                captures().set(capture_id, make<VideoCapture>(capture_id, SOURCE_SCREEN, ByteString {}, screen, ideal_width, ideal_height, ideal_frame_rate));
            },
            [capture_id] {
                if (auto* hub = HubConnection::the_if_connected())
                    hub->async_video_capture_started(capture_id, false, {}, {}, 0, 0);
            });
        return;
    }

    if (source == SOURCE_CAMERA)
        watch_camera_devices();
    captures().set(capture_id, make<VideoCapture>(capture_id, source, device_id, nullptr, ideal_width, ideal_height, ideal_frame_rate));
}

void video_capture_stop(u64 capture_id)
{
    // A question still open for a capture the page gave up on is answered by nobody.
    screen_questions().remove(capture_id);
    captures().remove(capture_id);
}

void video_capture_stop_all()
{
    captures().clear();
}

}
