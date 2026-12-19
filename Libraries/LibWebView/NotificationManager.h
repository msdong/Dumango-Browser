/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/NonnullOwnPtr.h>
#include <AK/Optional.h>
#include <AK/RefPtr.h>
#include <AK/Utf16String.h>
#include <AK/Vector.h>
#include <AK/WeakPtr.h>
#include <AK/kmalloc.h>
#include <LibGfx/Bitmap.h>
#include <LibURL/Origin.h>
#include <LibURL/URL.h>
#include <LibWebCommon/NotificationsAPI/NotificationData.h>
#include <LibWebCommon/Page/PageId.h>
#include <LibWebView/BrowsingSession.h>
#include <LibWebView/Forward.h>
#include <LibWebView/NotificationBackend.h>

namespace WebView {

// Owns the notifications the browser has shown, each with the page that asked for it and the origin it belongs to,
// and drives the platform backend. A notification outlives its page: a click on one whose page is gone opens the
// origin in a new tab. Same origin and same tag replace an earlier notification, and an origin keeps at most
// max_live_notifications_per_origin at a time.
class WEBVIEW_API NotificationManager {
public:
    AK_ALLOC_WITH_KMALLOC;

    static NotificationManager& the();

    static constexpr size_t max_live_notifications_per_origin = 8;
    // The longest side an icon may have by the time it reaches a backend; a renderer sending more is misbehaving.
    static constexpr int icon_maximum_side = 128;

    // The origin is the top-level origin of the document the notification came from, as the UI process knows it.
    void show(WebContentPage&, u64 page_notification_id, URL::Origin top_level_origin, Web::NotificationsAPI::NotificationData, RefPtr<Gfx::Bitmap const> icon);
    void close(WebContentPage&, u64 page_notification_id);
    // The page's document is gone: The notification stays up, and a click on it opens the site in a new tab.
    void abandon(WebContentPage&, u64 page_notification_id);
    void click_handled(WebContentPage&, u64 page_notification_id, bool into_focus);
    // Whether the user clicked a notification of the page in the last seconds, which lets its service worker open a
    // window or the browser act for the click.
    bool was_clicked_recently(WebContentPage const&) const;
    // Whether the user just clicked a notification of a page of this origin, which lets a service worker of the origin
    // bring another window of it to the front.
    bool was_clicked_recently_for_origin(URL::Origin const&) const;
    void page_did_close(WebContentPage&);
    // Drops everything a page's tests left behind: its live notifications and the clicks it owes an answer for.
    void reset_page_for_testing(WebContentPage&);

    // https://developer.chrome.com/docs/extensions/reference/api/notifications: an extension's notification, named by
    // the extension. The same name replaces the earlier one; the extension hears of clicks and closing through
    // on_extension_notification_event, with "clicked" or "closed" and whether the user closed it.
    void show_for_extension(String extension_id, String extension_name, String notification_id, Utf16String title, Utf16String message, bool require_interaction);
    bool close_for_extension(StringView extension_id, StringView notification_id);
    Vector<String> extension_notification_ids(StringView extension_id) const;
    void extension_did_go_away(StringView extension_id);
    Function<void(String const& extension_id, String const& notification_id, StringView event, bool by_user)> on_extension_notification_event;

    NotificationBackend& backend();
    void set_backend(NonnullOwnPtr<NotificationBackend>);

    // The manager's id of a page's notification, for tests that act on it through the backend.
    Optional<u64> id_for(WebContentPage const&, u64 page_notification_id) const;
    // The ids of a page's notifications whose document has gone, so a test can wait for the page to have said so.
    Vector<u64> ids_without_a_page_for_testing(Web::PageId) const;

private:
    struct Record {
        u64 id { 0 };
        // Null once the page has closed or abandoned the notification; the record then only serves a later click.
        RefPtr<WebContentPage> page;
        Web::PageId page_id;
        u64 page_notification_id { 0 };
        URL::Origin origin;
        // What a click opens once the page is gone.
        URL::URL origin_url;
        WeakPtr<CanonicalTraversable> traversable;
        Utf16String tag;
        // Tag replacement and the per-origin cap never reach across sessions, so a private window's notification
        // can't close a normal window's and the other way around.
        IsPrivate is_private { IsPrivate::No };
    };

    NotificationManager() = default;

    void install_backend_callbacks();
    Optional<size_t> index_of(u64 id) const;
    Optional<size_t> index_of(WebContentPage const&, u64 page_notification_id) const;
    void close_record_from_browser(size_t index);
    void report_closed(Record const&, bool by_user);

    void backend_did_show(u64 id);
    void backend_did_fail(u64 id);
    void backend_did_click(u64 id);
    void backend_did_close(u64 id, NotificationBackend::ByUser);

    // A click sent to a page, until the page says whether its handler let the tab come into focus.
    struct PendingClickReply {
        RefPtr<WebContentPage> page;
        u64 page_notification_id { 0 };
    };

    struct ExtensionRecord {
        u64 id { 0 };
        String extension_id;
        String notification_id;
    };
    enum class BackendEvent : u8 {
        Shown,
        Failed,
        Clicked,
        Closed,
    };
    // Whether the backend's event was for an extension's notification, which it then handles.
    bool handle_extension_backend_event(u64 id, BackendEvent, bool by_user = false);

    Vector<ExtensionRecord> m_extension_records;
    OwnPtr<NotificationBackend> m_backend;
    Vector<Record> m_records;
    Vector<PendingClickReply> m_clicks_awaiting_reply;
    Optional<Web::PageId> m_last_clicked_page_id;
    Optional<URL::Origin> m_last_clicked_origin;
    MonotonicTime m_last_click_time { MonotonicTime::now_coarse() };
    u64 m_next_id { 1 };
};

}
