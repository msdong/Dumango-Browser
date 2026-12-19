/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/Optional.h>
#include <LibWebView/NotificationBackend.h>

class QSystemTrayIcon;

namespace Ladybird {

// Notifications on Windows, through the tray icon, which Windows 10 and 11 show as toasts. The platform shows one at a
// time: A new one takes the place of the one before, which then counts as closed.
class NotificationBackendTray final : public WebView::NotificationBackend {
public:
    NotificationBackendTray();
    virtual ~NotificationBackendTray() override;

    virtual void show(WebView::PlatformNotification const&) override;
    virtual void close(u64 id) override;

private:
    void current_went_away(ByUser);

    QSystemTrayIcon* m_tray_icon { nullptr };
    Optional<u64> m_current;
};

}
