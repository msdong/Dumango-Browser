/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/Base64.h>
#include <AK/JsonArray.h>
#include <AK/LexicalPath.h>
#include <LibCore/EventLoop.h>
#include <LibCore/File.h>
#include <LibFileSystem/FileSystem.h>
#include <LibGfx/Bitmap.h>
#include <LibGfx/ImageFormats/PNGWriter.h>
#include <LibGfx/SystemTheme.h>
#include <LibURL/Parser.h>
#include <LibWebCommon/Extensions/MatchPattern.h>
#include <LibWebView/Application.h>
#include <LibWebView/CanonicalNavigable.h>
#include <LibWebView/CanonicalTraversable.h>
#include <LibWebView/ExtensionHost.h>
#include <LibWebView/ExtensionNetRequest.h>
#include <LibWebView/NotificationManager.h>
#include <LibWebView/Extensions.h>
#include <LibWebView/HeadlessWebView.h>
#include <LibWebView/Utilities.h>
#include <LibWebView/ViewImplementation.h>
#include <LibWebView/WebContentClient.h>
#include <LibWebView/WebContentPage.h>

namespace WebView {

NonnullOwnPtr<ExtensionHost> ExtensionHost::create(ByteString storage_directory)
{
    return adopt_own(*new ExtensionHost(move(storage_directory)));
}

ExtensionHost::~ExtensionHost() = default;

ExtensionHost::ExtensionHost(ByteString storage_directory)
    : m_storage_directory(move(storage_directory))
{
}

static bool is_persistent_area(StringView name)
{
    return name == "local"sv || name == "sync"sv;
}

ByteString ExtensionHost::file_for(StringView extension_id, StringView area) const
{
    return LexicalPath::join(m_storage_directory, ByteString::formatted("{}.{}.json", extension_id, area)).string();
}

ExtensionHost::Area& ExtensionHost::area(String const& extension_id, StringView name)
{
    auto key = MUST(String::formatted("{}/{}", extension_id, name));
    auto& area = m_areas.ensure(key);
    if (area.loaded)
        return area;
    area.loaded = true;
    // NB: The session area lives as long as the browser runs, as in Chrome.
    if (!is_persistent_area(name) || m_storage_directory.is_empty())
        return area;
    auto file = Core::File::open(file_for(extension_id, name), Core::File::OpenMode::Read);
    if (file.is_error())
        return area;
    auto contents = file.value()->read_until_eof();
    if (contents.is_error())
        return area;
    if (auto json = JsonValue::from_string(StringView { contents.value().bytes() }); !json.is_error() && json.value().is_object())
        area.items = json.value().as_object();
    if (name == "local"sv && Application::has_extension_net_request() && !Application::extension_net_request().has_saved_state(extension_id))
        repair_filter_list_choice(extension_id, area);
    return area;
}

// NB: Up to 2026.49.6 declarativeNetRequest only pretended to work, so uBlock Origin Lite kept "no filter lists" as its
//     choice. On its first start with real filter rules, it forgets that choice and picks its default lists again.
void ExtensionHost::repair_filter_list_choice(String const& extension_id, Area& area)
{
    auto config = area.items.get_object("rulesetConfig"sv);
    if (!config.has_value() || !config->get_string("version"sv).has_value())
        return;
    auto enabled = config->get_array("enabledRulesets"sv);
    if (!enabled.has_value() || !enabled->is_empty())
        return;
    area.items.remove("rulesetConfig"sv);
    area.items.remove("defaultRulesetIds"sv);
    (void)save(extension_id, "local"sv, area);
}

ErrorOr<void> ExtensionHost::save(String const& extension_id, StringView name, Area const& area) const
{
    if (!is_persistent_area(name) || m_storage_directory.is_empty())
        return {};
    return write_json_file(file_for(extension_id, name), area.items);
}

void ExtensionHost::forget_extension(StringView extension_id)
{
    if (Application::has_extension_net_request())
        Application::extension_net_request().forget_extension(extension_id);
    m_active_tab_grants.remove(MUST(String::from_utf8(extension_id)));
    for (auto name : { "local"sv, "sync"sv, "session"sv }) {
        m_areas.remove(MUST(String::formatted("{}/{}", extension_id, name)));
        if (is_persistent_area(name) && !m_storage_directory.is_empty())
            (void)FileSystem::remove(file_for(extension_id, name), FileSystem::RecursionMode::Disallowed);
    }
}

static Optional<StringView> area_name(JsonValue const& argument)
{
    if (!argument.is_object())
        return {};
    auto name = argument.as_object().get_string("area"sv);
    if (!name.has_value())
        return {};
    for (auto known : { "local"sv, "sync"sv, "session"sv }) {
        if (name->bytes_as_string_view() == known)
            return known;
    }
    return {};
}

// https://developer.chrome.com/docs/extensions/reference/api/storage#method-StorageArea-get: null means all items, a
// string one key, an array some keys, and an object keys with the defaults for those that are missing.
void ExtensionHost::storage_get(String const& extension_id, JsonValue const& argument, Reply reply)
{
    auto name = area_name(argument);
    if (!name.has_value())
        return reply({}, "Unbekannter Speicherbereich"_string);
    auto const& items = area(extension_id, *name).items;
    auto keys = argument.as_object().get("keys"sv);
    JsonObject result;
    if (!keys.has_value() || keys->is_null()) {
        result = items;
    } else if (keys->is_string()) {
        if (auto value = items.get(keys->as_string()); value.has_value())
            result.set(keys->as_string(), *value);
    } else if (keys->is_array()) {
        keys->as_array().for_each([&](JsonValue const& key) {
            if (!key.is_string())
                return;
            if (auto value = items.get(key.as_string()); value.has_value())
                result.set(key.as_string(), *value);
        });
    } else if (keys->is_object()) {
        keys->as_object().for_each_member([&](String const& key, JsonValue const& fallback) {
            auto value = items.get(key);
            result.set(key, value.has_value() ? *value : fallback);
        });
    }
    reply(result.serialized(), {});
}

void ExtensionHost::storage_set(String const& extension_id, JsonValue const& argument, Reply reply)
{
    auto name = area_name(argument);
    auto new_items = argument.is_object() ? argument.as_object().get_object("items"sv) : Optional<JsonObject const&> {};
    if (!name.has_value() || !new_items.has_value())
        return reply({}, "Ungültige Daten für den Speicher"_string);
    auto& stored = area(extension_id, *name);
    auto updated = stored.items;
    JsonObject changes;
    new_items->for_each_member([&](String const& key, JsonValue const& value) {
        JsonObject change;
        if (auto old_value = updated.get(key); old_value.has_value())
            change.set("oldValue"sv, *old_value);
        change.set("newValue"sv, value);
        changes.set(key, move(change));
        updated.set(key, value);
    });
    auto extension = Application::extension_store().find(extension_id);
    auto unlimited = extension.has_value() && extension->manifest.permissions.contains_slow("unlimitedStorage"_string);
    auto serialized = updated.serialized();
    if (serialized.bytes().size() > (unlimited ? unlimited_storage_quota : storage_quota))
        return reply({}, "Der Speicher der Erweiterung ist voll"_string);
    stored.items = move(updated);
    if (auto saved = save(extension_id, *name, stored); saved.is_error())
        return reply({}, "Der Speicher konnte nicht geschrieben werden"_string);
    reply({}, {});
    if (on_storage_changed && !changes.is_empty())
        on_storage_changed(extension_id, MUST(String::from_utf8(*name)), changes);
}

void ExtensionHost::storage_remove(String const& extension_id, JsonValue const& argument, Reply reply, bool clear)
{
    auto name = area_name(argument);
    if (!name.has_value())
        return reply({}, "Unbekannter Speicherbereich"_string);
    auto& stored = area(extension_id, *name);
    Vector<String> keys;
    if (clear) {
        stored.items.for_each_member([&](String const& key, JsonValue const&) { keys.append(key); });
    } else if (auto value = argument.as_object().get("keys"sv); value.has_value()) {
        if (value->is_string())
            keys.append(value->as_string());
        else if (value->is_array())
            value->as_array().for_each([&](JsonValue const& key) {
                if (key.is_string())
                    keys.append(key.as_string());
            });
    }
    JsonObject changes;
    for (auto const& key : keys) {
        auto old_value = stored.items.get(key);
        if (!old_value.has_value())
            continue;
        JsonObject change;
        change.set("oldValue"sv, *old_value);
        changes.set(key, move(change));
        stored.items.remove(key);
    }
    if (auto saved = save(extension_id, *name, stored); saved.is_error())
        return reply({}, "Der Speicher konnte nicht geschrieben werden"_string);
    reply({}, {});
    if (on_storage_changed && !changes.is_empty())
        on_storage_changed(extension_id, MUST(String::from_utf8(*name)), changes);
}

static bool contains_page(Vector<RefPtr<WebContentPage>> const& pages, WebContentPage const& page)
{
    return any_of(pages, [&](auto const& candidate) { return candidate.ptr() == &page; });
}

static String no_receiver_error()
{
    return "Could not establish connection. Receiving end does not exist."_string;
}

template<typename Callback>
static void for_each_open_page(Callback callback)
{
    WebContentClient::for_each_client([&](WebContentClient& client) {
        if (client.is_private() == IsPrivate::Yes)
            return IterationDecision::Continue;
        client.for_each_page([&](WebContentPage& page) {
            callback(page);
            return IterationDecision::Continue;
        });
        return IterationDecision::Continue;
    });
}

static Optional<ViewImplementation&> view_of(WebContentPage const& page)
{
    if (!page.has_traversable())
        return {};
    return page.traversable().view();
}

// https://developer.chrome.com/docs/extensions/reference/api/webNavigation#frame_ids: the top-level frame of a tab is 0,
// others have a positive number that stays the same while the frame lives.
static i64 frame_id_of(CanonicalNavigable const& navigable)
{
    if (navigable.is_top_level_traversable())
        return 0;
    return static_cast<i64>(Traits<Web::HTML::CrossProcessId>::hash(navigable.id()) & 0x3fffffff) + 1;
}

static Optional<i64> integer_of(JsonObject const& object, StringView key)
{
    auto value = object.get(key);
    if (!value.has_value() || !value->is_number())
        return {};
    return value->get_integer<i64>().value_or(static_cast<i64>(value->get_double_with_precision_loss().value_or(0)));
}

static JsonObject object_of(JsonValue const& value)
{
    return value.is_object() ? value.as_object() : JsonObject {};
}

static StringView platform_os()
{
#if defined(AK_OS_WINDOWS)
    return "win"sv;
#elif defined(AK_OS_MACOS)
    return "mac"sv;
#else
    return "linux"sv;
#endif
}

Optional<String> ExtensionHost::page_context_json(StringView extension_id, URL::URL const& page_url) const
{
    auto& store = Application::extension_store();
    auto extension = store.find(extension_id);
    if (!extension.has_value() || !extension->enabled)
        return {};
    auto const& manifest = extension->manifest;
    JsonObject context;
    context.set("id"sv, extension_id);
    context.set("kind"sv, "page"sv);
    context.set("manifest"sv, store.manifest_json_for(extension_id));
    context.set("messages"sv, store.messages_for(extension_id));
    JsonArray permissions;
    for (auto const& permission : manifest.permissions)
        permissions.must_append(permission);
    context.set("permissions"sv, move(permissions));
    JsonArray hosts;
    for (auto const& host : manifest.host_permissions)
        hosts.must_append(host);
    context.set("hostPermissions"sv, move(hosts));
    context.set("contentSecurityPolicy"sv, manifest.content_security_policy.value_or("script-src 'self' 'wasm-unsafe-eval'; object-src 'self'"_string));
    context.set("os"sv, platform_os());
    auto background = store.background_url(extension_id);
    context.set("isBackground"sv, background.has_value() && background->equals(page_url, URL::ExcludeFragment::Yes));
    context.set("isServiceWorker"sv, manifest.background_service_worker.has_value() && !manifest.background_page.has_value());
    return context.serialized();
}

bool ExtensionHost::may_see_url_of(String const& extension_id, URL::URL const& url) const
{
    auto extension = Application::extension_store().find(extension_id);
    if (!extension.has_value())
        return false;
    if (extension->manifest.has_permission("tabs"sv))
        return true;
    if (ExtensionStore::id_of(url) == extension_id)
        return true;
    return extension->manifest.has_host_permission(url);
}

bool ExtensionHost::may_see_url_of(String const& extension_id, ViewImplementation const& view) const
{
    return may_see_url_of(extension_id, view.url()) || has_active_tab_grant(extension_id, view);
}

void ExtensionHost::grant_active_tab(String const& extension_id, Optional<u64> tab_view_id)
{
    if (!tab_view_id.has_value())
        return;
    auto extension = Application::extension_store().find(extension_id);
    if (!extension.has_value() || !extension->manifest.has_permission("activeTab"sv))
        return;
    auto view = ViewImplementation::find_view_by_id(*tab_view_id);
    if (!view.has_value() || !view_counts_as_tab(*view))
        return;
    m_active_tab_grants.set(extension_id, { .view_id = *tab_view_id, .origin = view->url().origin() });
}

bool ExtensionHost::has_active_tab_grant(String const& extension_id, ViewImplementation const& view) const
{
    auto grant = m_active_tab_grants.get(extension_id);
    if (!grant.has_value() || grant->view_id != view.view_id())
        return false;
    // NB: An opaque origin is never the same as another, so a grant for one ends with the next navigation.
    return view.url().origin().is_same_origin(grant->origin);
}

Optional<URL::URL> ExtensionHost::resolve_extension_url(String const& extension_id, StringView url) const
{
    auto base = ExtensionStore::url_for(extension_id, ""sv);
    auto resolved = URL::Parser::basic_parse(url, base);
    if (!resolved.has_value())
        return {};
    // NB: An extension opens web pages and its own pages, never script URLs or the pages of other extensions.
    if (resolved->scheme().is_one_of("http"sv, "https"sv, "about"sv))
        return resolved;
    if (resolved->scheme() == "dumango-extension"sv && ExtensionStore::id_of(*resolved) == extension_id)
        return resolved;
    return {};
}

bool ExtensionHost::is_extension_view(ViewImplementation const& view) const
{
    if (m_popup_views.contains(view.view_id()))
        return true;
    for (auto const& [id, host] : m_background_hosts) {
        if (host.view && host.view->view_id() == view.view_id())
            return true;
    }
    return false;
}

Optional<u64> ExtensionHost::tab_id_for(Optional<ViewImplementation&> view) const
{
    if (!view.has_value() || !view_counts_as_tab(*view))
        return {};
    return view->view_id();
}

bool ExtensionHost::view_counts_as_tab(ViewImplementation const& view) const
{
    return view.is_private() == IsPrivate::No && !view.owner_view_id().has_value() && !view.is_hidden_host() && !is_extension_view(view);
}

void ExtensionHost::set_tab_layout(Vector<TabLayout> layout, Optional<u64> focused_window_id)
{
    m_tab_layout = move(layout);
    m_focused_window_id = focused_window_id;

    // https://developer.chrome.com/docs/extensions/reference/api/tabs#event-onActivated
    Optional<u64> active_tab;
    for (auto const& tab : *m_tab_layout) {
        if (tab.active && (!focused_window_id.has_value() || tab.window_id == *focused_window_id)) {
            active_tab = tab.view_id;
            break;
        }
    }
    if (active_tab == m_active_tab_id)
        return;
    m_active_tab_id = active_tab;
    if (!active_tab.has_value())
        return;
    auto layout_entry = layout_of(*active_tab);
    for (auto const& extension : Application::extension_store().extensions()) {
        if (!extension.enabled)
            continue;
        JsonObject info;
        info.set("tabId"sv, *active_tab);
        info.set("windowId"sv, layout_entry.has_value() ? layout_entry->window_id : 1);
        JsonArray args;
        args.must_append(move(info));
        broadcast_event(extension.id, "tabs.activated"sv, move(args));
    }
}

Vector<ExtensionHost::TabLayout> ExtensionHost::tab_layout() const
{
    Vector<TabLayout> layout;
    if (m_tab_layout.has_value()) {
        for (auto const& tab : *m_tab_layout) {
            auto view = ViewImplementation::find_view_by_id(tab.view_id);
            if (view.has_value() && view_counts_as_tab(*view))
                layout.append(tab);
        }
        return layout;
    }
    // NB: Without a UI that says how its tabs are laid out, as in headless mode, every view is a tab of one window.
    auto active = Application::the().active_web_view();
    u32 index = 0;
    ViewImplementation::for_each_view([&](ViewImplementation& view) {
        if (view_counts_as_tab(view))
            layout.append({ .view_id = view.view_id(), .window_id = 1, .index = index++, .active = active.has_value() && active->view_id() == view.view_id(), .pinned = false });
        return IterationDecision::Continue;
    });
    if (!active.has_value() && !layout.is_empty())
        layout.first().active = true;
    return layout;
}

Optional<ExtensionHost::TabLayout> ExtensionHost::layout_of(u64 view_id) const
{
    for (auto const& tab : tab_layout()) {
        if (tab.view_id == view_id)
            return tab;
    }
    return {};
}

Optional<u64> ExtensionHost::current_window_id(Caller const& caller) const
{
    if (caller.tab_id.has_value()) {
        if (auto layout = layout_of(*caller.tab_id); layout.has_value())
            return layout->window_id;
    }
    if (m_focused_window_id.has_value())
        return m_focused_window_id;
    auto layout = tab_layout();
    for (auto const& tab : layout) {
        if (tab.active)
            return tab.window_id;
    }
    if (!layout.is_empty())
        return layout.first().window_id;
    return {};
}

// https://developer.chrome.com/docs/extensions/reference/api/tabs#type-Tab
JsonObject ExtensionHost::tab_json(String const& extension_id, ViewImplementation const& view, Optional<TabLayout> const& layout) const
{
    JsonObject tab;
    tab.set("id"sv, view.view_id());
    tab.set("index"sv, layout.has_value() ? layout->index : 0);
    tab.set("windowId"sv, layout.has_value() ? layout->window_id : 1);
    tab.set("active"sv, layout.has_value() && layout->active);
    tab.set("highlighted"sv, layout.has_value() && layout->active);
    tab.set("selected"sv, layout.has_value() && layout->active);
    tab.set("pinned"sv, layout.has_value() && layout->pinned);
    tab.set("incognito"sv, false);
    tab.set("audible"sv, false);
    tab.set("discarded"sv, false);
    tab.set("autoDiscardable"sv, true);
    tab.set("groupId"sv, -1);
    tab.set("status"sv, view.is_loading() ? "loading"sv : "complete"sv);
    JsonObject muted_info;
    muted_info.set("muted"sv, false);
    tab.set("mutedInfo"sv, move(muted_info));
    auto url = view.url();
    if (may_see_url_of(extension_id, view)) {
        tab.set("url"sv, url.serialize());
        tab.set("title"sv, view.title().to_utf8());
    }
    return tab;
}

JsonObject ExtensionHost::window_json(String const& extension_id, u64 window_id, bool populate) const
{
    JsonObject window;
    window.set("id"sv, window_id);
    window.set("focused"sv, !m_focused_window_id.has_value() || *m_focused_window_id == window_id);
    window.set("incognito"sv, false);
    window.set("alwaysOnTop"sv, false);
    window.set("type"sv, "normal"sv);
    window.set("state"sv, "normal"sv);
    if (populate) {
        JsonArray tabs;
        for (auto const& tab : tab_layout()) {
            if (tab.window_id != window_id)
                continue;
            if (auto view = ViewImplementation::find_view_by_id(tab.view_id); view.has_value())
                tabs.must_append(tab_json(extension_id, *view, tab));
        }
        window.set("tabs"sv, move(tabs));
    }
    return window;
}

Vector<ExtensionHost::Target> ExtensionHost::extension_page_targets(StringView extension_id, Optional<Caller const&> excluded) const
{
    Vector<Target> targets;
    for_each_open_page([&](WebContentPage& page) {
        page.for_each_navigable_with_a_hosted_active_document([&](CanonicalNavigable const& navigable) {
            if (ExtensionStore::id_of(navigable.active_document_url()) != extension_id)
                return IterationDecision::Continue;
            if (excluded.has_value() && excluded->page.ptr() == &page && excluded->navigable_id == navigable.id())
                return IterationDecision::Continue;
            targets.append({ page, navigable.id() });
            return IterationDecision::Continue;
        });
    });
    return targets;
}

Vector<ExtensionHost::Target> ExtensionHost::tab_targets(u64 tab_id, Optional<i64> frame_id) const
{
    Vector<Target> targets;
    for_each_open_page([&](WebContentPage& page) {
        auto view = view_of(page);
        if (!view.has_value() || view->view_id() != tab_id)
            return;
        if (!frame_id.has_value()) {
            targets.append({ page, {} });
            return;
        }
        page.for_each_navigable_with_a_hosted_active_document([&](CanonicalNavigable const& navigable) {
            if (frame_id_of(navigable) == *frame_id)
                targets.append({ page, navigable.id() });
            return IterationDecision::Continue;
        });
    });
    return targets;
}

void ExtensionHost::broadcast_event(StringView extension_id, StringView name, JsonArray args)
{
    auto targets = extension_page_targets(extension_id);
    if (targets.is_empty())
        return;
    JsonObject payload;
    payload.set("name"sv, name);
    payload.set("args"sv, move(args));
    payload.set("to"sv, "page"sv);
    auto json = payload.serialized();
    auto id = MUST(String::from_utf8(extension_id));
    for (auto const& target : targets)
        target.page->async_dispatch_extension_event(id, "event"_string, json, 0, target.navigable_id);
}

// https://developer.chrome.com/docs/extensions/reference/api/runtime#type-MessageSender
JsonObject ExtensionHost::sender_for(String const& extension_id, Caller const& caller) const
{
    JsonObject sender;
    sender.set("id"sv, extension_id);
    sender.set("url"sv, caller.document_url.serialize());
    sender.set("origin"sv, caller.document_url.origin().serialize());
    if (caller.tab_id.has_value()) {
        if (auto view = ViewImplementation::find_view_by_id(*caller.tab_id); view.has_value()) {
            auto tab = tab_json(extension_id, *view, layout_of(*caller.tab_id));
            // NB: The sender's own URL is what the extension runs on, so it may know it.
            tab.set("url"sv, view->url().serialize());
            tab.set("title"sv, view->title().to_utf8());
            sender.set("tab"sv, move(tab));
        }
        if (auto navigable = caller.page->hosted_navigable(caller.navigable_id); navigable.has_value())
            sender.set("frameId"sv, frame_id_of(*navigable));
    }
    return sender;
}

void ExtensionHost::send_message(String const& extension_id, Caller const& caller, Vector<Target> targets, StringView to, JsonValue const& message, Reply reply)
{
    if (targets.is_empty())
        return reply({}, no_receiver_error());
    auto dispatch_id = m_next_dispatch_id++;
    PendingDispatch pending;
    pending.kind = PendingDispatch::Kind::Message;
    pending.extension_id = extension_id;
    pending.reply = move(reply);
    pending.outstanding_pages = static_cast<i64>(targets.size());
    for (auto const& target : targets)
        pending.pages.append(target.page);
    m_dispatches.set(dispatch_id, move(pending));

    JsonObject payload;
    payload.set("replyId"sv, dispatch_id);
    payload.set("message"sv, message);
    payload.set("sender"sv, sender_for(extension_id, caller));
    payload.set("to"sv, to);
    auto json = payload.serialized();
    for (auto const& target : targets)
        target.page->async_dispatch_extension_event(extension_id, "runtime.message"_string, json, dispatch_id, target.navigable_id);
}

void ExtensionHost::did_dispatch_event(WebContentPage& page, u64 dispatch_id, u32 receivers)
{
    auto pending = m_dispatches.get(dispatch_id);
    if (!pending.has_value() || !contains_page(pending->pages, page))
        return;
    pending->outstanding_pages--;
    pending->total_receivers += receivers;
    if (pending->kind == PendingDispatch::Kind::Message)
        pending->pending_receivers += receivers;
    finish_dispatch_if_done(dispatch_id);
}

void ExtensionHost::finish_dispatch_if_done(u64 dispatch_id)
{
    auto pending = m_dispatches.get(dispatch_id);
    if (!pending.has_value() || pending->outstanding_pages > 0 || pending->pending_receivers > 0)
        return;
    auto finished = m_dispatches.take(dispatch_id).release_value();
    if (finished.kind == PendingDispatch::Kind::Message) {
        // NB: Listeners heard the message, but none of them answered, which resolves with nothing.
        if (finished.total_receivers == 0)
            finished.reply({}, no_receiver_error());
        else
            finished.reply({}, {});
        return;
    }
    if (finished.kind == PendingDispatch::Kind::Connect && finished.total_receivers == 0) {
        auto port = m_ports.take(finished.port_id);
        if (!port.has_value())
            return;
        JsonObject payload;
        payload.set("portId"sv, finished.port_id);
        payload.set("side"sv, "receiver"sv);
        payload.set("error"sv, no_receiver_error());
        send_to_port_side(finished.port_id, *port, true, "port.disconnect"sv, move(payload));
    }
}

void ExtensionHost::reply_to_message(Caller const& caller, JsonValue const& argument, Reply reply)
{
    reply({}, {});
    auto object = object_of(argument);
    auto dispatch_id = integer_of(object, "replyId"sv);
    if (!dispatch_id.has_value())
        return;
    auto pending = m_dispatches.get(static_cast<u64>(*dispatch_id));
    if (!pending.has_value() || pending->kind != PendingDispatch::Kind::Message || !contains_page(pending->pages, *caller.page))
        return;
    if (!object.get_bool("responded"sv).value_or(false)) {
        pending->pending_receivers--;
        finish_dispatch_if_done(static_cast<u64>(*dispatch_id));
        return;
    }
    auto finished = m_dispatches.take(static_cast<u64>(*dispatch_id)).release_value();
    if (auto error = object.get_string("error"sv); error.has_value())
        return finished.reply({}, *error);
    auto response = object.get("response"sv);
    finished.reply(response.has_value() ? response->serialized() : "null"_string, {});
}

void ExtensionHost::connect(String const& extension_id, Caller const& caller, Vector<Target> targets, StringView to, String const& name, Reply reply)
{
    if (targets.is_empty())
        return reply({}, no_receiver_error());
    auto port_id = m_next_port_id++;
    Port port;
    port.extension_id = extension_id;
    port.opener = { caller.page, caller.navigable_id };
    for (auto const& target : targets)
        port.receivers.append({ target.page, target.navigable_id });
    m_ports.set(port_id, move(port));

    auto dispatch_id = m_next_dispatch_id++;
    PendingDispatch pending;
    pending.kind = PendingDispatch::Kind::Connect;
    pending.extension_id = extension_id;
    pending.outstanding_pages = static_cast<i64>(targets.size());
    pending.port_id = port_id;
    for (auto const& target : targets)
        pending.pages.append(target.page);
    m_dispatches.set(dispatch_id, move(pending));

    JsonObject result;
    result.set("portId"sv, port_id);
    reply(result.serialized(), {});

    JsonObject payload;
    payload.set("portId"sv, port_id);
    payload.set("name"sv, name);
    payload.set("sender"sv, sender_for(extension_id, caller));
    payload.set("to"sv, to);
    auto json = payload.serialized();
    for (auto const& target : targets)
        target.page->async_dispatch_extension_event(extension_id, "port.connect"_string, json, dispatch_id, target.navigable_id);
}

void ExtensionHost::send_to_port_side(u64, Port const& port, bool to_opener, StringView name, JsonObject payload)
{
    auto json = payload.serialized();
    auto send = [&](PortEndpoint const& endpoint) {
        if (endpoint.page && endpoint.page->is_open())
            endpoint.page->async_dispatch_extension_event(port.extension_id, MUST(String::from_utf8(name)), json, 0, endpoint.navigable_id);
    };
    if (to_opener) {
        send(port.opener);
        return;
    }
    for (auto const& receiver : port.receivers)
        send(receiver);
}

static bool endpoint_is(auto const& endpoint, ExtensionHost::Caller const& caller)
{
    if (endpoint.page.ptr() != caller.page.ptr())
        return false;
    return !endpoint.navigable_id.has_value() || *endpoint.navigable_id == caller.navigable_id;
}

void ExtensionHost::post_to_port(Caller const& caller, JsonValue const& argument, Reply reply)
{
    auto object = object_of(argument);
    auto port_id = integer_of(object, "portId"sv);
    auto side = object.get_string("side"sv);
    if (!port_id.has_value() || !side.has_value())
        return reply({}, "Ungültiger Port"_string);
    auto port = m_ports.get(static_cast<u64>(*port_id));
    if (!port.has_value())
        return reply({}, "Der Port ist getrennt"_string);
    bool from_opener = *side == "opener"sv;
    bool allowed = from_opener ? endpoint_is(port->opener, caller) : any_of(port->receivers, [&](auto const& receiver) { return endpoint_is(receiver, caller); });
    if (!allowed)
        return reply({}, "Ungültiger Port"_string);
    JsonObject payload;
    payload.set("portId"sv, *port_id);
    payload.set("side"sv, *side);
    payload.set("message"sv, object.get("message"sv).value_or(JsonValue {}));
    send_to_port_side(static_cast<u64>(*port_id), *port, !from_opener, "port.message"sv, move(payload));
    reply({}, {});
}

void ExtensionHost::disconnect_port(Caller const& caller, JsonValue const& argument, Reply reply)
{
    reply({}, {});
    auto object = object_of(argument);
    auto port_id = integer_of(object, "portId"sv);
    auto side = object.get_string("side"sv);
    if (!port_id.has_value() || !side.has_value())
        return;
    auto port = m_ports.get(static_cast<u64>(*port_id));
    if (!port.has_value())
        return;
    bool from_opener = *side == "opener"sv;
    if (from_opener ? !endpoint_is(port->opener, caller) : !any_of(port->receivers, [&](auto const& receiver) { return endpoint_is(receiver, caller); }))
        return;
    JsonObject payload;
    payload.set("portId"sv, *port_id);
    payload.set("side"sv, *side);
    send_to_port_side(static_cast<u64>(*port_id), *port, !from_opener, "port.disconnect"sv, move(payload));
    m_ports.remove(static_cast<u64>(*port_id));
}

void ExtensionHost::page_did_close(WebContentPage& page)
{
    Vector<u64> closed_ports;
    for (auto& [port_id, port] : m_ports) {
        if (port.opener.page.ptr() == &page) {
            JsonObject payload;
            payload.set("portId"sv, port_id);
            payload.set("side"sv, "opener"sv);
            port.opener.page = nullptr;
            send_to_port_side(port_id, port, false, "port.disconnect"sv, move(payload));
            closed_ports.append(port_id);
            continue;
        }
        auto receivers_before = port.receivers.size();
        port.receivers.remove_all_matching([&](auto const& receiver) { return receiver.page.ptr() == &page; });
        if (receivers_before != port.receivers.size() && port.receivers.is_empty()) {
            JsonObject payload;
            payload.set("portId"sv, port_id);
            payload.set("side"sv, "receiver"sv);
            send_to_port_side(port_id, port, true, "port.disconnect"sv, move(payload));
            closed_ports.append(port_id);
        }
    }
    for (auto port_id : closed_ports)
        m_ports.remove(port_id);

    Vector<u64> answered;
    for (auto& [dispatch_id, pending] : m_dispatches) {
        auto before = pending.pages.size();
        pending.pages.remove_all_matching([&](auto const& pending_page) { return pending_page.ptr() == &page; });
        auto removed = before - pending.pages.size();
        if (removed > 0) {
            pending.outstanding_pages -= static_cast<i64>(removed);
            pending.pending_receivers = 0;
            answered.append(dispatch_id);
        }
    }
    for (auto dispatch_id : answered)
        finish_dispatch_if_done(dispatch_id);

    for (auto& [id, pages] : m_pages_with_injected_scripts)
        pages.remove_all_matching([&](auto const& injected) { return injected.ptr() == &page; });
}

bool ExtensionHost::injected_scripts_into(StringView extension_id, WebContentPage const& page) const
{
    auto pages = m_pages_with_injected_scripts.get(extension_id);
    return pages.has_value() && any_of(*pages, [&](auto const& injected) { return injected.ptr() == &page; });
}

void ExtensionHost::tabs_query(String const& extension_id, Caller const& caller, JsonValue const& argument, Reply reply)
{
    auto query = object_of(argument);
    auto current_window = current_window_id(caller);
    JsonArray result;
    for (auto const& tab : tab_layout()) {
        auto view = ViewImplementation::find_view_by_id(tab.view_id);
        if (!view.has_value())
            continue;
        if (auto active = query.get_bool("active"sv); active.has_value() && *active != tab.active)
            continue;
        if (auto highlighted = query.get_bool("highlighted"sv); highlighted.has_value() && *highlighted != tab.active)
            continue;
        if (auto pinned = query.get_bool("pinned"sv); pinned.has_value() && *pinned != tab.pinned)
            continue;
        if (auto current = query.get_bool("currentWindow"sv); current.has_value() && *current != (current_window == tab.window_id))
            continue;
        if (auto last_focused = query.get_bool("lastFocusedWindow"sv); last_focused.has_value() && *last_focused != (current_window == tab.window_id))
            continue;
        if (auto window_id = integer_of(query, "windowId"sv); window_id.has_value()) {
            auto wanted = *window_id == -2 ? current_window.value_or(0) : static_cast<u64>(*window_id);
            if (wanted != tab.window_id)
                continue;
        }
        if (auto index = integer_of(query, "index"sv); index.has_value() && static_cast<u32>(*index) != tab.index)
            continue;
        if (auto status = query.get_string("status"sv); status.has_value() && *status != (view->is_loading() ? "loading"sv : "complete"sv))
            continue;
        if (auto audible = query.get_bool("audible"sv); audible.has_value() && *audible)
            continue;
        if (auto url = query.get("url"sv); url.has_value()) {
            Vector<String> patterns;
            if (url->is_string())
                patterns.append(url->as_string());
            else if (url->is_array())
                url->as_array().for_each([&](JsonValue const& value) {
                    if (value.is_string())
                        patterns.append(value.as_string());
                });
            if (!may_see_url_of(extension_id, *view) || !any_of(patterns, [&](auto const& pattern) { return Web::Extensions::match_pattern_matches(pattern, view->url()); }))
                continue;
        }
        if (auto title = query.get_string("title"sv); title.has_value()) {
            if (!may_see_url_of(extension_id, *view) || !Web::Extensions::glob_matches(*title, view->title().to_utf8()))
                continue;
        }
        result.must_append(tab_json(extension_id, *view, tab));
    }
    reply(result.serialized(), {});
}

void ExtensionHost::tabs_create(String const& extension_id, Caller const&, JsonValue const& argument, Reply reply)
{
    auto properties = object_of(argument);
    Optional<URL::URL> url;
    if (auto text = properties.get_string("url"sv); text.has_value()) {
        url = resolve_extension_url(extension_id, *text);
        if (!url.has_value())
            return reply({}, "Diese Adresse darf die Erweiterung nicht öffnen"_string);
    }
    auto activate = properties.get_bool("active"sv).value_or(properties.get_bool("selected"sv).value_or(true)) ? Web::HTML::ActivateTab::Yes : Web::HTML::ActivateTab::No;
    auto view = Application::the().open_blank_new_tab(activate);
    if (!view.has_value())
        return reply({}, "Der Tab konnte nicht geöffnet werden"_string);
    if (url.has_value())
        view->load_from_browser_ui(*url);
    m_known_tabs.set(view->view_id());
    reply(tab_json(extension_id, *view, layout_of(view->view_id())).serialized(), {});
}

void ExtensionHost::tabs_update(String const& extension_id, Caller const& caller, JsonValue const& argument, Reply reply)
{
    auto object = object_of(argument);
    Optional<u64> tab_id;
    if (auto id = integer_of(object, "tabId"sv); id.has_value())
        tab_id = static_cast<u64>(*id);
    else if (caller.tab_id.has_value())
        tab_id = caller.tab_id;
    else if (m_active_tab_id.has_value())
        tab_id = m_active_tab_id;
    else
        for (auto const& tab : tab_layout())
            if (tab.active)
                tab_id = tab.view_id;
    auto view = tab_id.has_value() ? ViewImplementation::find_view_by_id(*tab_id) : Optional<ViewImplementation&> {};
    if (!view.has_value() || !view_counts_as_tab(*view))
        return reply({}, "Kein Tab mit dieser Nummer"_string);
    auto properties = object.get_object("properties"sv).value_or({});
    if (auto text = properties.get_string("url"sv); text.has_value()) {
        auto url = resolve_extension_url(extension_id, *text);
        if (!url.has_value())
            return reply({}, "Diese Adresse darf die Erweiterung nicht öffnen"_string);
        view->load_from_browser_ui(*url);
    }
    if (properties.get_bool("active"sv).value_or(false) || properties.get_bool("highlighted"sv).value_or(false)) {
        if (view->on_activate_tab)
            view->on_activate_tab();
    }
    reply(tab_json(extension_id, *view, layout_of(view->view_id())).serialized(), {});
}

void ExtensionHost::tabs_execute(String const& extension_id, Caller const& caller, JsonValue const& argument, Reply reply, bool is_css)
{
    auto object = object_of(argument);
    Optional<u64> tab_id;
    if (auto id = integer_of(object, "tabId"sv); id.has_value())
        tab_id = static_cast<u64>(*id);
    else if (caller.tab_id.has_value())
        tab_id = caller.tab_id;
    else
        tab_id = m_active_tab_id;
    auto view = tab_id.has_value() ? ViewImplementation::find_view_by_id(*tab_id) : Optional<ViewImplementation&> {};
    if (!view.has_value() || !view_counts_as_tab(*view))
        return reply({}, "Kein Tab mit dieser Nummer"_string);

    // https://developer.chrome.com/docs/extensions/develop/concepts/declare-permissions: scripts go only into pages the
    // extension has permission for, or into a tab that activeTab granted it after the user invoked it there.
    auto& store = Application::extension_store();
    auto extension = store.find(extension_id);
    if (!extension.has_value())
        return reply({}, "Unbekannte Erweiterung"_string);
    bool permitted = extension->manifest.has_host_permission(view->url()) || has_active_tab_grant(extension_id, *view);
    if (!permitted)
        return reply({}, "Die Erweiterung hat keine Berechtigung für diese Seite"_string);

    Vector<String> sources;
    StringBuilder css;
    if (auto files = object.get_array("files"sv); files.has_value()) {
        for (auto const& file : files->values()) {
            if (!file.is_string())
                continue;
            auto path = file.as_string().bytes_as_string_view().trim("/"sv, TrimMode::Left);
            auto contents = store.read_file(extension_id, path);
            if (contents.is_error())
                return reply({}, MUST(String::formatted("Die Datei {} gibt es nicht", file.as_string())));
            auto text = String::from_utf8(StringView { contents.value().bytes() });
            if (text.is_error())
                return reply({}, "Die Datei ist kein UTF-8"_string);
            if (is_css)
                css.appendff("{}\n", text.value());
            else
                sources.append(text.release_value());
        }
    }
    if (auto code = object.get_string("code"sv); code.has_value()) {
        if (is_css)
            css.appendff("{}\n", *code);
        else
            sources.append(*code);
    }
    if (auto text = object.get_string("css"sv); text.has_value() && is_css)
        css.appendff("{}\n", *text);
    if (sources.is_empty() && css.is_empty())
        return reply(is_css ? Optional<String> {} : Optional<String> { "[]"_string }, {});

    Optional<i64> frame_id;
    if (auto id = integer_of(object, "frameId"sv); id.has_value())
        frame_id = *id;
    else if (auto ids = object.get_array("frameIds"sv); ids.has_value() && ids->size() == 1 && ids->at(0).is_number())
        frame_id = ids->at(0).get_integer<i64>().value_or(0);
    bool all_frames = object.get_bool("allFrames"sv).value_or(false);
    if (!all_frames && !frame_id.has_value())
        frame_id = 0;

    auto targets = tab_targets(view->view_id(), {});
    if (targets.is_empty())
        return reply({}, "Die Seite des Tabs ist nicht da"_string);

    // Permission for the tab's page covers only that page: every frame needs its own, as in Chrome, so an embedded page
    // of another website gets no scripts from an extension that may not access that website.
    auto active_tab_grant = m_active_tab_grants.get(extension_id);
    auto frame_is_permitted = [&](CanonicalNavigable const& navigable) {
        auto const& url = navigable.active_document_url();
        if (extension->manifest.has_host_permission(url))
            return true;
        auto const& origin = navigable.active_document().origin();
        // NB: A frame without an address of its own (about:blank, srcdoc, data:, blob:) counts as its origin, as with
        //     matchOriginAsFallback.
        if (!url.scheme().is_one_of("http"sv, "https"sv, "file"sv) && !origin.is_opaque()) {
            if (auto origin_url = URL::Parser::basic_parse(origin.serialize()); origin_url.has_value() && extension->manifest.has_host_permission(*origin_url))
                return true;
        }
        return active_tab_grant.has_value() && active_tab_grant->view_id == view->view_id() && origin.is_same_origin(active_tab_grant->origin);
    };
    struct FramesOfTarget {
        Vector<Web::HTML::CrossProcessId> navigable_ids;
        Vector<URL::Origin> origins;
    };
    Vector<FramesOfTarget> frames_of_targets;
    bool found_unpermitted_frame = false;
    bool found_permitted_frame = false;
    for (auto const& target : targets) {
        FramesOfTarget frames;
        target.page->for_each_navigable_with_a_hosted_active_document([&](CanonicalNavigable const& navigable) {
            if (frame_id.has_value() && frame_id_of(navigable) != *frame_id)
                return IterationDecision::Continue;
            if (!frame_is_permitted(navigable)) {
                found_unpermitted_frame = true;
                return IterationDecision::Continue;
            }
            found_permitted_frame = true;
            frames.navigable_ids.append(navigable.id());
            frames.origins.append(navigable.active_document().origin());
            return IterationDecision::Continue;
        });
        frames_of_targets.append(move(frames));
    }
    if (frame_id.has_value() && found_unpermitted_frame && !found_permitted_frame)
        return reply({}, "Die Erweiterung hat keine Berechtigung für diesen Frame"_string);

    auto dispatch_id = m_next_dispatch_id++;
    PendingDispatch pending;
    pending.kind = PendingDispatch::Kind::Scripts;
    pending.extension_id = extension_id;
    pending.outstanding_pages = static_cast<i64>(targets.size());
    pending.tab_id = view->view_id();
    bool with_frames = object.get_bool("withFrames"sv).value_or(false);
    pending.reply = [reply = move(reply), with_frames, is_css](Optional<String> result, String error) {
        if (is_css)
            return reply({}, move(error));
        if (with_frames || !result.has_value())
            return reply(move(result), move(error));
        // NB: tabs.executeScript answers the results alone, without the frames they came from.
        auto results = JsonValue::from_string(*result);
        JsonArray plain;
        if (!results.is_error() && results.value().is_array())
            results.value().as_array().for_each([&](JsonValue const& entry) {
                if (entry.is_object())
                    plain.must_append(entry.as_object().get("result"sv).value_or(JsonValue {}));
            });
        reply(plain.serialized(), move(error));
    };
    auto& injected = m_pages_with_injected_scripts.ensure(extension_id);
    for (auto const& target : targets) {
        pending.pages.append(target.page);
        if (!contains_page(injected, *target.page))
            injected.append(target.page);
    }
    m_dispatches.set(dispatch_id, move(pending));

    auto context = store.context_json_for(extension_id);
    // https://developer.chrome.com/docs/extensions/reference/api/scripting#type-ExecutionWorld
    bool main_world = object.get_string("world"sv).value_or({}) == "MAIN"sv;
    auto css_text = MUST(css.to_string());
    for (size_t index = 0; index < targets.size(); ++index) {
        auto const& target = targets[index];
        auto& frames = frames_of_targets[index];
        if (frames.navigable_ids.is_empty()) {
            did_run_scripts(*target.page, dispatch_id, {}, {});
            continue;
        }
        target.page->async_run_extension_scripts(dispatch_id, extension_id, context, main_world, sources, css_text, move(frames.navigable_ids), move(frames.origins));
    }
}

void ExtensionHost::did_run_scripts(WebContentPage& page, u64 dispatch_id, Vector<Web::HTML::CrossProcessId> const& navigable_ids, Vector<Optional<String>> const& results)
{
    auto pending = m_dispatches.get(dispatch_id);
    if (!pending.has_value() || pending->kind != PendingDispatch::Kind::Scripts || !contains_page(pending->pages, page))
        return;
    for (size_t index = 0; index < navigable_ids.size() && index < results.size(); ++index) {
        auto navigable = page.hosted_navigable(navigable_ids[index]);
        if (!navigable.has_value())
            continue;
        JsonObject entry;
        entry.set("frameId"sv, frame_id_of(*navigable));
        JsonValue value;
        if (results[index].has_value()) {
            if (auto parsed = JsonValue::from_string(*results[index]); !parsed.is_error())
                value = parsed.release_value();
        }
        entry.set("result"sv, move(value));
        pending->results.must_append(move(entry));
    }
    if (--pending->outstanding_pages > 0)
        return;
    auto finished = m_dispatches.take(dispatch_id).release_value();
    finished.reply(finished.results.serialized(), {});
}

void ExtensionHost::windows_call(String const& extension_id, Caller const& caller, StringView method, JsonValue const& argument, Reply reply)
{
    auto object = object_of(argument);
    bool populate = object.get_bool("populate"sv).value_or(false);
    auto current = current_window_id(caller).value_or(1);
    if (method == "windows.getCurrent"sv)
        return reply(window_json(extension_id, current, populate).serialized(), {});
    if (method == "windows.get"sv) {
        auto window_id = integer_of(object, "windowId"sv).value_or(-2);
        return reply(window_json(extension_id, window_id < 0 ? current : static_cast<u64>(window_id), populate).serialized(), {});
    }
    if (method == "windows.getAll"sv) {
        Vector<u64> window_ids;
        for (auto const& tab : tab_layout()) {
            if (!window_ids.contains_slow(tab.window_id))
                window_ids.append(tab.window_id);
        }
        JsonArray windows;
        for (auto window_id : window_ids)
            windows.must_append(window_json(extension_id, window_id, populate));
        return reply(windows.serialized(), {});
    }
    if (method == "windows.create"sv) {
        Optional<URL::URL> url;
        if (auto text = object.get_string("url"sv); text.has_value())
            url = resolve_extension_url(extension_id, *text);
        else if (auto urls = object.get_array("url"sv); urls.has_value() && !urls->is_empty() && urls->at(0).is_string())
            url = resolve_extension_url(extension_id, urls->at(0).as_string());
        if (!url.has_value())
            url = URL::about_blank();
        Application::the().open_url_in_new_window(*url, IsPrivate::No);
        JsonObject window;
        window.set("id"sv, 0);
        window.set("focused"sv, true);
        window.set("incognito"sv, false);
        window.set("type"sv, object.get_string("type"sv).value_or("normal"_string));
        window.set("tabs"sv, JsonArray {});
        return reply(window.serialized(), {});
    }
    if (method == "windows.remove"sv)
        return reply({}, {});
    reply({}, MUST(String::formatted("{} wird noch nicht unterstützt", method)));
}

void ExtensionHost::action_set(String const& extension_id, JsonValue const& argument, Reply reply)
{
    auto object = object_of(argument);
    auto method = object.get_string("method"sv).value_or({});
    auto details = object.get_object("details"sv).value_or({});
    auto tab_id = integer_of(details, "tabId"sv);
    auto& state = m_actions.ensure(extension_id);
    if (method == "badgeText"sv) {
        auto text = details.get_string("text"sv).value_or({});
        if (tab_id.has_value())
            state.badge_text_for_tab.set(static_cast<u64>(*tab_id), text);
        else
            state.badge_text = text;
    } else if (method == "badgeBackgroundColor"sv) {
        auto color = details.get("color"sv);
        if (color.has_value() && color->is_string()) {
            state.badge_background_color = Gfx::Color::from_string(color->as_string());
        } else if (color.has_value() && color->is_array() && color->as_array().size() >= 3) {
            auto component = [&](size_t index) { return static_cast<u8>(color->as_array().at(index).get_integer<i64>().value_or(0)); };
            state.badge_background_color = Gfx::Color { component(0), component(1), component(2) };
        }
    } else if (method == "badgeTextColor"sv) {
        // NB: The toolbar draws badge text in white, which reads well on the colors extensions choose.
    } else if (method == "title"sv) {
        auto title = details.get_string("title"sv).value_or({});
        if (tab_id.has_value())
            state.title_for_tab.set(static_cast<u64>(*tab_id), title);
        else
            state.title = title;
    } else if (method == "popup"sv) {
        auto popup = details.get_string("popup"sv).value_or({});
        state.popup = popup;
    } else if (method == "enabled"sv) {
        state.enabled = details.get_bool("enabled"sv).value_or(true);
    } else if (method == "icon"sv) {
        Optional<ByteBuffer> png;
        if (auto path = details.get_string("path"sv); path.has_value()) {
            auto bytes = Application::extension_store().read_file(extension_id, path->bytes_as_string_view().trim("/"sv, TrimMode::Left));
            if (!bytes.is_error())
                png = bytes.release_value();
        } else if (auto image = details.get_object("image"sv); image.has_value()) {
            auto width = integer_of(*image, "width"sv).value_or(0);
            auto height = integer_of(*image, "height"sv).value_or(0);
            auto data = image->get_array("data"sv);
            if (width > 0 && height > 0 && width <= 512 && height <= 512 && data.has_value() && data->size() == static_cast<size_t>(width * height * 4)) {
                auto bitmap = Gfx::Bitmap::create(Gfx::BitmapFormat::BGRA8888, { width, height });
                if (!bitmap.is_error()) {
                    for (i64 y = 0; y < height; ++y) {
                        for (i64 x = 0; x < width; ++x) {
                            auto offset = static_cast<size_t>((y * width + x) * 4);
                            auto byte = [&](size_t index) { return static_cast<u8>(data->at(offset + index).get_integer<i64>().value_or(0)); };
                            bitmap.value()->set_pixel(x, y, Gfx::Color { byte(0), byte(1), byte(2), byte(3) });
                        }
                    }
                    if (auto encoded = Gfx::PNGWriter::encode(*bitmap.value()); !encoded.is_error())
                        png = encoded.release_value();
                }
            }
        }
        if (png.has_value()) {
            if (tab_id.has_value())
                state.icon_png_for_tab.set(static_cast<u64>(*tab_id), png.release_value());
            else
                state.icon_png = png.release_value();
        }
    }
    reply({}, {});
    notify_toolbar_changed();
}

void ExtensionHost::action_get(String const& extension_id, JsonValue const& argument, Reply reply)
{
    auto object = object_of(argument);
    auto method = object.get_string("method"sv).value_or({});
    auto details = object.get_object("details"sv).value_or({});
    auto tab_id = integer_of(details, "tabId"sv);
    auto state = m_actions.get(extension_id);
    auto extension = Application::extension_store().find(extension_id);
    JsonValue value;
    if (method == "badgeText"sv) {
        String text;
        if (state.has_value()) {
            if (auto for_tab = tab_id.has_value() ? state->badge_text_for_tab.get(static_cast<u64>(*tab_id)) : Optional<String const&> {}; for_tab.has_value())
                text = *for_tab;
            else
                text = state->badge_text.value_or({});
        }
        value = text;
    } else if (method == "badgeBackgroundColor"sv || method == "badgeTextColor"sv) {
        auto color = state.has_value() ? state->badge_background_color.value_or(Gfx::Color { 0x66, 0x66, 0x66 }) : Gfx::Color { 0x66, 0x66, 0x66 };
        if (method == "badgeTextColor"sv)
            color = Gfx::Color::White;
        JsonArray components;
        components.must_append(color.red());
        components.must_append(color.green());
        components.must_append(color.blue());
        components.must_append(color.alpha());
        value = move(components);
    } else if (method == "title"sv) {
        String title = extension.has_value() ? extension->manifest.action_title.value_or(extension->manifest.name) : String {};
        if (state.has_value() && state->title.has_value())
            title = *state->title;
        if (state.has_value() && tab_id.has_value())
            if (auto for_tab = state->title_for_tab.get(static_cast<u64>(*tab_id)); for_tab.has_value())
                title = *for_tab;
        value = title;
    } else if (method == "popup"sv) {
        String popup;
        if (state.has_value() && state->popup.has_value())
            popup = state->popup->is_empty() ? String {} : ExtensionStore::url_for(extension_id, *state->popup).serialize();
        else if (extension.has_value() && extension->manifest.action_popup.has_value())
            popup = ExtensionStore::url_for(extension_id, *extension->manifest.action_popup).serialize();
        value = popup;
    }
    reply(value.serialized(), {});
}

bool ExtensionHost::has_popup(StringView extension_id, Optional<u64>) const
{
    auto extension = Application::extension_store().find(extension_id);
    if (!extension.has_value() || !extension->enabled)
        return false;
    if (auto state = m_actions.get(extension_id); state.has_value() && state->popup.has_value())
        return !state->popup->is_empty();
    return extension->manifest.action_popup.has_value();
}

void ExtensionHost::show_popup_in_view(StringView extension_id, ViewImplementation& view, Optional<u64> tab_view_id)
{
    if (!has_popup(extension_id, tab_view_id))
        return;
    auto extension = Application::extension_store().find(extension_id);
    String path;
    if (auto state = m_actions.get(extension_id); state.has_value() && state->popup.has_value())
        path = *state->popup;
    else
        path = *extension->manifest.action_popup;
    auto id = MUST(String::from_utf8(extension_id));
    // NB: Opening the popup is invoking the extension, as pressing its button is.
    grant_active_tab(id, tab_view_id);
    m_popup_views.set(view.view_id(), move(id));
    view.load_from_browser_ui(ExtensionStore::url_for(extension_id, path));
}

void ExtensionHost::action_clicked(StringView extension_id, Optional<u64> tab_view_id)
{
    if (has_popup(extension_id, tab_view_id))
        return;
    auto id = MUST(String::from_utf8(extension_id));
    if (auto state = m_actions.get(id); state.has_value() && !state->enabled)
        return;
    JsonArray args;
    if (tab_view_id.has_value()) {
        if (auto view = ViewImplementation::find_view_by_id(*tab_view_id); view.has_value()) {
            // NB: Pressing the button grants activeTab, so an extension that asked for it may know the tab's address.
            grant_active_tab(id, tab_view_id);
            args.must_append(tab_json(id, *view, layout_of(*tab_view_id)));
        }
    }
    when_background_page_loaded(id, [this, id, args = move(args)]() mutable {
        broadcast_event(id, "action.clicked"sv, move(args));
    });
}

String ExtensionHost::toolbar_json() const
{
    JsonArray buttons;
    if (Application::the().is_banking_profile())
        return buttons.serialized();
    for (auto const& extension : Application::extension_store().extensions()) {
        // NB: The extensions menu lists every enabled extension; only those with an action can sit in the toolbar.
        if (!extension.enabled)
            continue;
        JsonObject button;
        button.set("id"sv, extension.id);
        button.set("name"sv, extension.manifest.name);
        button.set("hasAction"sv, extension.manifest.has_action);
        button.set("pinned"sv, extension.pinned);
        button.set("hasOptions"sv, extension.manifest.options_page.has_value());
        button.set("webStore"sv, extension.from_web_store);
        button.set("unpacked"sv, extension.unpacked_path.has_value());
        auto state = m_actions.get(extension.id);
        button.set("title"sv, state.has_value() && state->title.has_value() ? *state->title : extension.manifest.action_title.value_or(extension.manifest.name));
        button.set("badge"sv, state.has_value() ? state->badge_text.value_or({}) : String {});
        auto color = state.has_value() && state->badge_background_color.has_value() ? *state->badge_background_color : Gfx::Color { 0x66, 0x66, 0x66 };
        button.set("badgeColor"sv, color.to_string_without_alpha());
        JsonObject tab_badges;
        if (state.has_value()) {
            for (auto const& [tab, text] : state->badge_text_for_tab)
                tab_badges.set(String::number(tab), text);
        }
        // https://developer.chrome.com/docs/extensions/reference/api/declarativeNetRequest#method-setExtensionActionOptions:
        // the count of a tab's blocked requests, where the extension set no text of its own for the tab.
        if (Application::has_extension_net_request()) {
            Application::extension_net_request().for_each_action_count(extension.id, [&](u64 tab, u32 count) {
                auto key = String::number(tab);
                if (count != 0 && !tab_badges.has(key))
                    tab_badges.set(key, String::number(count));
            });
        }
        button.set("tabBadges"sv, move(tab_badges));
        button.set("hasPopup"sv, has_popup(extension.id, {}));
        button.set("enabled"sv, !state.has_value() || state->enabled);
        Optional<ByteBuffer> icon;
        if (state.has_value() && state->icon_png.has_value())
            icon = *state->icon_png;
        else if (auto path = extension.manifest.action_icon.has_value() ? extension.manifest.action_icon : extension.manifest.icon; path.has_value())
            if (auto bytes = Application::extension_store().read_file(extension.id, *path); !bytes.is_error())
                icon = bytes.release_value();
        if (icon.has_value() && icon->size() <= 512 * KiB)
            button.set("icon"sv, MUST(encode_base64(icon->bytes())));
        buttons.must_append(move(button));
    }
    return buttons.serialized();
}

void ExtensionHost::notify_toolbar_changed()
{
    if (on_toolbar_change)
        on_toolbar_change();
}

void ExtensionHost::view_did_change(ViewImplementation& view, bool url_changed, bool title_changed, bool loading_changed)
{
    if (url_changed) {
        m_active_tab_grants.remove_all_matching([&](auto const&, auto const& grant) {
            return grant.view_id == view.view_id() && !view.url().origin().is_same_origin(grant.origin);
        });
        if (auto tab = tab_id_for(view); tab.has_value() && Application::has_extension_net_request())
            Application::extension_net_request().tab_did_navigate(*tab);
    }
    if (!view_counts_as_tab(view) || m_background_hosts.is_empty())
        return;
    bool is_new = !m_known_tabs.contains(view.view_id());
    if (is_new)
        m_known_tabs.set(view.view_id());
    auto layout = layout_of(view.view_id());
    for (auto const& extension : Application::extension_store().extensions()) {
        if (!extension.enabled || !m_background_hosts.contains(extension.id))
            continue;
        auto tab = tab_json(extension.id, view, layout);
        if (is_new) {
            JsonArray args;
            args.must_append(tab);
            broadcast_event(extension.id, "tabs.created"sv, move(args));
        }
        JsonObject change;
        if (loading_changed)
            change.set("status"sv, view.is_loading() ? "loading"sv : "complete"sv);
        bool may_see = may_see_url_of(extension.id, view);
        if (url_changed && may_see)
            change.set("url"sv, view.url().serialize());
        if (title_changed && may_see)
            change.set("title"sv, view.title().to_utf8());
        if (change.is_empty())
            continue;
        JsonArray args;
        args.must_append(view.view_id());
        args.must_append(move(change));
        args.must_append(move(tab));
        broadcast_event(extension.id, "tabs.updated"sv, move(args));
    }
}

void ExtensionHost::view_did_close(u64 view_id)
{
    m_active_tab_grants.remove_all_matching([&](auto const&, auto const& grant) { return grant.view_id == view_id; });
    if (m_popup_views.remove(view_id))
        return;
    if (!m_known_tabs.remove(view_id))
        return;
    for (auto& [id, state] : m_actions) {
        state.badge_text_for_tab.remove(view_id);
        state.title_for_tab.remove(view_id);
        state.icon_png_for_tab.remove(view_id);
    }
    for (auto const& extension : Application::extension_store().extensions()) {
        if (!extension.enabled || !m_background_hosts.contains(extension.id))
            continue;
        JsonObject info;
        info.set("windowId"sv, 1);
        info.set("isWindowClosing"sv, false);
        JsonArray args;
        args.must_append(view_id);
        args.must_append(move(info));
        broadcast_event(extension.id, "tabs.removed"sv, move(args));
    }
}

void ExtensionHost::start_background_pages()
{
    // NB: The banking window runs no extensions.
    if (Application::the().is_banking_profile())
        return;
    m_background_pages_started = true;
    listen_for_notification_events();
    for (auto const& extension : Application::extension_store().extensions()) {
        if (extension.enabled)
            start_background_page(extension.id);
    }
}

void ExtensionHost::start_background_page(String const& extension_id)
{
    if (Application::the().is_banking_profile() || m_background_hosts.contains(extension_id))
        return;
    auto url = Application::extension_store().background_url(extension_id);
    if (!url.has_value())
        return;
    if (!m_background_theme.has_value()) {
        auto theme_path = LexicalPath::join(WebView::s_ladybird_resource_root, "themes"sv, "Default.ini"sv);
        auto theme = Gfx::load_system_theme(theme_path.string());
        if (theme.is_error())
            return;
        m_background_theme = theme.release_value();
    }
    auto page = Application::the().open_page_for_push_host(url->origin());
    if (page.is_error()) {
        warnln("Unable to start the background page of an extension: {}", page.error());
        return;
    }
    auto view = HeadlessWebView::create_for_traversable(*m_background_theme, page.value()->traversable());
    view->add_navigation_listener({
        .on_load_start = {},
        .on_load_finish = [this, extension_id](URL::URL const&) {
            auto host = m_background_hosts.get(extension_id);
            if (!host.has_value() || host->loaded)
                return;
            host->loaded = true;
            // https://developer.chrome.com/docs/extensions/reference/api/runtime#event-onInstalled, and onStartup as the
            // browser starts with the extension.
            if (m_freshly_installed.remove(extension_id)) {
                JsonObject details;
                details.set("reason"sv, "install"sv);
                JsonArray args;
                args.must_append(move(details));
                broadcast_event(extension_id, "runtime.installed"sv, move(args));
            } else {
                broadcast_event(extension_id, "runtime.startup"sv, {});
            }
            auto callbacks = move(host->on_load);
            for (auto& callback : callbacks)
                callback();
        },
    });
    auto& host = m_background_hosts.ensure(extension_id);
    host.view = move(view);
    host.view->load_from_browser_ui(*url);
}

void ExtensionHost::when_background_page_loaded(String const& extension_id, Function<void()> callback)
{
    auto host = m_background_hosts.get(extension_id);
    if (!host.has_value() || host->loaded)
        return callback();
    host->on_load.append(move(callback));
}

void ExtensionHost::extensions_did_change()
{
    auto& store = Application::extension_store();
    Vector<String> stopped;
    for (auto const& [id, host] : m_background_hosts) {
        auto extension = store.find(id);
        if (!extension.has_value() || !extension->enabled || !store.background_url(id).has_value())
            stopped.append(id);
    }
    for (auto const& id : stopped)
        m_background_hosts.remove(id);
    m_actions.remove_all_matching([&](auto const& id, auto const&) {
        auto extension = store.find(id);
        return !extension.has_value() || !extension->enabled;
    });
    for (auto const& id : stopped)
        NotificationManager::the().extension_did_go_away(id);
    if (m_background_pages_started)
        start_background_pages();
    notify_toolbar_changed();
}

void ExtensionHost::did_install_extension(String const& extension_id)
{
    // NB: An update restarts the background page with the new scripts.
    m_background_hosts.remove(extension_id);
    m_freshly_installed.set(extension_id);
    m_actions.remove(extension_id);
    m_background_pages_started = true;
    start_background_page(extension_id);
    notify_toolbar_changed();
}

void ExtensionHost::handle_call(String const& extension_id, Caller const& caller, StringView method, JsonValue const& argument, Reply reply)
{
    if (method.starts_with("storage."sv)) {
        if (method == "storage.get"sv)
            return storage_get(extension_id, argument, move(reply));
        if (method == "storage.set"sv)
            return storage_set(extension_id, argument, move(reply));
        if (method == "storage.remove"sv)
            return storage_remove(extension_id, argument, move(reply), false);
        if (method == "storage.clear"sv)
            return storage_remove(extension_id, argument, move(reply), true);
    }
    if (method == "runtime.reply"sv)
        return reply_to_message(caller, argument, move(reply));
    if (method == "port.post"sv)
        return post_to_port(caller, argument, move(reply));
    if (method == "port.disconnect"sv)
        return disconnect_port(caller, argument, move(reply));
    if (method == "runtime.sendMessage"sv) {
        auto message = object_of(argument).get("message"sv).value_or(JsonValue {});
        // NB: A content script may message before the background page has started, as the browser starts up.
        return when_background_page_loaded(extension_id, [this, extension_id, caller, message = move(message), reply = move(reply)]() mutable {
            send_message(extension_id, caller, extension_page_targets(extension_id, caller), "page"sv, message, move(reply));
        });
    }
    if (method == "runtime.connect"sv) {
        auto object = object_of(argument);
        auto name = object.get_string("name"sv).value_or({});
        if (auto tab_id = integer_of(object, "tabId"sv); tab_id.has_value() && caller.is_extension_page)
            return connect(extension_id, caller, tab_targets(static_cast<u64>(*tab_id), integer_of(object, "frameId"sv)), "content"sv, name, move(reply));
        return when_background_page_loaded(extension_id, [this, extension_id, caller, name, reply = move(reply)]() mutable {
            connect(extension_id, caller, extension_page_targets(extension_id, caller), "page"sv, name, move(reply));
        });
    }

    // NB: Everything else is for the extension's own pages, not for its content scripts.
    if (!caller.is_extension_page)
        return reply({}, MUST(String::formatted("{} steht Content-Scripts nicht zur Verfügung", method)));

    auto object = object_of(argument);
    if (method == "tabs.query"sv)
        return tabs_query(extension_id, caller, argument, move(reply));
    if (method == "tabs.get"sv || method == "tabs.getCurrent"sv) {
        Optional<u64> tab_id = caller.tab_id;
        if (method == "tabs.get"sv) {
            auto id = integer_of(object, "tabId"sv);
            tab_id = id.has_value() ? Optional<u64> { static_cast<u64>(*id) } : Optional<u64> {};
        }
        auto view = tab_id.has_value() ? ViewImplementation::find_view_by_id(*tab_id) : Optional<ViewImplementation&> {};
        if (!view.has_value() || !view_counts_as_tab(*view)) {
            if (method == "tabs.getCurrent"sv)
                return reply({}, {});
            return reply({}, "Kein Tab mit dieser Nummer"_string);
        }
        return reply(tab_json(extension_id, *view, layout_of(*tab_id)).serialized(), {});
    }
    if (method == "tabs.create"sv)
        return tabs_create(extension_id, caller, argument, move(reply));
    if (method == "tabs.duplicate"sv) {
        auto view = ViewImplementation::find_view_by_id(static_cast<u64>(integer_of(object, "tabId"sv).value_or(-1)));
        if (!view.has_value() || !view_counts_as_tab(*view))
            return reply({}, "Kein Tab mit dieser Nummer"_string);
        JsonObject properties;
        properties.set("url"sv, view->url().serialize());
        return tabs_create(extension_id, caller, properties, move(reply));
    }
    if (method == "tabs.update"sv)
        return tabs_update(extension_id, caller, argument, move(reply));
    if (method == "tabs.remove"sv) {
        if (auto ids = object.get_array("tabIds"sv); ids.has_value()) {
            for (auto const& id : ids->values()) {
                auto view = ViewImplementation::find_view_by_id(static_cast<u64>(id.get_integer<i64>().value_or(-1)));
                if (view.has_value() && view_counts_as_tab(*view) && view->on_close)
                    view->on_close();
            }
        }
        return reply({}, {});
    }
    if (method == "tabs.reload"sv) {
        Optional<u64> tab_id = caller.tab_id.has_value() ? caller.tab_id : m_active_tab_id;
        if (auto id = integer_of(object, "tabId"sv); id.has_value())
            tab_id = static_cast<u64>(*id);
        auto view = tab_id.has_value() ? ViewImplementation::find_view_by_id(*tab_id) : Optional<ViewImplementation&> {};
        if (view.has_value() && view_counts_as_tab(*view))
            view->reload(object.get_bool("bypassCache"sv).value_or(false) ? BypassCache::Yes : BypassCache::No);
        return reply({}, {});
    }
    if (method == "tabs.sendMessage"sv) {
        auto tab_id = integer_of(object, "tabId"sv);
        if (!tab_id.has_value())
            return reply({}, no_receiver_error());
        return send_message(extension_id, caller, tab_targets(static_cast<u64>(*tab_id), integer_of(object, "frameId"sv)), "content"sv, object.get("message"sv).value_or(JsonValue {}), move(reply));
    }
    if (method == "tabs.executeScript"sv)
        return tabs_execute(extension_id, caller, argument, move(reply), false);
    if (method == "tabs.insertCSS"sv)
        return tabs_execute(extension_id, caller, argument, move(reply), true);
    if (method.starts_with("windows."sv))
        return windows_call(extension_id, caller, method, argument, move(reply));
    if (method == "action.set"sv)
        return action_set(extension_id, argument, move(reply));
    if (method == "action.get"sv)
        return action_get(extension_id, argument, move(reply));
    if (method == "runtime.openOptionsPage"sv) {
        auto extension = Application::extension_store().find(extension_id);
        if (!extension.has_value() || !extension->manifest.options_page.has_value())
            return reply({}, "Die Erweiterung hat keine Einstellungsseite"_string);
        Application::the().activate_or_open_tab_with_url(ExtensionStore::url_for(extension_id, *extension->manifest.options_page));
        return reply({}, {});
    }
    if (method == "runtime.reload"sv) {
        reply({}, {});
        m_background_hosts.remove(extension_id);
        start_background_page(extension_id);
        return;
    }
    if (method == "webNavigation.getFrame"sv || method == "webNavigation.getAllFrames"sv) {
        auto tab_id = integer_of(object, "tabId"sv);
        auto view = tab_id.has_value() ? ViewImplementation::find_view_by_id(static_cast<u64>(*tab_id)) : Optional<ViewImplementation&> {};
        if (!view.has_value() || !view_counts_as_tab(*view) || !view->has_traversable())
            return reply(method == "webNavigation.getFrame"sv ? Optional<String> { "null"_string } : Optional<String> { "[]"_string }, {});
        auto wanted = integer_of(object, "frameId"sv);
        JsonArray frames;
        Optional<JsonObject> found;
        auto add = [&](auto& self, CanonicalNavigable const& navigable) -> void {
            JsonObject frame;
            frame.set("frameId"sv, frame_id_of(navigable));
            frame.set("parentFrameId"sv, navigable.parent() ? frame_id_of(*navigable.parent()) : -1);
            auto const& url = navigable.active_document_url();
            frame.set("url"sv, may_see_url_of(extension_id, url) ? url.serialize() : String {});
            frame.set("errorOccurred"sv, false);
            if (wanted.has_value() && *wanted == frame_id_of(navigable))
                found = frame;
            frames.must_append(move(frame));
            for (auto const& child : navigable.children())
                self(self, *child);
        };
        add(add, view->traversable());
        if (method == "webNavigation.getFrame"sv)
            return reply(found.has_value() ? found->serialized() : "null"_string, {});
        return reply(frames.serialized(), {});
    }
    if (method == "popup.size"sv) {
        // NB: Only the page in the extension's own popup sizes it, within what Chrome allows.
        auto view_id = caller.page->view().view_id();
        if (caller.is_extension_page && m_popup_views.get(view_id) == extension_id) {
            auto object = object_of(argument);
            auto width = clamp(object.get_integer<int>("width"sv).value_or(0), 25, 800);
            auto height = clamp(object.get_integer<int>("height"sv).value_or(0), 25, 600);
            Application::the().extension_popup_did_measure(view_id, width, height);
        }
        return reply({}, {});
    }
    if (method == "permissions.request"sv || method == "permissions.remove"sv)
        return permissions_call(extension_id, caller, method, argument, move(reply));
    if (method.starts_with("notifications."sv))
        return notifications_call(extension_id, method, argument, move(reply));
    if (method.starts_with("declarativeNetRequest."sv) && Application::has_extension_net_request())
        return Application::extension_net_request().handle_call(extension_id, method.substring_view("declarativeNetRequest."sv.length()), argument, move(reply));
    reply({}, MUST(String::formatted("{} wird noch nicht unterstützt", method)));
}

}
