/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <LibWebView/NotificationBackend.h>
#include <LibWebView/NotificationManager.h>

namespace WebView {

// NB: An extension shows at most this many notifications at a time, as a site does; the oldest makes room.
static constexpr size_t maximum_notifications_per_extension = NotificationManager::max_live_notifications_per_origin;

void NotificationManager::show_for_extension(String extension_id, String extension_name, String notification_id, Utf16String title, Utf16String message, bool require_interaction)
{
    Optional<u64> replaces;
    size_t live = 0;
    for (size_t index = 0; index < m_extension_records.size(); ++index) {
        auto const& existing = m_extension_records[index];
        if (existing.extension_id != extension_id)
            continue;
        if (existing.notification_id == notification_id) {
            replaces = existing.id;
            m_extension_records.remove(index--);
            continue;
        }
        ++live;
    }
    while (live >= maximum_notifications_per_extension) {
        for (size_t index = 0; index < m_extension_records.size(); ++index) {
            if (m_extension_records[index].extension_id != extension_id)
                continue;
            auto record = m_extension_records.take(index);
            backend().close(record.id);
            if (on_extension_notification_event)
                on_extension_notification_event(record.extension_id, record.notification_id, "closed"sv, false);
            --live;
            break;
        }
    }

    auto id = m_next_id++;
    m_extension_records.append({ .id = id, .extension_id = extension_id, .notification_id = move(notification_id) });
    Web::NotificationsAPI::NotificationData data;
    data.title = move(title);
    data.body = move(message);
    data.require_interaction = require_interaction;
    backend().show(PlatformNotification {
        .id = id,
        .page_id = Web::PageId { 0 },
        .replaces = replaces,
        .data = move(data),
        .attribution = move(extension_name),
        .icon = nullptr,
    });
}

bool NotificationManager::close_for_extension(StringView extension_id, StringView notification_id)
{
    for (size_t index = 0; index < m_extension_records.size(); ++index) {
        auto const& record = m_extension_records[index];
        if (record.extension_id != extension_id || record.notification_id != notification_id)
            continue;
        auto id = record.id;
        m_extension_records.remove(index);
        backend().close(id);
        return true;
    }
    return false;
}

Vector<String> NotificationManager::extension_notification_ids(StringView extension_id) const
{
    Vector<String> ids;
    for (auto const& record : m_extension_records) {
        if (record.extension_id == extension_id)
            ids.append(record.notification_id);
    }
    return ids;
}

void NotificationManager::extension_did_go_away(StringView extension_id)
{
    for (auto const& id : extension_notification_ids(extension_id))
        close_for_extension(extension_id, id);
}

bool NotificationManager::handle_extension_backend_event(u64 id, BackendEvent event, bool by_user)
{
    auto index = m_extension_records.find_first_index_if([&](auto const& record) { return record.id == id; });
    if (!index.has_value())
        return false;
    auto const& record = m_extension_records[*index];
    switch (event) {
    case BackendEvent::Shown:
        break;
    case BackendEvent::Clicked:
        if (on_extension_notification_event)
            on_extension_notification_event(record.extension_id, record.notification_id, "clicked"sv, true);
        break;
    case BackendEvent::Failed:
    case BackendEvent::Closed: {
        auto taken = m_extension_records.take(*index);
        if (on_extension_notification_event)
            on_extension_notification_event(taken.extension_id, taken.notification_id, "closed"sv, by_user);
        break;
    }
    }
    return true;
}

}
