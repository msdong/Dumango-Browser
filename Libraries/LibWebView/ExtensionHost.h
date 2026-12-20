/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/ByteBuffer.h>
#include <AK/ByteString.h>
#include <AK/Function.h>
#include <AK/HashMap.h>
#include <AK/HashTable.h>
#include <AK/JsonArray.h>
#include <AK/JsonObject.h>
#include <AK/JsonValue.h>
#include <AK/RefPtr.h>
#include <AK/String.h>
#include <LibCore/AnonymousBuffer.h>
#include <LibGfx/Color.h>
#include <LibURL/Origin.h>
#include <LibURL/URL.h>
#include <LibWebCommon/HTML/CrossProcessId.h>
#include <LibWebView/Export.h>
#include <LibWebView/Forward.h>

namespace WebView {

// What the extension APIs ask of the browser, for every extension: its storage, its messages and ports, the tabs, its
// background page and its button in the toolbar.
class WEBVIEW_API ExtensionHost {
    AK_MAKE_NONCOPYABLE(ExtensionHost);

public:
    AK_ALLOC_WITH_KMALLOC;

    // NB: chrome.storage.local holds 10 MB, as in Chrome, unless the extension asks for unlimitedStorage.
    static constexpr size_t storage_quota = 10 * MiB;
    static constexpr size_t unlimited_storage_quota = 512 * MiB;

    static NonnullOwnPtr<ExtensionHost> create(ByteString storage_directory);
    ~ExtensionHost();

    // The script that calls: the page and frame it runs in, and whether that is a page of the extension itself or a
    // web page that the extension's content scripts run in.
    struct Caller {
        NonnullRefPtr<WebContentPage> page;
        Web::HTML::CrossProcessId navigable_id;
        URL::URL document_url;
        bool is_extension_page { false };
        bool is_top_level { true };
        Optional<u64> tab_id;
    };

    using Reply = Function<void(Optional<String> result_json, String error)>;
    // A call of the API of an extension: the method and its argument as JSON.
    void handle_call(String const& extension_id, Caller const&, StringView method, JsonValue const& argument, Reply);

    // Forgets what an extension stored, as it is removed.
    void forget_extension(StringView extension_id);
    // Takes back every optional permission the user granted the extension, as the settings page asks.
    void revoke_all_grants(String const& extension_id);

    // Told about changes in an extension's storage, as chrome.storage.onChanged reports them.
    Function<void(String const& extension_id, String const& area, JsonObject const& changes)> on_storage_changed;

    // What the API needs to know about an extension in one of its own pages, as JSON.
    Optional<String> page_context_json(StringView extension_id, URL::URL const& page_url) const;

    // A process tells how many of the extension's scripts in a page heard an event, or what injected scripts gave back.
    void did_dispatch_event(WebContentPage&, u64 dispatch_id, u32 receivers);
    void did_run_scripts(WebContentPage&, u64 dispatch_id, Vector<Web::HTML::CrossProcessId> const& navigable_ids, Vector<Optional<String>> const& results);
    // Whether a page may speak for an extension because the extension injected scripts into it.
    bool injected_scripts_into(StringView extension_id, WebContentPage const&) const;
    void page_did_close(WebContentPage&);

    // The background pages of the enabled extensions run as hidden pages, and stop as an extension is disabled or goes.
    void start_background_pages();
    void extensions_did_change();
    void did_install_extension(String const& extension_id);
    bool is_extension_view(ViewImplementation const&) const;
    // The id of the tab a view shows, as the tabs API knows it, for a view that is a tab.
    Optional<u64> tab_id_for(Optional<ViewImplementation&>) const;

    // Tabs, as the UI shows them: which window each is in, where, and whether it is the window's active one.
    struct TabLayout {
        u64 view_id { 0 };
        u64 window_id { 1 };
        u32 index { 0 };
        bool active { false };
        bool pinned { false };
    };
    void set_tab_layout(Vector<TabLayout>, Optional<u64> focused_window_id);
    void view_did_change(ViewImplementation&, bool url_changed, bool title_changed, bool loading_changed);
    void view_did_close(u64 view_id);

    // The buttons of the extensions in the toolbar, as JSON for the UI.
    String toolbar_json() const;
    Function<void()> on_toolbar_change;
    // The user pressed the button of an extension in the toolbar, in a tab. One with a popup shows the popup in a view
    // that the UI made for it.
    void action_clicked(StringView extension_id, Optional<u64> tab_view_id);
    bool has_popup(StringView extension_id, Optional<u64> tab_view_id) const;
    void show_popup_in_view(StringView extension_id, ViewImplementation&, Optional<u64> tab_view_id);

private:
    explicit ExtensionHost(ByteString storage_directory);

    struct Area {
        JsonObject items;
        bool loaded { false };
    };
    Area& area(String const& extension_id, StringView name);
    void repair_filter_list_choice(String const& extension_id, Area&);
    ErrorOr<void> save(String const& extension_id, StringView name, Area const&) const;
    ByteString file_for(StringView extension_id, StringView area) const;

    void storage_get(String const& extension_id, JsonValue const& argument, Reply);
    // chrome.notifications, in ExtensionNotifications.cpp.
    void notifications_call(String const& extension_id, StringView method, JsonValue const& argument, Reply);
    void listen_for_notification_events();
    // chrome.permissions for optional permissions, in ExtensionPermissions.cpp.
    void permissions_call(String const& extension_id, Caller const&, StringView method, JsonValue const& argument, Reply);
    void storage_set(String const& extension_id, JsonValue const& argument, Reply);
    void storage_remove(String const& extension_id, JsonValue const& argument, Reply, bool clear);

    // Where an event or message goes: a frame of a page, or every frame of the page.
    struct Target {
        NonnullRefPtr<WebContentPage> page;
        Optional<Web::HTML::CrossProcessId> navigable_id;
    };
    Vector<Target> extension_page_targets(StringView extension_id, Optional<Caller const&> excluded = {}) const;
    Vector<Target> tab_targets(u64 tab_id, Optional<i64> frame_id) const;
    void broadcast_event(StringView extension_id, StringView name, JsonArray args);

    JsonObject sender_for(String const& extension_id, Caller const&) const;
    void send_message(String const& extension_id, Caller const&, Vector<Target>, StringView to, JsonValue const& message, Reply);
    void reply_to_message(Caller const&, JsonValue const& argument, Reply);
    void connect(String const& extension_id, Caller const&, Vector<Target>, StringView to, String const& name, Reply);
    void post_to_port(Caller const&, JsonValue const& argument, Reply);
    void disconnect_port(Caller const&, JsonValue const& argument, Reply);

    void tabs_query(String const& extension_id, Caller const&, JsonValue const& argument, Reply);
    void tabs_create(String const& extension_id, Caller const&, JsonValue const& argument, Reply);
    void tabs_update(String const& extension_id, Caller const&, JsonValue const& argument, Reply);
    void tabs_execute(String const& extension_id, Caller const&, JsonValue const& argument, Reply, bool is_css);
    void windows_call(String const& extension_id, Caller const&, StringView method, JsonValue const& argument, Reply);
    void action_set(String const& extension_id, JsonValue const& argument, Reply);
    void action_get(String const& extension_id, JsonValue const& argument, Reply);

    Vector<TabLayout> tab_layout() const;
    Optional<TabLayout> layout_of(u64 view_id) const;
    Optional<u64> current_window_id(Caller const&) const;
    bool view_counts_as_tab(ViewImplementation const&) const;
    JsonObject tab_json(String const& extension_id, ViewImplementation const&, Optional<TabLayout> const&) const;
    JsonObject window_json(String const& extension_id, u64 window_id, bool populate) const;
    bool may_see_url_of(String const& extension_id, URL::URL const&) const;
    bool may_see_url_of(String const& extension_id, ViewImplementation const&) const;
    Optional<URL::URL> resolve_extension_url(String const& extension_id, StringView url) const;

    ByteString m_storage_directory;
    HashMap<String, Area> m_areas;

    // https://developer.chrome.com/docs/extensions/develop/concepts/messaging
    struct PendingDispatch {
        enum class Kind : u8 {
            Message,
            Connect,
            Scripts,
        };
        Kind kind { Kind::Message };
        String extension_id;
        Reply reply;
        Vector<RefPtr<WebContentPage>> pages;
        i64 outstanding_pages { 0 };
        i64 pending_receivers { 0 };
        u64 total_receivers { 0 };
        u64 port_id { 0 };
        Optional<u64> tab_id;
        JsonArray results;
    };
    HashMap<u64, PendingDispatch> m_dispatches;
    u64 m_next_dispatch_id { 1 };
    void finish_dispatch_if_done(u64 dispatch_id);

    struct PortEndpoint {
        RefPtr<WebContentPage> page;
        Optional<Web::HTML::CrossProcessId> navigable_id;
    };
    struct Port {
        String extension_id;
        PortEndpoint opener;
        Vector<PortEndpoint> receivers;
    };
    HashMap<u64, Port> m_ports;
    u64 m_next_port_id { 1 };
    void send_to_port_side(u64 port_id, Port const&, bool to_opener, StringView name, JsonObject payload);

    HashMap<String, Vector<RefPtr<WebContentPage>>> m_pages_with_injected_scripts;

    struct BackgroundHost {
        OwnPtr<HeadlessWebView> view;
        bool loaded { false };
        Vector<Function<void()>> on_load;
    };
    HashMap<String, BackgroundHost> m_background_hosts;
    Optional<Core::AnonymousBuffer> m_background_theme;
    HashTable<String> m_freshly_installed;
    bool m_background_pages_started { false };
    void start_background_page(String const& extension_id);
    void when_background_page_loaded(String const& extension_id, Function<void()>);

    // https://developer.chrome.com/docs/extensions/reference/api/action
    struct ActionState {
        Optional<String> badge_text;
        Optional<Gfx::Color> badge_background_color;
        Optional<String> title;
        Optional<String> popup;
        Optional<ByteBuffer> icon_png;
        bool enabled { true };
        HashMap<u64, String> badge_text_for_tab;
        HashMap<u64, String> title_for_tab;
        HashMap<u64, ByteBuffer> icon_png_for_tab;
    };
    HashMap<String, ActionState> m_actions;
    HashMap<u64, String> m_popup_views;
    void notify_toolbar_changed();

    Optional<Vector<TabLayout>> m_tab_layout;
    Optional<u64> m_focused_window_id;
    HashTable<u64> m_known_tabs;
    Optional<u64> m_active_tab_id;

    // https://developer.chrome.com/docs/extensions/develop/concepts/activeTab: only invoking an extension, with its
    // button in the toolbar or its popup, grants it the tab it was invoked in, and only until that tab shows a page of
    // another origin or closes. Selecting a tab grants nothing.
    struct ActiveTabGrant {
        u64 view_id { 0 };
        URL::Origin origin;
    };
    HashMap<String, ActiveTabGrant> m_active_tab_grants;
    void grant_active_tab(String const& extension_id, Optional<u64> tab_view_id);
    bool has_active_tab_grant(String const& extension_id, ViewImplementation const&) const;
};

}
