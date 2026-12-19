/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/Utf16String.h>
#include <UI/Qt/NotificationBackendTray.h>
#include <UI/Qt/StringUtils.h>

#include <QApplication>
#include <QSystemTrayIcon>
#include <QTimer>

namespace Ladybird {

// NB: The tray icon goes away a while after the last notification, so the browser keeps no icon in the tray.
static constexpr int tray_icon_lifetime_ms = 30'000;

NotificationBackendTray::NotificationBackendTray()
{
    if (!QSystemTrayIcon::isSystemTrayAvailable())
        return;
    m_tray_icon = new QSystemTrayIcon(QApplication::windowIcon());
    m_tray_icon->setToolTip(QStringLiteral("Dumango Browser"));
    QObject::connect(m_tray_icon, &QSystemTrayIcon::messageClicked, [this] {
        if (!m_current.has_value())
            return;
        auto id = *m_current;
        if (on_clicked)
            on_clicked(id);
        // NB: A click takes the notification down, as the backend contract says.
        if (m_current == id)
            current_went_away(ByUser::Yes);
    });
}

NotificationBackendTray::~NotificationBackendTray()
{
    delete m_tray_icon;
}

void NotificationBackendTray::current_went_away(ByUser by_user)
{
    auto id = m_current.release_value();
    if (on_closed)
        on_closed(id, by_user);
}

void NotificationBackendTray::show(WebView::PlatformNotification const& notification)
{
    if (!m_tray_icon) {
        if (on_failed)
            on_failed(notification.id);
        return;
    }
    if (m_current.has_value())
        current_went_away(ByUser::No);
    m_current = notification.id;

    auto title = qstring_from_ak_string(notification.data.title.to_utf8());
    auto body = qstring_from_ak_string(notification.data.body.to_utf8());
    if (!notification.attribution.is_empty())
        body = body.isEmpty() ? qstring_from_ak_string(notification.attribution) : QStringLiteral("%1\n%2").arg(body, qstring_from_ak_string(notification.attribution));

    m_tray_icon->show();
    m_tray_icon->showMessage(title, body, QSystemTrayIcon::Information, notification.data.require_interaction ? 0 : 10'000);
    if (on_shown)
        on_shown(notification.id);

    auto id = notification.id;
    QTimer::singleShot(tray_icon_lifetime_ms, m_tray_icon, [this, id] {
        if (m_current == id) {
            current_went_away(ByUser::No);
            m_tray_icon->hide();
        }
    });
}

void NotificationBackendTray::close(u64 id)
{
    // NB: A toast that is up cannot be taken back; it counts as closed for the browser at once.
    if (m_current == id)
        current_went_away(ByUser::No);
}

}
