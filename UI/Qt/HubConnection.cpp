/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/JsonValue.h>
#include <LibCore/Process.h>
#include <LibGamepad/SDLGamepadSource.h>
#include <LibURL/Parser.h>
#include <LibWebView/CrashReportOutbox.h>
#include <LibWebView/FaviconStore.h>
#include <LibWebView/HistoryStore.h>
#include <LibWebView/MicrophoneAuthorizer.h>
#include <UI/Qt/Application.h>
#include <UI/Qt/ApplicationActions.h>
#include <UI/Qt/Bookmarks.h>
#include <AK/QuickSort.h>
#include <UI/Qt/ExtensionButtons.h>
#include <UI/Qt/HubConnection.h>
#include <UI/Qt/VideoCapture.h>
#include <UI/Qt/WebAppLauncher.h>
#include <UI/Qt/WindowToolbar.h>
#include <UI/Qt/RemoteDownloads.h>
#include <UI/Qt/RemoteView.h>
#include <UI/Qt/Tab.h>
#include <UI/Qt/StringUtils.h>
#include <UI/Qt/WebUIPage.h>
#include <LibWebView/Profile.h>
#include <QCoreApplication>
#include <QDir>
#include <QFileDialog>
#include <QStandardPaths>
#include <QFile>
#include <QProcess>
#include <memory>

namespace Ladybird {

static HubConnection* s_the;

HubConnection::HubConnection(NonnullOwnPtr<IPC::Transport> transport)
    : IPC::ConnectionToServer<HubClientEndpoint, HubServerEndpoint>(*this, move(transport))
{
    s_the = this;
}

HubConnection::~HubConnection()
{
    // NB: A connection can outlive the one that took its place, as when a launch connects to a second Hub.
    if (s_the == this)
        s_the = nullptr;
}

HubConnection& HubConnection::the()
{
    return *s_the;
}

HubConnection* HubConnection::the_if_connected()
{
    return s_the;
}

void HubConnection::did_initialize()
{
    m_did_initialize = true;
    set_peer_owns_this_process(true);
}

void HubConnection::die()
{
    // NB: A Hub that ends before answering initialize() has just found that there is nothing for us to do.
    if (!m_did_initialize)
        return;

    // The UI has nothing left to show without the Hub.
    Core::Process::terminate_immediately(1);
}

void HubConnection::crash_reports_changed()
{
#ifdef LADYBIRD_HUB_IN_OWN_PROCESS
    // NB: The Hub has an outbox of its own, and it is that one that saw the change. In one process there is only the one,
    //     which has told its observers already, and telling them again here would have the Hub send this once more.
    WebView::CrashReportOutbox::the().reports_changed();
#endif
}

u64 HubConnection::fetch_search_suggestions(String engine_name, String query, WebView::IsPrivate is_private, Function<void(RequestResponse)> on_response)
{
    auto request_id = m_next_request_id++;
    m_requests.set(request_id, move(on_response));
    async_fetch_search_suggestions(request_id, move(engine_name), move(query), is_private);
    return request_id;
}

u64 HubConnection::post_report(URL::URL const& url, Vector<HTTP::Header> headers, ByteString body, Function<void(RequestResponse)> on_response)
{
    auto request_id = m_next_request_id++;
    m_requests.set(request_id, move(on_response));
    async_post_report(request_id, url, move(headers), move(body));
    return request_id;
}

void HubConnection::stop_request(u64 request_id)
{
    m_requests.remove(request_id);
    async_stop_request(request_id);
}

void HubConnection::request_finished(u64 request_id, bool had_network_error, Optional<u32> response_code, Vector<HTTP::Header> response_headers, ByteString body)
{
    if (auto on_response = m_requests.take(request_id); on_response.has_value())
        (*on_response)({ .had_network_error = had_network_error, .response_code = response_code, .headers = move(response_headers), .body = move(body) });
}

void HubConnection::view_install_backing_stores(u64 view_id, u64 page_id, Vector<i32> bitmap_ids, Vector<Gfx::SharedImage> backing_stores)
{
    if (auto* view = RemoteView::find(view_id))
        view->did_install_backing_stores(page_id, move(bitmap_ids), move(backing_stores));
    else if (!bitmap_ids.is_empty())
        RemoteView::release_backing_store_to_page(page_id, bitmap_ids[0]);
}

void HubConnection::view_add_backing_stores(u64 view_id, Vector<i32> bitmap_ids, Vector<Gfx::SharedImage> backing_stores)
{
    if (auto* view = RemoteView::find(view_id))
        view->did_add_backing_stores(move(bitmap_ids), move(backing_stores));
}

void HubConnection::view_retire_backing_stores(u64 view_id, Vector<i32> bitmap_ids)
{
    if (auto* view = RemoteView::find(view_id))
        view->did_retire_backing_stores(bitmap_ids);
}

void HubConnection::view_present_backing_store(u64 view_id, u64 page_id, i32 bitmap_id, Gfx::IntSize size, double device_pixel_ratio)
{
    if (auto* view = RemoteView::find(view_id))
        view->did_present_backing_store(page_id, bitmap_id, size, device_pixel_ratio);
    else
        RemoteView::release_backing_store_to_page(page_id, bitmap_id);
}

void HubConnection::view_accept_presented_backing_store(u64 view_id, i32 bitmap_id, Gfx::IntRect damage_rect)
{
    if (auto* view = RemoteView::find(view_id))
        view->did_accept_backing_store(bitmap_id, damage_rect);
}

void HubConnection::view_keep_front_backing_store_as_backup(u64 view_id)
{
    if (auto* view = RemoteView::find(view_id))
        view->did_keep_front_backing_store_as_backup();
}

void HubConnection::view_clear_backup_backing_store(u64 view_id)
{
    if (auto* view = RemoteView::find(view_id))
        view->did_clear_backup_backing_store();
}

void HubConnection::view_clear_backing_stores(u64 view_id)
{
    if (auto* view = RemoteView::find(view_id))
        view->did_clear_backing_stores();
}

void HubConnection::view_set_remote_layer(u64 view_id, Compositing::RemoteLayerHostHandle host_handle)
{
    if (auto* view = RemoteView::find(view_id))
        view->did_set_remote_layer(host_handle);
}

void HubConnection::view_did_present_frame_in_remote_layer(u64 view_id, Gfx::IntSize size, double device_pixel_ratio)
{
    if (auto* view = RemoteView::find(view_id))
        view->did_present_frame_in_remote_layer(size, device_pixel_ratio);
}

void HubConnection::view_did_take_frame_snapshot(u64 view_id, u64 request_id, Optional<Gfx::ShareableBitmap> snapshot)
{
    if (auto* view = RemoteView::find(view_id))
        view->did_take_frame_snapshot(request_id, move(snapshot));
}

void HubConnection::view_finish_handling_key_event(u64 view_id, u64 input_id, Web::KeyEvent event)
{
    if (auto* view = RemoteView::find(view_id))
        view->did_finish_handling_key_event(input_id, move(event));
}

void HubConnection::view_finish_handling_mouse_event(u64 view_id, u64 input_id, Web::MouseEvent event, Web::EventResult result)
{
    if (auto* view = RemoteView::find(view_id))
        view->did_finish_handling_mouse_event(input_id, move(event), result);
}

void HubConnection::view_finish_handling_drag_event(u64 view_id, u64 input_id, Web::DragEvent event)
{
    if (auto* view = RemoteView::find(view_id))
        view->did_finish_handling_drag_event(input_id, move(event));
}

void HubConnection::view_release_input(u64 view_id, u64 input_id)
{
    if (auto* view = RemoteView::find(view_id))
        view->release_input(input_id);
}

void HubConnection::view_open_new_view(u64 view_id, u64 new_view_id, Hub::ViewState, Web::HTML::ActivateTab activate_tab, Web::HTML::WebViewHints hints)
{
    if (auto* view = RemoteView::find(view_id); view && view->on_open_new_view)
        view->on_open_new_view(activate_tab, hints, new_view_id);
    else
        async_destroy_view(new_view_id);
}

void HubConnection::view_favicon_change(u64 view_id, Optional<Gfx::ShareableBitmap> favicon)
{
    auto* view = RemoteView::find(view_id);
    if (!view)
        return;
    if (favicon.has_value() && favicon->is_valid())
        view->did_change_favicon(*favicon->bitmap());
    else
        view->did_change_favicon({});
    if (!view->on_favicon_change)
        return;
    if (favicon.has_value() && favicon->is_valid())
        view->on_favicon_change(*favicon->bitmap());
    else
        view->on_favicon_change({});
}

void HubConnection::view_request_before_unload(u64 view_id, u64 answer_id, String source)
{
    auto* view = RemoteView::find(view_id);
    if (!view || !view->on_request_before_unload) {
        async_view_answer(view_id, answer_id, true);
        return;
    }
    view->on_request_before_unload(source, [view_id, answer_id](bool answer) {
        if (auto* hub = HubConnection::the_if_connected())
            hub->async_view_answer(view_id, answer_id, answer);
    });
}

void HubConnection::view_request_external_url_confirmation(u64 view_id, u64 answer_id, URL::URL url, URL::Origin initiator_origin, String application_name)
{
    auto* view = RemoteView::find(view_id);
    if (!view || !view->on_request_external_url_confirmation) {
        async_view_answer(view_id, answer_id, false);
        return;
    }
    view->on_request_external_url_confirmation(url, initiator_origin, application_name, [view_id, answer_id](bool answer) {
        if (auto* hub = HubConnection::the_if_connected())
            hub->async_view_answer(view_id, answer_id, answer);
    });
}

void HubConnection::view_request_extension_permission(u64 view_id, u64 answer_id, String extension_name, Vector<String> access)
{
    auto* view = RemoteView::find(view_id);
    if (!view || !view->on_request_extension_permission) {
        async_view_answer(view_id, answer_id, false);
        return;
    }
    view->on_request_extension_permission(extension_name, access, [view_id, answer_id](bool answer) {
        if (auto* hub = HubConnection::the_if_connected())
            hub->async_view_answer(view_id, answer_id, answer);
    });
}

void HubConnection::view_request_permission(u64 view_id, u64 answer_id, WebView::PermissionPromptRequest request)
{
    auto* view = RemoteView::find(view_id);
    if (!view || !view->on_request_permission) {
        async_view_answer_permission_request(view_id, answer_id, Web::Permissions::PromptOutcome::Dismissed);
        return;
    }
    view->on_request_permission(request, [view_id, answer_id](Web::Permissions::PromptOutcome outcome) {
        if (auto* hub = HubConnection::the_if_connected())
            hub->async_view_answer_permission_request(view_id, answer_id, outcome);
    });
}

void HubConnection::view_request_password_prompt(u64 view_id, u64 answer_id, u8 kind, String site, String username, String secret, Vector<String> accounts, Gfx::IntPoint position, bool retry)
{
    auto* view = RemoteView::find(view_id);
    if (!view || !view->on_request_password_prompt || kind > to_underlying(WebView::PasswordPromptKind::PasswordSaved)) {
        async_view_answer_password_prompt(view_id, answer_id, Optional<u32> {}, String {}, String {});
        return;
    }
    WebView::PasswordPromptRequest request {
        .kind = static_cast<WebView::PasswordPromptKind>(kind),
        .site = move(site),
        .username = move(username),
        .secret = move(secret),
        .accounts = move(accounts),
        .position = position,
        .retry = retry,
    };
    view->on_request_password_prompt(request, [view_id, answer_id](WebView::PasswordPromptAnswer answer) {
        if (auto* hub = HubConnection::the_if_connected())
            hub->async_view_answer_password_prompt(view_id, answer_id, answer.choice, answer.text, answer.secret);
    });
}

void HubConnection::view_dismiss_security_key_prompt(u64 view_id)
{
    if (auto* view = RemoteView::find(view_id); view && view->on_dismiss_security_key_prompt)
        view->on_dismiss_security_key_prompt();
}

void HubConnection::view_dismiss_passkey_prompt(u64 view_id)
{
    if (auto* view = RemoteView::find(view_id); view && view->on_dismiss_passkey_prompt)
        view->on_dismiss_passkey_prompt();
}

void HubConnection::view_request_passkey_prompt(u64 view_id, u64 answer_id, bool is_create, String rp_id, String origin, u8 user_verification, String user_name, String user_display_name, Vector<String> accounts, bool offers_security_key)
{
    auto* view = RemoteView::find(view_id);
    if (!view || !view->on_request_passkey_prompt) {
        async_view_answer_passkey_prompt(view_id, answer_id, {}, false);
        return;
    }
    WebView::PasskeyPromptRequest request {
        .is_create = is_create,
        .rp_id = move(rp_id),
        .origin = move(origin),
        .user_verification = user_verification,
        .user_name = move(user_name),
        .user_display_name = move(user_display_name),
        .accounts = move(accounts),
        .offers_security_key = offers_security_key,
    };
    view->on_request_passkey_prompt(request, [view_id, answer_id](Optional<u32> choice, bool user_verified) {
        if (auto* hub = HubConnection::the_if_connected())
            hub->async_view_answer_passkey_prompt(view_id, answer_id, choice, user_verified);
    });
}

void HubConnection::view_request_date_picker(u64 view_id, Utf16String input_type, Utf16String value, Utf16String minimum, Utf16String maximum)
{
    if (auto* view = RemoteView::find(view_id); view && view->on_request_date_picker)
        view->on_request_date_picker(input_type, value, minimum, maximum);
}

void HubConnection::view_request_dictionary_lookup(u64 view_id, WebView::DictionaryLookup lookup, Gfx::IntPoint position)
{
    if (auto* view = RemoteView::find(view_id); view && view->on_request_dictionary_lookup)
        view->on_request_dictionary_lookup(lookup, position);
}

void HubConnection::app_open_url_in_new_tab(URL::URL url, Web::HTML::ActivateTab activate_tab, Optional<u64> source_view_id, WebView::IsPrivate is_private)
{
    Application::the().open_url_in_new_tab(url, activate_tab, source_view_id, is_private);
}

void HubConnection::app_open_url_in_new_window(URL::URL url, WebView::IsPrivate is_private)
{
    Application::the().open_url_in_new_window(move(url), move(is_private));
}

void HubConnection::app_open_navigation_in_new_tab(Web::HTML::PreparedNavigationDescriptor navigation, Web::HTML::ActivateTab activate_tab, Optional<u64> source_view_id, WebView::IsPrivate is_private)
{
    Application::the().open_navigation_in_new_tab(move(navigation), activate_tab, source_view_id, is_private);
}

void HubConnection::app_open_navigation_in_new_window(Web::HTML::PreparedNavigationDescriptor navigation, WebView::IsPrivate is_private)
{
    Application::the().open_navigation_in_new_window(move(navigation), move(is_private));
}

void HubConnection::app_set_clipboard_text(String text, WebView::Application::ClipboardType type)
{
    Application::the().set_clipboard_text(move(text), move(type));
}

void HubConnection::app_insert_clipboard_item(Web::Clipboard::SystemClipboardItem item)
{
    Application::the().insert_clipboard_item(move(item));
}

void HubConnection::app_update_tabs_display()
{
    Application::the().update_tabs_display();
}

void HubConnection::extensions_toolbar_changed(String json)
{
    ExtensionButtons::toolbar_changed(move(json));
}

void HubConnection::extension_popup_did_measure(u64 view_id, int width, int height)
{
    ExtensionButtons::popup_did_measure(view_id, width, height);
}

void HubConnection::app_did_clear_history_since(UnixDateTime since)
{
    Application::the().did_clear_history_since(since);
}

void HubConnection::app_quit_for_signal()
{
    Application::the().quit_for_signal();
}

void HubConnection::app_did_enable_devtools(u16 port)
{
    Application::the().did_enable_devtools(port);
}

void HubConnection::app_did_disable_devtools()
{
    Application::the().did_disable_devtools();
}

void HubConnection::app_gpu_painting_changed(bool gpu_painting_enabled)
{
    Application::the().did_change_gpu_painting(gpu_painting_enabled);
}

void HubConnection::app_open_urls_in_new_tabs(Vector<URL::URL> urls)
{
    Application::the().open_urls_in_new_tabs(urls);
}

void HubConnection::app_activate_or_open_tab_with_url(URL::URL url)
{
    Application::the().activate_or_open_tab_with_url(url);
}

void HubConnection::app_open_view_in_new_tab(u64 view_id, Optional<u64> source_view_id, WebView::IsPrivate is_private, Web::HTML::ActivateTab activate_tab)
{
    Application::the().open_view_in_new_tab(view_id, source_view_id, is_private, activate_tab);
}

// NB: The browser started without a profile joins the one already running with the default profile, which opens the
//     URL in a tab of its own.
void HubConnection::app_open_url_outside_banking(URL::URL url)
{
    if (!url.scheme().is_one_of("http"sv, "https"sv))
        return;
    QProcess::startDetached(QCoreApplication::applicationFilePath(), { qstring_from_ak_string(url.serialize()) });
}

void HubConnection::app_open_url_outside_web_app(URL::URL url)
{
    if (!url.scheme().is_one_of("http"sv, "https"sv))
        return;
    if (auto& application = Application::the(); application.on_new_tab)
        application.on_new_tab({ move(url) });
}

void HubConnection::app_open_web_app(String id)
{
    Application::the().open_web_app(id);
}

void HubConnection::app_did_uninstall_web_app(String id)
{
    remove_web_app_launcher(id);
}

void HubConnection::app_open_profile(ByteString id)
{
    if (!WebView::Profile::is_valid_name(id))
        return;
    QProcess::startDetached(QCoreApplication::applicationFilePath(), { QStringLiteral("--profile"), QString::fromUtf8(id.characters()) });
}

// NB: The folders go to the system's trash on Linux and Windows alike, from where the user can bring them back.
void HubConnection::app_move_profile_folders_to_trash(Vector<ByteString> folders)
{
    for (auto const& folder : folders) {
        if (!QFile::moveToTrash(QString::fromUtf8(folder.characters())))
            Application::the().display_error_dialog(MUST(String::formatted("Der Ordner {} konnte nicht in den Papierkorb verschoben werden. Er bleibt unverändert.", folder)));
    }
}

void HubConnection::app_display_error_dialog(String message)
{
    Application::the().display_error_dialog(message);
}

// NB: The most visited sites come from the recent history, counted per site; a site the user only passed through on the
//     way elsewhere counts its visits all the same, as in Brave.
void HubConnection::app_request_most_visited_sites(u64 request_id)
{
    struct Site {
        String url;
        String title;
        i64 visits { 0 };
    };
    Vector<Site> sites;
    HashMap<String, size_t> index_of_site;
    for (auto const& entry : Application::history_store().list_entries({}, 0, 1000)) {
        auto url = URL::Parser::basic_parse(entry.url);
        if (!url.has_value() || !url->scheme().is_one_of("http"sv, "https"sv) || !url->host().has_value())
            continue;
        auto site_url = MUST(String::formatted("{}/", url->origin().serialize()));
        Optional<size_t> index = index_of_site.get(site_url).copy();
        if (!index.has_value()) {
            StringView host = url->serialized_host();
            if (host.starts_with("www."sv))
                host = host.substring_view(4);
            index_of_site.set(site_url, sites.size());
            sites.append({ site_url, MUST(String::from_utf8(host)), 0 });
            index = sites.size() - 1;
        }
        sites[*index].visits += entry.visit_count;
    }
    quick_sort(sites, [](auto const& a, auto const& b) { return a.visits > b.visits; });
    Vector<String> urls;
    Vector<String> titles;
    for (size_t i = 0; i < min<size_t>(sites.size(), 12); ++i) {
        urls.append(sites[i].url);
        titles.append(sites[i].title);
    }
    async_most_visited_sites_loaded(request_id, move(urls), move(titles));
}

void HubConnection::app_import_browser_data(String folder_title, String bookmarks, String history)
{
    if (auto json = JsonValue::from_string(bookmarks); !json.is_error() && json.value().is_array() && !json.value().as_array().is_empty())
        Application::bookmark_store().import_items(json.value().as_array(), move(folder_title));

    // NB: The visits come oldest first, so that the history counts them in the order they happened.
    if (auto json = JsonValue::from_string(history); !json.is_error() && json.value().is_array()) {
        auto& history_store = Application::history_store();
        json.value().as_array().for_each([&](JsonValue const& value) {
            if (!value.is_object())
                return;
            auto const& visit = value.as_object();
            auto url = URL::Parser::basic_parse(visit.get_string("url"sv).value_or({}));
            if (!url.has_value())
                return;
            Optional<String> title;
            if (auto value = visit.get_string("title"sv); value.has_value() && !value->is_empty())
                title = *value;
            auto visited_at = UnixDateTime::from_milliseconds_since_epoch(visit.get_i64("visitedAt"sv).value_or(0));
            history_store.record_visit(*url, move(title), visited_at, WebView::HistoryVisitTransition::Other);
        });
    }
}

void HubConnection::app_display_update_check_result([[maybe_unused]] WebView::UpdateCheckResult::Kind kind, [[maybe_unused]] Optional<String> version, [[maybe_unused]] WebView::InstallMethod install_method, [[maybe_unused]] bool can_install, [[maybe_unused]] WebView::UpdateCheckTrigger trigger)
{
#if defined(LADYBIRD_HAS_UPDATE_CHECK)
    Application::the().display_update_check_result(kind, version, install_method, can_install, trigger);
#endif
}

void HubConnection::app_update_download_progress([[maybe_unused]] u64 received, [[maybe_unused]] u64 total)
{
#if defined(LADYBIRD_HAS_UPDATE_CHECK)
    Application::the().update_download_progress(received, total);
#endif
}

void HubConnection::app_update_download_finished([[maybe_unused]] Optional<ByteString> path, [[maybe_unused]] Optional<ByteString> sha256, [[maybe_unused]] Optional<String> error)
{
#if defined(LADYBIRD_HAS_UPDATE_CHECK)
    Application::the().update_download_finished(path, sha256, error);
#endif
}

void HubConnection::app_display_download_confirmation_dialog(String download_name, ByteString path)
{
    Application::the().display_download_confirmation_dialog(download_name, path);
}

void HubConnection::app_read_clipboard_text(u64 request_id, WebView::Application::ClipboardType type)
{
    async_answer_clipboard_text(request_id, Application::the().clipboard_text(type));
}

void HubConnection::app_find_favicons_for_hosts(u64 request_id, Vector<String> hosts)
{
    // NB: A page of the settings asks for the sites it lists, so a long list is cut short rather than read whole.
    static constexpr size_t maximum_hosts = 300;
    if (hosts.size() > maximum_hosts)
        hosts.shrink(maximum_hosts);
    Vector<ByteBuffer> favicons;
    favicons.ensure_capacity(hosts.size());
    for (auto const& host : hosts) {
        auto favicon = Application::history_store().favicon_png_for_host(host);
        favicons.unchecked_append(favicon.has_value() && favicon->size() <= WebView::FaviconStore::MAXIMUM_FAVICON_BYTE_COUNT ? favicon.release_value() : ByteBuffer {});
    }
    async_answer_favicons_for_hosts(request_id, move(hosts), move(favicons));
}

void HubConnection::app_read_clipboard_item(u64 request_id)
{
    async_answer_clipboard_item(request_id, Application::the().clipboard_item());
}

void HubConnection::app_ask_user_for_download_path(u64 request_id, ByteString directory, ByteString file)
{
    Application::the().ask_user_for_download_path(request_id, directory, file);
}

// NB: The revision tells whether the bookmarks changed between the sync reading and replacing them.
static String bookmarks_for_sync(u32& revision)
{
    auto serialized = Application::bookmark_store().serialize_items().serialized();
    revision = serialized.hash();
    return serialized;
}

void HubConnection::app_request_bookmarks_for_sync(u64 request_id)
{
    u32 revision = 0;
    auto bookmarks = bookmarks_for_sync(revision);
    async_bookmarks_for_sync_loaded(request_id, move(bookmarks), revision);
}

void HubConnection::app_apply_synced_bookmarks(u64 request_id, String bookmarks, u32 revision)
{
    u32 current_revision = 0;
    (void)bookmarks_for_sync(current_revision);
    auto json = JsonValue::from_string(bookmarks);
    if (current_revision != revision || json.is_error() || !json.value().is_array()) {
        async_synced_bookmarks_applied(request_id, false);
        return;
    }
    Application::bookmark_store().replace_with_synced_items(json.value().as_array());
    async_synced_bookmarks_applied(request_id, true);
}

void HubConnection::app_choose_sync_folder(u64 request_id)
{
    auto* dialog = new QFileDialog(nullptr, QStringLiteral("Ordner für die Synchronisierung wählen"), QDir::homePath());
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setFileMode(QFileDialog::Directory);
    dialog->setOption(QFileDialog::ShowDirsOnly);
    auto answered = std::make_shared<bool>(false);
    QObject::connect(dialog, &QFileDialog::fileSelected, [request_id, answered](QString const& folder) {
        *answered = true;
        if (auto* hub = HubConnection::the_if_connected())
            hub->async_sync_folder_chosen(request_id, ak_byte_string_from_qstring(folder));
    });
    QObject::connect(dialog, &QObject::destroyed, [request_id, answered] {
        if (*answered)
            return;
        if (auto* hub = HubConnection::the_if_connected())
            hub->async_sync_folder_chosen(request_id, {});
    });
    dialog->open();
}

void HubConnection::app_choose_download_folder(u64 request_id, ByteString start_directory, String title)
{
    auto start = qstring_from_ak_string(start_directory.view());
    if (start.isEmpty() || !QDir(start).exists())
        start = title.is_empty() ? QStandardPaths::writableLocation(QStandardPaths::DownloadLocation) : QDir::homePath();
    auto* dialog = new QFileDialog(nullptr, title.is_empty() ? QStringLiteral("Speicherort für Downloads wählen") : qstring_from_ak_string(title), start);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setFileMode(QFileDialog::Directory);
    dialog->setOption(QFileDialog::ShowDirsOnly);
    auto answered = std::make_shared<bool>(false);
    QObject::connect(dialog, &QFileDialog::fileSelected, [request_id, answered](QString const& folder) {
        *answered = true;
        if (auto* hub = HubConnection::the_if_connected())
            hub->async_download_folder_chosen(request_id, ak_byte_string_from_qstring(QDir::cleanPath(folder)));
    });
    QObject::connect(dialog, &QObject::destroyed, [request_id, answered] {
        if (*answered)
            return;
        if (auto* hub = HubConnection::the_if_connected())
            hub->async_download_folder_chosen(request_id, {});
    });
    dialog->open();
}

void HubConnection::download_added(Hub::DownloadState download)
{
    RemoteDownloads::the().did_add(download);
}

void HubConnection::download_updated(Hub::DownloadState download)
{
    RemoteDownloads::the().did_update(download);
}

void HubConnection::download_removed(u64 id, WebView::IsPrivate is_private)
{
    RemoteDownloads::the().did_remove(id, is_private);
}

void HubConnection::pip_open(u64 view_id, u64 owner_view_id, Gfx::IntSize video_size)
{
    Application::the().open_picture_in_picture_window(view_id, owner_view_id, video_size);
}

void HubConnection::pip_hide(u64 view_id)
{
    Application::the().hide_picture_in_picture_window(view_id);
}

void HubConnection::pip_set_video_size(u64 view_id, Gfx::IntSize video_size)
{
    Application::the().set_picture_in_picture_video_size(view_id, video_size);
}

void HubConnection::pip_close(u64 view_id)
{
    Application::the().close_picture_in_picture_window(view_id);
}

void HubConnection::media_session_update(Optional<Web::MediaSession::MediaSessionState> state)
{
    if (auto* backend = Application::the().media_session_platform_backend())
        backend->update(state);
}

void HubConnection::notification_show(u64 id, u64 page_id, Optional<u64> replaces, Web::NotificationsAPI::NotificationData data, String attribution, Optional<Gfx::ShareableBitmap> icon)
{
    RefPtr<Gfx::Bitmap const> icon_bitmap;
    if (icon.has_value() && icon->is_valid())
        icon_bitmap = icon->bitmap();
    Application::the().notification_backend().show({
        .id = id,
        .page_id = Web::PageId { page_id },
        .replaces = replaces,
        .data = move(data),
        .attribution = move(attribution),
        .icon = move(icon_bitmap),
    });
}

void HubConnection::notification_close(u64 id)
{
    Application::the().notification_backend().close(id);
}

Core::GeolocationProvider* HubConnection::ensure_geolocation_provider()
{
    if (m_geolocation_provider)
        return m_geolocation_provider.ptr();

    auto provider = Core::GeolocationProvider::create();
    if (provider.is_error()) {
        dbgln("Unable to create the geolocation provider: {}", provider.error());
        return nullptr;
    }
    m_geolocation_provider = provider.release_value();
    m_geolocation_provider->on_authorization_change = [this] {
        async_geolocation_authorization_changed(m_geolocation_provider->authorization());
    };
    async_geolocation_authorization_changed(m_geolocation_provider->authorization());
    return m_geolocation_provider.ptr();
}

static Core::GeolocationError geolocation_provider_unavailable_error()
{
    return { Core::GeolocationError::Type::PositionUnavailable, "The location provider is not available"_string };
}

// NB: Our provider tells the Hub of changes to the system's authorization from when it exists, so the Hub has it made
//     as soon as it needs the location rather than with the first position request.
void HubConnection::geolocation_start()
{
    (void)ensure_geolocation_provider();
}

void HubConnection::geolocation_request_position(u64 id)
{
    auto* provider = ensure_geolocation_provider();
    if (!provider) {
        async_geolocation_error(id, geolocation_provider_unavailable_error());
        return;
    }
    auto request = provider->request_current_position(
        [this, id](Core::GeolocationCoordinates coordinates) {
            m_geolocation_requests.remove(id);
            async_geolocation_position(id, coordinates);
        },
        [this, id](Core::GeolocationError error) {
            m_geolocation_requests.remove(id);
            async_geolocation_error(id, error);
        });
    if (request.is_error()) {
        async_geolocation_error(id, request.release_error());
        return;
    }
    m_geolocation_requests.set(id, request.value());
}

void HubConnection::geolocation_cancel_position_request(u64 id)
{
    if (auto request = m_geolocation_requests.take(id); request.has_value())
        m_geolocation_provider->cancel_current_position_request(*request);
}

void HubConnection::geolocation_start_watching(u64 id)
{
    auto* provider = ensure_geolocation_provider();
    if (!provider) {
        async_geolocation_error(id, geolocation_provider_unavailable_error());
        return;
    }
    auto watch = provider->start_watching_position(
        [this, id](Core::GeolocationCoordinates coordinates) { async_geolocation_position(id, coordinates); },
        [this, id](Core::GeolocationError error) { async_geolocation_error(id, error); });
    if (watch.is_error()) {
        async_geolocation_error(id, watch.release_error());
        return;
    }
    m_geolocation_watches.set(id, watch.value());
}

void HubConnection::geolocation_stop_watching(u64 id)
{
    if (auto watch = m_geolocation_watches.take(id); watch.has_value())
        m_geolocation_provider->stop_watching_position(*watch);
}

void HubConnection::browser_ui_test_command(u64 request_id, String window_handle, JsonValue payload)
{
    auto response = Application::the().run_browser_ui_test_command(window_handle, payload);
    if (response.is_error())
        async_browser_ui_test_command_finished(request_id, JsonValue {}, response.error().message);
    else
        async_browser_ui_test_command_finished(request_id, response.release_value(), {});
}

void HubConnection::translator_detect_language(u64 request_id, Web::TranslationLanguageSample sample)
{
    auto* translator = Application::the().translator();
    if (!translator) {
        async_translator_language_detected(request_id, {});
        return;
    }
    translator->detect_language(sample, [this, request_id](Optional<String> language) {
        async_translator_language_detected(request_id, language);
    });
}

void HubConnection::translator_target_languages(u64 request_id, String source_language, Vector<String> candidates)
{
    auto* translator = Application::the().translator();
    if (!translator) {
        async_translator_target_languages_ready(request_id, {});
        return;
    }
    translator->target_languages(source_language, candidates, [this, request_id](Vector<WebView::Translator::TargetLanguage> target_languages) {
        async_translator_target_languages_ready(request_id, target_languages);
    });
}

void HubConnection::translator_create_session(u64 session_id, String source_language, String target_language, bool prefer_higher_quality)
{
    if (auto* translator = Application::the().translator())
        m_translator_sessions.set(session_id, translator->create_session(source_language, target_language, prefer_higher_quality));
}

void HubConnection::translator_choose_session_model_again(u64 session_id, bool prefer_higher_quality)
{
    if (auto session = m_translator_sessions.get(session_id); session.has_value())
        Application::the().translator()->choose_session_model_again(*session, prefer_higher_quality);
}

void HubConnection::translator_close_session(u64 session_id)
{
    if (auto session = m_translator_sessions.take(session_id); session.has_value())
        Application::the().translator()->close_session(*session);
}

void HubConnection::translator_translate(u64 request_id, u64 session_id, Web::TranslationUnit unit)
{
    auto session = m_translator_sessions.get(session_id);
    if (!session.has_value()) {
        async_translator_translation_finished(request_id, {});
        return;
    }
    Application::the().translator()->translate(*session, move(unit), [this, request_id](Optional<Vector<Web::TranslationRun>> runs) {
        async_translator_translation_finished(request_id, runs);
    });
}

void HubConnection::translator_open_language_download_settings()
{
    if (auto* translator = Application::the().translator())
        translator->open_language_download_settings();
}

void HubConnection::microphone_request_authorization()
{
    auto* authorizer = Application::the().microphone_authorizer();
    if (!authorizer) {
        async_microphone_authorization_changed(WebView::MicrophoneAuthorization::Authorized);
        return;
    }
    authorizer->request_authorization([this](WebView::MicrophoneAuthorization authorization) {
        async_microphone_authorization_changed(authorization);
    });
}

void HubConnection::video_capture_list_devices(u64 request_id)
{
    Ladybird::video_capture_list_devices(request_id);
}

void HubConnection::video_capture_start(u64 capture_id, u8 source, ByteString device_id, ByteString site, u32 ideal_width, u32 ideal_height, u32 ideal_frame_rate)
{
    Ladybird::video_capture_start(capture_id, source, device_id, site, ideal_width, ideal_height, ideal_frame_rate);
}

void HubConnection::video_capture_stop(u64 capture_id)
{
    Ladybird::video_capture_stop(capture_id);
}

void HubConnection::default_browser_make_default()
{
    auto* default_browser = Application::the().default_browser();
    if (!default_browser) {
        async_default_browser_make_default_finished(true, {});
        return;
    }
    default_browser->make_default([this](WebView::MakeDefaultBrowserResult const& result) {
        async_default_browser_make_default_finished(result.failed, result.system_message);
    });
}

// NB: The gamepads are read here, as the Hub links no platform input library. The Hub decides which pages learn of them.
void HubConnection::gamepad_start(bool ignore_system_gamepads)
{
    if (m_gamepad_source)
        return;
    m_gamepad_source = make<Gamepad::SDLGamepadSource>(ignore_system_gamepads ? Gamepad::IgnoreSystemGamepads::Yes : Gamepad::IgnoreSystemGamepads::No);
    m_gamepad_source->on_gamepad_connected = [this](auto description, auto state) {
        async_gamepad_connected(description, state);
    };
    m_gamepad_source->on_gamepad_disconnected = [this](auto handle) {
        async_gamepad_disconnected(handle);
    };
    m_gamepad_source->on_gamepad_states_changed = [this](auto states) {
        if (!states.is_empty())
            async_gamepad_states_changed(states);
    };
    m_gamepad_source->start();
}

void HubConnection::gamepad_set_polling(bool polling)
{
    if (m_gamepad_source)
        m_gamepad_source->set_polling(polling);
}

void HubConnection::gamepad_rumble(u32 handle, u16 low_frequency_magnitude, u16 high_frequency_magnitude, u32 duration_ms)
{
    if (m_gamepad_source)
        m_gamepad_source->rumble(handle, low_frequency_magnitude, high_frequency_magnitude, duration_ms);
}

void HubConnection::gamepad_rumble_triggers(u32 handle, u16 left_magnitude, u16 right_magnitude, u32 duration_ms)
{
    if (m_gamepad_source)
        m_gamepad_source->rumble_triggers(handle, left_magnitude, right_magnitude, duration_ms);
}

// The Hub picks its own tag for each document, and the platform gets a tag of its own the first time one is used.
WebView::SpellChecker::DocumentTag HubConnection::spell_document_tag(WebView::SpellChecker& spell_checker, i64 document_tag)
{
    return m_spell_document_tags.ensure(document_tag, [&] { return spell_checker.create_document_tag(); });
}

void HubConnection::spell_checker_close_document(i64 document_tag)
{
    auto native_tag = m_spell_document_tags.take(document_tag);
    if (auto* spell_checker = Application::the().spell_checker(); spell_checker && native_tag.has_value())
        spell_checker->close_document_tag(*native_tag);
}

void HubConnection::spell_checker_check(u64 request_id, i64 document_tag, Utf16String text)
{
    auto* spell_checker = Application::the().spell_checker();
    if (!spell_checker) {
        async_spell_checker_checked(request_id, {});
        return;
    }
    spell_checker->check(spell_document_tag(*spell_checker, document_tag), text, [this, request_id](Vector<Web::SpellingError> errors) {
        async_spell_checker_checked(request_id, errors);
    });
}

void HubConnection::spell_checker_guesses(u64 request_id, i64 document_tag, Utf16String word)
{
    auto* spell_checker = Application::the().spell_checker();
    if (!spell_checker) {
        async_spell_checker_guessed(request_id, {});
        return;
    }
    spell_checker->guesses(spell_document_tag(*spell_checker, document_tag), word, [this, request_id](Vector<Utf16String> guesses) {
        async_spell_checker_guessed(request_id, guesses);
    });
}

void HubConnection::spell_checker_ignore(i64 document_tag, Utf16String word)
{
    if (auto* spell_checker = Application::the().spell_checker())
        spell_checker->ignore(spell_document_tag(*spell_checker, document_tag), word);
}

void HubConnection::spell_checker_learn(i64 document_tag, Utf16String word)
{
    if (auto* spell_checker = Application::the().spell_checker())
        spell_checker->learn(spell_document_tag(*spell_checker, document_tag), word);
}

void HubConnection::spell_checker_suggest(u64 request_id, i64 document_tag, Utf16String text, u32 caret_offset)
{
    auto* spell_checker = Application::the().spell_checker();
    if (!spell_checker) {
        async_spell_checker_suggested(request_id, {});
        return;
    }
    spell_checker->suggest(spell_document_tag(*spell_checker, document_tag), text, caret_offset, [this, request_id](Optional<Web::WritingSuggestion> suggestion) {
        async_spell_checker_suggested(request_id, suggestion);
    });
}

void HubConnection::app_focus_view_from_notification(u64 view_id)
{
    Application::the().focus_view_from_notification(view_id);
}

void HubConnection::app_open_url_in_new_tab_from_notification(URL::URL url, Optional<u64> view_id, WebView::IsPrivate is_private)
{
    Application::the().open_url_in_new_tab_from_notification(url, view_id, is_private);
}

void HubConnection::external_url_resolve_handler(u64 request_id, URL::URL url)
{
    Application::the().resolve_external_url_handler_for_hub(request_id, url);
}

void HubConnection::external_url_launch(u64 handler_id, u64 request_id, URL::URL url)
{
    Application::the().launch_external_url(handler_id, request_id, url);
}

void HubConnection::external_url_release_handler(u64 handler_id)
{
    Application::the().release_external_url_handler(handler_id);
}

void HubConnection::view_selected_text(u64 view_id, u64 request_id, Optional<ByteString> text)
{
    if (auto* view = RemoteView::find(view_id))
        view->did_get_selected_text(request_id, move(text));
}

void HubConnection::view_close_preflight_finished(u64 view_id, u64 request_id, bool may_close)
{
    if (auto* view = RemoteView::find(view_id))
        view->did_finish_close_preflight(request_id, may_close);
}

void HubConnection::view_page_dumps(u64 view_id, u64 request_id, Optional<String> dumps)
{
    if (auto* view = RemoteView::find(view_id))
        view->did_get_page_dumps(request_id, move(dumps));
}

void HubConnection::fetch_platform_features_description(Function<void(ByteString)> callback)
{
    auto request_id = m_next_request_id++;
    m_platform_features_description_requests.set(request_id, move(callback));
    async_request_platform_features_description(request_id);
}

void HubConnection::platform_features_description(u64 request_id, ByteString description)
{
    if (auto callback = m_platform_features_description_requests.take(request_id); callback.has_value())
        (*callback)(move(description));
}

void HubConnection::app_open_new_tab(Vector<URL::URL> urls)
{
    if (auto& application = Application::the(); application.on_new_tab)
        application.on_new_tab(urls);
}

void HubConnection::app_open_new_window(Vector<URL::URL> urls)
{
    if (auto& application = Application::the(); application.on_new_window)
        application.on_new_window(urls);
}

void HubConnection::web_ui_opened(u64 web_ui_id, String host, WebView::IsPrivate is_private)
{
    Application::web_ui_pages().page_opened(web_ui_id, host, is_private);
}

void HubConnection::web_ui_message(u64 web_ui_id, String name, JsonValue data)
{
    Application::web_ui_pages().page_received_message(web_ui_id, name, data);
}

void HubConnection::web_ui_closed(u64 web_ui_id)
{
    Application::web_ui_pages().page_closed(web_ui_id);
}

void HubConnection::set_settings_from_hub(JsonValue const& settings)
{
    m_last_known_settings = settings.as_object();
}

void HubConnection::send_settings_changes(JsonValue const& settings)
{
    auto changes = WebView::Settings::changes_between(m_last_known_settings, settings.as_object());
    if (changes.is_empty())
        return;

    m_last_known_settings = settings.as_object();
    auto change_id = m_next_settings_change_id++;
    async_update_settings(change_id, JsonValue { changes }.serialized().to_byte_string());
    m_unconfirmed_settings_changes.append({ change_id, move(changes) });
}

void HubConnection::secrets_lock_changed(bool unlocked, i64 locks_at_unix_seconds)
{
    WindowToolbar::secrets_lock_changed(unlocked, locks_at_unix_seconds);
}

void HubConnection::settings_changed(ByteString settings_json, u64 last_applied_change_id)
{
    auto settings = JsonValue::from_string(settings_json);
    if (settings.is_error() || !settings.value().is_object())
        return;

    // NB: What the Hub sent can be older than a change made here, which must not go away until the Hub has it.
    m_unconfirmed_settings_changes.remove_all_matching([&](auto const& change) { return change.id <= last_applied_change_id; });
    auto& new_settings = settings.value().as_object();
    for (auto const& change : m_unconfirmed_settings_changes)
        WebView::Settings::apply_changes(new_settings, change.changes);
    m_last_known_settings = new_settings;

    auto current_settings = Application::settings().serialize_json();
    if (WebView::Settings::changes_between(current_settings.as_object(), new_settings).is_empty())
        return;
    Application::settings().replace_with_json(settings.value(), WebView::Settings::PersistChange::No);
}

void HubConnection::view_request_context_menu(u64 view_id, WebView::ContextMenuRequest request)
{
    if (auto* view = RemoteView::find(view_id))
        view->did_request_context_menu(request);
}

void HubConnection::view_visited_page(u64 view_id, URL::URL url, Optional<String> title, WebView::HistoryVisitTransition transition)
{
    if (auto* view = RemoteView::find(view_id))
        view->did_visit_page(url, title, transition);
}

void HubConnection::view_visited_page_title_change(u64 view_id, URL::URL url, String title)
{
    if (auto* view = RemoteView::find(view_id))
        view->did_change_visited_page_title(url, title);
}

void HubConnection::view_session_history_changed(u64 view_id, WebView::SessionHistorySnapshot history, URL::URL url)
{
    if (auto* view = RemoteView::find(view_id))
        view->did_change_session_history(move(history), move(url));
}

void HubConnection::view_did_make_link_to_highlight(u64 view_id, Optional<URL::URL> url)
{
    if (auto* view = RemoteView::find(view_id))
        view->did_make_link_to_highlight(move(url));
}

void HubConnection::view_update_zoom(u64 view_id)
{
    if (auto* view = RemoteView::find(view_id))
        view->did_update_zoom();
}

void HubConnection::view_navigation_load_start(u64 view_id, URL::URL url)
{
    if (auto* view = RemoteView::find(view_id))
        view->did_start_navigation_load(url);
}

void HubConnection::view_navigation_load_finish(u64 view_id, URL::URL url)
{
    if (auto* view = RemoteView::find(view_id))
        view->did_finish_navigation_load(url);
}

void HubConnection::view_state_changed(u64 view_id, Hub::ViewState state)
{
    if (auto* view = RemoteView::find(view_id)) {
        // NB: Whether the page is bookmarked depends on its URL alone, and most state changes leave that as it is.
        auto url_changed = view->url() != state.url;
        view->set_state(move(state));
        if (url_changed)
            view->update_bookmark_action();
        // NB: The application actions follow the active view only, and background tabs change state often.
        if (auto* tab = Application::the().active_tab(); tab && tab->is_loaded() && &tab->view() == view)
            ApplicationActions::the().update_for_active_view();
    }
}

void HubConnection::view_load_start(u64 view_id)
{
    if (auto* view = RemoteView::find(view_id); view && view->on_load_start)
        view->on_load_start();
}

void HubConnection::view_load_finish(u64 view_id, URL::URL url)
{
    auto* view = RemoteView::find(view_id);
    if (!view)
        return;
    view->did_finish_loading(url);
    if (view->on_load_finish)
        view->on_load_finish(move(url));
}

void HubConnection::view_activate_tab(u64 view_id)
{
    if (auto* view = RemoteView::find(view_id); view && view->on_activate_tab)
        view->on_activate_tab();
}

void HubConnection::view_discard(u64 view_id, Optional<u64> freed_memory_bytes)
{
    if (auto* view = RemoteView::find(view_id); view && view->on_discard)
        view->on_discard(freed_memory_bytes);
}

void HubConnection::view_close(u64 view_id)
{
    if (auto* view = RemoteView::find(view_id); view && view->on_close)
        view->on_close();
}

void HubConnection::view_web_app_install_finished(u64 view_id, Optional<String> error, String id, String name, ByteString icon_path)
{
    if (auto* view = RemoteView::find(view_id); view && view->on_web_app_install_finished)
        view->on_web_app_install_finished(move(error), move(id), move(name), move(icon_path));
}

void HubConnection::view_navigation_refused(u64 view_id, URL::URL url)
{
    if (auto* view = RemoteView::find(view_id); view && view->on_navigation_refused)
        view->on_navigation_refused(move(url));
}

void HubConnection::view_link_hover(u64 view_id, URL::URL url)
{
    if (auto* view = RemoteView::find(view_id); view && view->on_link_hover)
        view->on_link_hover(move(url));
}

void HubConnection::view_link_unhover(u64 view_id)
{
    if (auto* view = RemoteView::find(view_id); view && view->on_link_unhover)
        view->on_link_unhover();
}

void HubConnection::view_title_change(u64 view_id, Utf16String title)
{
    if (auto* view = RemoteView::find(view_id); view && view->on_title_change)
        view->on_title_change(move(title));
}

void HubConnection::view_url_change(u64 view_id, URL::URL url)
{
    if (auto* view = RemoteView::find(view_id); view && view->on_url_change)
        view->on_url_change(move(url));
}

void HubConnection::view_loading_state_change(u64 view_id, bool is_loading)
{
    if (auto* view = RemoteView::find(view_id); view && view->on_loading_state_change)
        view->on_loading_state_change(move(is_loading));
}

void HubConnection::view_top_level_navigation_commit(u64 view_id)
{
    if (auto* view = RemoteView::find(view_id); view && view->on_top_level_navigation_commit)
        view->on_top_level_navigation_commit();
}

void HubConnection::view_browser_history_traversal_complete(u64 view_id)
{
    if (auto* view = RemoteView::find(view_id); view && view->on_browser_history_traversal_complete)
        view->on_browser_history_traversal_complete();
}

void HubConnection::view_cursor_change(u64 view_id, Gfx::Cursor cursor)
{
    if (auto* view = RemoteView::find(view_id); view && view->on_cursor_change)
        view->on_cursor_change(move(cursor));
}

void HubConnection::view_input_method_state_change(u64 view_id)
{
    if (auto* view = RemoteView::find(view_id); view && view->on_input_method_state_change)
        view->on_input_method_state_change();
}

void HubConnection::view_enter_tooltip_area(u64 view_id, ByteString tooltip)
{
    if (auto* view = RemoteView::find(view_id); view && view->on_enter_tooltip_area)
        view->on_enter_tooltip_area(move(tooltip));
}

void HubConnection::view_leave_tooltip_area(u64 view_id)
{
    if (auto* view = RemoteView::find(view_id); view && view->on_leave_tooltip_area)
        view->on_leave_tooltip_area();
}

void HubConnection::view_content_blocking_change(u64 view_id, WebView::ContentBlockingSnapshot snapshot)
{
    if (auto* view = RemoteView::find(view_id); view && view->on_content_blocking_change)
        view->on_content_blocking_change(move(snapshot));
}

void HubConnection::view_request_alert(u64 view_id, Utf16String message, Optional<URL::Origin> embedded_origin)
{
    if (auto* view = RemoteView::find(view_id); view && view->on_request_alert) {
        view->javascript_dialog_embedded_origin = move(embedded_origin);
        view->on_request_alert(move(message));
    }
}

void HubConnection::view_request_confirm(u64 view_id, Utf16String message, Optional<URL::Origin> embedded_origin)
{
    if (auto* view = RemoteView::find(view_id); view && view->on_request_confirm) {
        view->javascript_dialog_embedded_origin = move(embedded_origin);
        view->on_request_confirm(move(message));
    }
}

void HubConnection::view_request_prompt(u64 view_id, Utf16String message, Utf16String default_value, Optional<URL::Origin> embedded_origin)
{
    if (auto* view = RemoteView::find(view_id); view && view->on_request_prompt) {
        view->javascript_dialog_embedded_origin = move(embedded_origin);
        view->on_request_prompt(move(message), move(default_value));
    }
}

void HubConnection::view_request_set_prompt_text(u64 view_id, Utf16String message)
{
    if (auto* view = RemoteView::find(view_id); view && view->on_request_set_prompt_text)
        view->on_request_set_prompt_text(move(message));
}

void HubConnection::view_before_browser_initiated_navigation(u64 view_id)
{
    if (auto* view = RemoteView::find(view_id); view && view->on_before_browser_initiated_navigation)
        view->on_before_browser_initiated_navigation();
}

void HubConnection::view_request_accept_dialog(u64 view_id)
{
    if (auto* view = RemoteView::find(view_id); view && view->on_request_accept_dialog)
        view->on_request_accept_dialog();
}

void HubConnection::view_request_dismiss_dialog(u64 view_id)
{
    if (auto* view = RemoteView::find(view_id); view && view->on_request_dismiss_dialog)
        view->on_request_dismiss_dialog();
}

void HubConnection::view_request_website_issue_report(u64 view_id)
{
    if (auto* view = RemoteView::find(view_id); view && view->on_request_website_issue_report)
        view->on_request_website_issue_report();
}

void HubConnection::view_request_element_blocker(u64 view_id, String candidates_json)
{
    if (auto* view = RemoteView::find(view_id); view && view->on_request_element_blocker)
        view->on_request_element_blocker(candidates_json);
}

void HubConnection::view_request_screenshot(u64 view_id)
{
    if (auto* view = RemoteView::find(view_id); view && view->on_request_screenshot)
        view->on_request_screenshot();
}

void HubConnection::view_request_print(u64 view_id)
{
    if (auto* view = RemoteView::find(view_id); view && view->on_request_print)
        view->on_request_print();
    else
        async_view_print_dialog_closed(view_id);
}

void HubConnection::view_print_page_rendered(u64 view_id, u32 page_index, u32 page_count, Gfx::ShareableBitmap page, i32 content_top, i32 content_height)
{
    if (auto* view = RemoteView::find(view_id); view && view->on_print_page_rendered)
        view->on_print_page_rendered(page_index, page_count, page, content_top, content_height);
}

void HubConnection::view_print_rendering_finished(u64 view_id, bool success)
{
    if (auto* view = RemoteView::find(view_id); view && view->on_print_rendering_finished)
        view->on_print_rendering_finished(success);
}

void HubConnection::view_accessibility_tree_received(u64 view_id, u64 sequence, Vector<WebView::AccessibilityNodeData> nodes)
{
    if (auto* view = RemoteView::find(view_id); view && view->on_accessibility_tree_received)
        view->on_accessibility_tree_received(move(sequence), move(nodes));
}

void HubConnection::view_accessibility_tree_changed(u64 view_id, u64 base_sequence, u64 sequence, WebView::AccessibilityTreeDelta delta)
{
    if (auto* view = RemoteView::find(view_id); view && view->on_accessibility_tree_changed)
        view->on_accessibility_tree_changed(move(base_sequence), move(sequence), move(delta));
}

void HubConnection::view_accessibility_focus_changed(u64 view_id, i64 node_id)
{
    if (auto* view = RemoteView::find(view_id); view && view->on_accessibility_focus_changed)
        view->on_accessibility_focus_changed(move(node_id));
}

void HubConnection::view_restore_window(u64 view_id)
{
    if (auto* view = RemoteView::find(view_id); view && view->on_restore_window)
        view->on_restore_window();
}

void HubConnection::view_reposition_window(u64 view_id, Gfx::IntPoint position)
{
    if (auto* view = RemoteView::find(view_id); view && view->on_reposition_window)
        view->on_reposition_window(move(position));
}

void HubConnection::view_resize_window(u64 view_id, Gfx::IntSize size)
{
    if (auto* view = RemoteView::find(view_id); view && view->on_resize_window)
        view->on_resize_window(move(size));
}

void HubConnection::view_maximize_window(u64 view_id)
{
    if (auto* view = RemoteView::find(view_id); view && view->on_maximize_window)
        view->on_maximize_window();
}

void HubConnection::view_minimize_window(u64 view_id)
{
    if (auto* view = RemoteView::find(view_id); view && view->on_minimize_window)
        view->on_minimize_window();
}

void HubConnection::view_fullscreen_window(u64 view_id)
{
    if (auto* view = RemoteView::find(view_id); view && view->on_fullscreen_window)
        view->on_fullscreen_window();
}

void HubConnection::view_exit_fullscreen_window(u64 view_id)
{
    if (auto* view = RemoteView::find(view_id); view && view->on_exit_fullscreen_window)
        view->on_exit_fullscreen_window();
}

void HubConnection::view_request_color_picker(u64 view_id, Color current_color)
{
    if (auto* view = RemoteView::find(view_id); view && view->on_request_color_picker)
        view->on_request_color_picker(move(current_color));
}

void HubConnection::view_cancel_permission_prompt(u64 view_id, WebView::PermissionPromptRequest request)
{
    if (auto* view = RemoteView::find(view_id); view && view->on_cancel_permission_prompt)
        view->on_cancel_permission_prompt(move(request));
}

void HubConnection::view_tab_indicator_change(u64 view_id, WebView::TabIndicator indicator, bool visible)
{
    if (auto* view = RemoteView::find(view_id); view && view->on_tab_indicator_change)
        view->on_tab_indicator_change(move(indicator), move(visible));
}

void HubConnection::view_request_file_picker(u64 view_id, Web::HTML::FileFilter accepted_file_types, Web::HTML::AllowMultipleFiles allow_multiple_files)
{
    if (auto* view = RemoteView::find(view_id); view && view->on_request_file_picker)
        view->on_request_file_picker(move(accepted_file_types), move(allow_multiple_files));
}

void HubConnection::view_request_select_dropdown(u64 view_id, Gfx::IntPoint content_position, i32 minimum_width, Vector<Web::HTML::SelectItem> items)
{
    if (auto* view = RemoteView::find(view_id); view && view->on_request_select_dropdown)
        view->on_request_select_dropdown(move(content_position), move(minimum_width), move(items));
}

void HubConnection::view_picture_in_picture_control_activated(u64 view_id, Compositing::PictureInPictureControl control)
{
    if (auto* view = RemoteView::find(view_id); view && view->on_picture_in_picture_control_activated)
        view->on_picture_in_picture_control_activated(move(control));
}

void HubConnection::view_find_in_page(u64 view_id, size_t current_match_index, Optional<size_t> total_match_count)
{
    if (auto* view = RemoteView::find(view_id); view && view->on_find_in_page)
        view->on_find_in_page(move(current_match_index), move(total_match_count));
}

void HubConnection::view_page_background_color_change(u64 view_id, Gfx::Color color)
{
    if (auto* view = RemoteView::find(view_id); view && view->on_page_background_color_change)
        view->on_page_background_color_change(move(color));
}

void HubConnection::view_screen_wake_lock_state_changed(u64 view_id, Web::ScreenWakeLockState state)
{
    if (auto* view = RemoteView::find(view_id); view && view->on_screen_wake_lock_state_changed)
        view->on_screen_wake_lock_state_changed(move(state));
}

void HubConnection::view_web_content_crashed(u64 view_id, WebView::ViewImplementation::WebContentCrashReason reason)
{
    if (auto* view = RemoteView::find(view_id); view && view->on_web_content_crashed)
        view->on_web_content_crashed(move(reason));
}

void HubConnection::view_crash_overlay_state_change(u64 view_id, bool active)
{
    if (auto* view = RemoteView::find(view_id); view && view->on_crash_overlay_state_change)
        view->on_crash_overlay_state_change(move(active));
}

void HubConnection::view_crash_report_saved(u64 view_id)
{
    if (auto* view = RemoteView::find(view_id); view && view->on_crash_report_saved)
        view->on_crash_report_saved();
}

void HubConnection::view_memory_usage(u64 view_id, Optional<u64> bytes, Optional<u64> released_in_background_bytes)
{
    if (auto* view = RemoteView::find(view_id); view && view->on_memory_usage)
        view->on_memory_usage(bytes, released_in_background_bytes);
}

void HubConnection::view_performance_stats(u64 view_id, WebView::TabPerformanceStats stats)
{
    if (auto* view = RemoteView::find(view_id); view && view->on_performance_stats)
        view->on_performance_stats(move(stats));
}

void HubConnection::view_compositor_layers_change(u64 view_id, Compositing::CompositorLayersDescription layers)
{
    if (auto* view = RemoteView::find(view_id); view && view->on_compositor_layers_change)
        view->on_compositor_layers_change(layers);
}

}
