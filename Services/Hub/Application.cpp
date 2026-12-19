/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/Hex.h>
#include <AK/MemoryStream.h>
#include <AK/Queue.h>
#include <Hub/Application.h>
#include <Hub/ConnectionFromUI.h>
#include <LibWeb/ContentBlockerRustFFI.h>
#include <Hub/Proxies.h>
#include <LibCore/ArgsParser.h>
#include <LibCore/EventLoop.h>
#include <LibIPC/Decoder.h>
#include <LibWebView/ExtensionHost.h>
#include <LibWebView/SyncService.h>
#include <LibWebView/UpdateCheck.h>
#include <LibWebView/WebContentPage.h>

namespace Hub {

Application::Application(ApplicationHost* host)
    : m_host(host)
{
}

void Application::create_platform_arguments(Core::ArgsParser& args_parser)
{
    args_parser.add_option(m_encoded_ui_info, "What the UI tells the Hub to start with", "ui-info", 0, "hex");
    args_parser.add_option(m_ui_mach_server_name, "Mach server to get the connection to the UI from", "ui-mach-server", 0, "name");
    // NB: main() reads this itself, before the arguments are parsed.
    args_parser.add_option(m_ui_pid, "Process of the UI, which the Hub ends with", "ui-pid", 0, "pid");
}

Optional<pid_t> Application::ui_process_id() const
{
    auto pid = m_ui_pid.to_number<pid_t>();
    if (!pid.has_value() || *pid <= 0)
        return {};
    return pid;
}

Hub::UIInfo const* Application::ui_info() const
{
    if (!m_ui_info.has_value() && !m_encoded_ui_info.is_empty()) {
        auto bytes = decode_hex(m_encoded_ui_info);
        if (bytes.is_error())
            return nullptr;
        FixedMemoryStream stream { bytes.value().bytes() };
        Queue<IPC::Attachment> attachments;
        IPC::Decoder decoder { stream, attachments };
        auto info = decoder.decode<Hub::UIInfo>();
        if (info.is_error())
            return nullptr;
        m_ui_info = info.release_value();
    }
    return m_ui_info.has_value() ? &*m_ui_info : nullptr;
}

bool Application::ui_has_location_source() const
{
    auto const* info = ui_info();
    return info && info->has_location_source;
}

bool Application::ui_has_translator() const
{
    auto const* info = ui_info();
    return info && info->has_translator;
}

void Application::set_ui_info(Hub::UIInfo info)
{
    auto scrollbar_track_press_jumps_changed = !m_ui_info.has_value() || m_ui_info->scrollbar_track_press_jumps != info.scrollbar_track_press_jumps;
    auto prefers_reduced_motion_changed = !m_ui_info.has_value() || m_ui_info->prefers_reduced_motion != info.prefers_reduced_motion;
    auto prefers_more_contrast_changed = !m_ui_info.has_value() || m_ui_info->prefers_more_contrast != info.prefers_more_contrast;
    m_ui_info = move(info);
    if (scrollbar_track_press_jumps_changed)
        platform_scrollbar_track_press_behavior_changed();
    if (prefers_reduced_motion_changed)
        platform_motion_preference_changed();
    if (prefers_more_contrast_changed)
        platform_contrast_preference_changed();
}

View& Application::create_view(View::InitialState initial_state, Optional<WebView::CanonicalTraversable&> traversable)
{
    auto view = make<View>(move(initial_state));
    auto& view_reference = *view;
    m_views.set(view->view_id(), move(view));
    view_reference.initialize(traversable);
    return view_reference;
}

void Application::run_browser_ui_test_command(String const& window_handle, JsonValue payload, Function<void(Web::WebDriver::Response)> on_complete)
{
    auto* ui = ConnectionFromUI::the();
    if (!ui) {
        on_complete(Web::WebDriver::Error::from_code(Web::WebDriver::ErrorCode::UnsupportedOperation, "The browser has no interface to run the command in"sv));
        return;
    }
    auto request_id = m_next_browser_ui_test_command_id++;
    m_pending_browser_ui_test_commands.set(request_id, move(on_complete));
    ui->async_browser_ui_test_command(request_id, window_handle, move(payload));
}

void Application::did_finish_browser_ui_test_command(u64 request_id, JsonValue result, Optional<String> error)
{
    auto on_complete = m_pending_browser_ui_test_commands.take(request_id);
    if (!on_complete.has_value())
        return;
    if (error.has_value())
        (*on_complete)(Web::WebDriver::Error::from_code(Web::WebDriver::ErrorCode::InvalidArgument, *error));
    else
        (*on_complete)(move(result));
}

void Application::notify_webdriver_window_created(String const& handle)
{
    // NB: WebDriver drives a window from the moment it hears of it. So, it must not hear of one before the UI has asked for
    //     what its windows start out showing, or that would replace the page WebDriver went to.
    if (ConnectionFromUI::the() && !m_ui_did_start) {
        m_webdriver_windows_awaiting_ui.append(handle);
        return;
    }
    WebView::Application::notify_webdriver_window_created(handle);
}

void Application::ui_did_start()
{
    m_ui_did_start = true;
    for (auto const& handle : m_webdriver_windows_awaiting_ui)
        WebView::Application::notify_webdriver_window_created(handle);
    m_webdriver_windows_awaiting_ui.clear();
}

void Application::set_active_view(Optional<u64> view_id)
{
    m_active_view_id = view_id;
}

Optional<WebView::ViewImplementation&> Application::active_web_view() const
{
    if (!m_active_view_id.has_value())
        return {};
    return WebView::ViewImplementation::find_view_by_id(*m_active_view_id);
}

Optional<WebView::ViewImplementation&> Application::open_blank_new_tab(Web::HTML::ActivateTab activate_tab, WebView::ViewImplementation const* related_view) const
{
    auto* ui = ConnectionFromUI::the();
    if (!ui)
        return WebView::Application::open_blank_new_tab(activate_tab, related_view);

    // NB: A tab opened for a page starts out like that page's view, with its privacy, whichever view is active by now.
    View::InitialState initial_state;
    if (related_view)
        initial_state = static_cast<View const&>(*related_view).initial_state_for_related_view();
    else if (auto active_view = active_web_view(); active_view.has_value())
        initial_state = static_cast<View&>(*active_view).initial_state_for_related_view();
    auto& view = const_cast<Application&>(*this).create_view(move(initial_state));
    Optional<u64> source_view_id;
    if (related_view)
        source_view_id = related_view->view_id();
    ui->async_app_open_view_in_new_tab(view.view_id(), source_view_id, view.is_private(), activate_tab);
    return view;
}

// NB: Which window a tab goes to must not depend on what is active once the UI reads the message. A tab must stay in
//     the browsing session of the page that opened it. With no such page, the active view here is the one that was
//     active when the UI sent what led to this, since the UI's messages arrive in order.
Application::NewTabSource Application::new_tab_source(WebView::ViewImplementation const* source_view) const
{
    auto active_view = active_web_view();
    if (!source_view && active_view.has_value())
        source_view = &*active_view;
    if (!source_view)
        return {};
    return { source_view->view_id(), source_view->is_private() };
}

void Application::open_url_in_new_tab(URL::URL const& url, Web::HTML::ActivateTab activate_tab, WebView::ViewImplementation const* source_view) const
{
    if (auto* ui = ConnectionFromUI::the()) {
        auto source = new_tab_source(source_view);
        ui->async_app_open_url_in_new_tab(url, activate_tab, source.view_id, source.is_private);
    } else {
        WebView::Application::open_url_in_new_tab(url, activate_tab, source_view);
    }
}

void Application::activate_or_open_tab_with_url(URL::URL const& url) const
{
    if (auto* ui = ConnectionFromUI::the())
        ui->async_app_activate_or_open_tab_with_url(url);
    else
        WebView::Application::activate_or_open_tab_with_url(url);
}

void Application::open_urls_in_new_tabs(ReadonlySpan<URL::URL> urls) const
{
    auto* ui = ConnectionFromUI::the();
    if (!ui) {
        WebView::Application::open_urls_in_new_tabs(urls);
        return;
    }
    Vector<URL::URL> urls_to_open;
    urls_to_open.append(urls.data(), urls.size());
    ui->async_app_open_urls_in_new_tabs(move(urls_to_open));
}

void Application::open_url_in_new_window(URL::URL const& url, WebView::IsPrivate is_private)
{
    if (auto* ui = ConnectionFromUI::the())
        ui->async_app_open_url_in_new_window(url, is_private);
}

void Application::open_navigation_in_new_tab(Web::HTML::PreparedNavigationDescriptor navigation, Web::HTML::ActivateTab activate_tab, WebView::ViewImplementation const* source_view) const
{
    if (auto* ui = ConnectionFromUI::the()) {
        auto source = new_tab_source(source_view);
        ui->async_app_open_navigation_in_new_tab(move(navigation), activate_tab, source.view_id, source.is_private);
    } else {
        WebView::Application::open_navigation_in_new_tab(move(navigation), activate_tab, source_view);
    }
}

void Application::open_navigation_in_new_window(Web::HTML::PreparedNavigationDescriptor navigation, WebView::IsPrivate is_private)
{
    if (auto* ui = ConnectionFromUI::the())
        ui->async_app_open_navigation_in_new_window(move(navigation), is_private);
}

NonnullRefPtr<Core::Promise<ByteString>> Application::ask_user_for_download_path(ByteString const& directory, ByteString const& file) const
{
    auto* ui = ConnectionFromUI::the();
    if (!ui)
        return WebView::Application::ask_user_for_download_path(directory, file);

    auto promise = Core::Promise<ByteString>::construct();
    auto request_id = m_next_ui_request_id++;
    m_pending_download_paths.set(request_id, promise);
    ui->async_app_ask_user_for_download_path(request_id, directory, file);
    return promise;
}

void Application::did_get_download_path(u64 request_id, Optional<ByteString> path)
{
    auto promise = m_pending_download_paths.take(request_id);
    if (!promise.has_value())
        return;
    if (path.has_value())
        (*promise)->resolve(path.release_value());
    else
        (*promise)->reject(Error::from_errno(ECANCELED));
}

void Application::display_download_confirmation_dialog(StringView download_name, LexicalPath const& path) const
{
    if (auto* ui = ConnectionFromUI::the())
        ui->async_app_display_download_confirmation_dialog(MUST(String::from_utf8(download_name)), path.string());
    else
        WebView::Application::display_download_confirmation_dialog(download_name, path);
}

void Application::import_browser_data(String folder_title, JsonArray const& bookmarks, JsonArray const& history) const
{
    if (auto* ui = ConnectionFromUI::the())
        ui->async_app_import_browser_data(move(folder_title), bookmarks.serialized(), history.serialized());
}

void Application::open_url_outside_banking(URL::URL const& url) const
{
    if (auto* ui = ConnectionFromUI::the())
        ui->async_app_open_url_outside_banking(url);
}

void Application::open_url_outside_web_app(URL::URL const& url) const
{
    if (auto* ui = ConnectionFromUI::the())
        ui->async_app_open_url_outside_web_app(url);
}

void Application::open_web_app(String const& id) const
{
    if (auto* ui = ConnectionFromUI::the())
        ui->async_app_open_web_app(id);
}

void Application::did_uninstall_web_app(String const& id) const
{
    if (auto* ui = ConnectionFromUI::the())
        ui->async_app_did_uninstall_web_app(id);
}

void Application::open_profile(StringView id) const
{
    if (auto* ui = ConnectionFromUI::the())
        ui->async_app_open_profile(id);
}

void Application::move_profile_folders_to_trash(Vector<ByteString> const& folders) const
{
    if (auto* ui = ConnectionFromUI::the())
        ui->async_app_move_profile_folders_to_trash(folders);
}

void Application::display_error_dialog(StringView error_message) const
{
    if (auto* ui = ConnectionFromUI::the())
        ui->async_app_display_error_dialog(MUST(String::from_utf8(error_message)));
    else
        WebView::Application::display_error_dialog(error_message);
}

#if defined(LADYBIRD_HAS_UPDATE_CHECK)
void Application::display_update_check_result(WebView::UpdateCheckResult const& result, WebView::UpdateCheckTrigger trigger)
{
    auto* ui = ConnectionFromUI::the();
    if (!ui)
        return;

    Optional<String> version;
    auto install_method = WebView::InstallMethod::Source;
    auto can_install = false;
    if (result.update.has_value()) {
        version = result.update->version;
        install_method = result.update->install_method;
        can_install = result.update->can_install;
    }
    ui->async_app_display_update_check_result(result.kind, move(version), install_method, can_install, trigger);
}
#endif

void Application::set_clipboard_text(String text, ClipboardType type)
{
    if (auto* ui = ConnectionFromUI::the())
        ui->async_app_set_clipboard_text(move(text), type);
    else
        WebView::Application::set_clipboard_text(move(text), type);
}

void Application::insert_clipboard_item(Web::Clipboard::SystemClipboardItem item)
{
    if (auto* ui = ConnectionFromUI::the())
        ui->async_app_insert_clipboard_item(move(item));
    else
        WebView::Application::insert_clipboard_item(move(item));
}

void Application::read_clipboard_text(ClipboardType type, Function<void(Utf16String)> on_read) const
{
    auto* ui = ConnectionFromUI::the();
    if (!ui) {
        WebView::Application::read_clipboard_text(type, move(on_read));
        return;
    }
    auto request_id = m_next_ui_request_id++;
    m_pending_clipboard_text_reads.set(request_id, move(on_read));
    ui->async_app_read_clipboard_text(request_id, type);
}

void Application::did_read_clipboard_text(u64 request_id, Utf16String text)
{
    if (auto on_read = m_pending_clipboard_text_reads.take(request_id); on_read.has_value())
        (*on_read)(move(text));
}

// NB: The UI process keeps the history, and with it the favicons of the sites the user visited.
void Application::favicons_for_hosts(Vector<String> hosts, Function<void(HashMap<String, ByteBuffer>)> on_complete) const
{
    auto* ui = ConnectionFromUI::the();
    if (!ui || hosts.is_empty()) {
        on_complete({});
        return;
    }
    auto request_id = m_next_ui_request_id++;
    m_pending_favicon_lookups.set(request_id, move(on_complete));
    ui->async_app_find_favicons_for_hosts(request_id, move(hosts));
}

void Application::did_find_favicons_for_hosts(u64 request_id, Vector<String> hosts, Vector<ByteBuffer> favicons)
{
    auto on_complete = m_pending_favicon_lookups.take(request_id);
    if (!on_complete.has_value())
        return;
    HashMap<String, ByteBuffer> found;
    for (size_t i = 0; i < hosts.size() && i < favicons.size(); ++i) {
        if (!favicons[i].is_empty())
            found.set(move(hosts[i]), move(favicons[i]));
    }
    (*on_complete)(move(found));
}

void Application::read_clipboard_item(Function<void(Web::Clipboard::SystemClipboardItem)> on_read) const
{
    auto* ui = ConnectionFromUI::the();
    if (!ui) {
        WebView::Application::read_clipboard_item(move(on_read));
        return;
    }
    auto request_id = m_next_ui_request_id++;
    m_pending_clipboard_item_reads.set(request_id, move(on_read));
    ui->async_app_read_clipboard_item(request_id);
}

void Application::did_read_clipboard_item(u64 request_id, Web::Clipboard::SystemClipboardItem item)
{
    if (auto on_read = m_pending_clipboard_item_reads.take(request_id); on_read.has_value())
        (*on_read)(move(item));
}

void Application::update_tabs_display() const
{
    if (auto* ui = ConnectionFromUI::the())
        ui->async_app_update_tabs_display();
}

void Application::extension_toolbar_changed()
{
    if (auto* ui = ConnectionFromUI::the())
        ui->async_extensions_toolbar_changed(extension_host().toolbar_json());
}

void Application::extension_popup_did_measure(u64 view_id, int width, int height)
{
    if (auto* ui = ConnectionFromUI::the())
        ui->async_extension_popup_did_measure(view_id, width, height);
}

void Application::did_clear_history_since(UnixDateTime since) const
{
    if (auto* ui = ConnectionFromUI::the())
        ui->async_app_did_clear_history_since(since);
}

void Application::quit_for_signal()
{
    // NB: The UI keeps the session, so it is the UI that quits. We end along with it.
    if (auto* ui = ConnectionFromUI::the()) {
        ui->async_app_quit_for_signal();
        return;
    }
    WebView::Application::quit_for_signal();
}

void Application::destroy_view(u64 view_id)
{
    m_views.remove(view_id);
}

// The Hub builds the content blocker's index, since renderers, which load it without checking it again, must not be
// able to hand one to each other.
Optional<ByteBuffer> Application::build_content_blocker_index(ReadonlyBytes rules) const
{
    auto index = Web::ContentBlocking::FFI::rust_content_blocker_build_index(rules);
    if (!index.data)
        return {};
    auto buffer = ByteBuffer::copy({ index.data, index.length });
    Web::ContentBlocking::FFI::rust_content_blocker_free_string(index.data, index.length);
    if (buffer.is_error())
        return {};
    return buffer.release_value();
}

// An index from an earlier run is used only once it loads, so that renderers never get one they cannot.
bool Application::content_blocker_index_is_valid(ReadonlyBytes index) const
{
    bool has_cosmetic_rules = false;
    auto* engine = Web::ContentBlocking::FFI::rust_content_blocker_create_from_index(index, &has_cosmetic_rules);
    if (!engine)
        return false;
    Web::ContentBlocking::FFI::rust_content_blocker_free(engine);
    return true;
}

Core::EventLoop& Application::create_platform_event_loop()
{
    // Headless mode has no UI to show anything in.
    if (browser_options().headless_mode.has_value())
        detach_from_host();

    if (m_host)
        m_host->will_create_event_loop(arguments());
    auto& event_loop = WebView::Application::create_platform_event_loop();
    if (m_host)
        m_host->did_create_event_loop(event_loop);
    return event_loop;
}

NonnullOwnPtr<WebView::DefaultBrowser> Application::create_default_browser()
{
    if (ui_info())
        return make<DefaultBrowserInUI>();
    if (m_host) {
        if (auto default_browser = m_host->create_platform_default_browser())
            return default_browser.release_nonnull();
    }
    return WebView::Application::create_default_browser();
}

NonnullOwnPtr<WebView::MicrophoneAuthorizer> Application::create_microphone_authorizer()
{
    // NB: The UI tells of no authorization where the system has no say over the microphone.
    if (auto const* info = ui_info(); info && info->microphone_authorization.has_value())
        return make<MicrophoneAuthorizerInUI>(*info->microphone_authorization);
    return WebView::Application::create_microphone_authorizer();
}

NonnullOwnPtr<WebView::CameraProvider> Application::create_camera_provider()
{
    if (ui_info())
        return make<CameraProviderInUI>();
    return WebView::Application::create_camera_provider();
}

NonnullOwnPtr<WebView::NotificationBackend> Application::create_notification_backend()
{
    if (ConnectionFromUI::the())
        return make<NotificationBackendInUI>();
    return WebView::Application::create_notification_backend();
}

OwnPtr<WebView::MediaSessionPlatformBackend> Application::create_media_session_platform_backend()
{
    if (ConnectionFromUI::the())
        return make<MediaSessionPlatformBackendInUI>();
    return {};
}

void Application::on_devtools_enabled() const
{
    WebView::Application::on_devtools_enabled();
    if (auto* ui = ConnectionFromUI::the())
        ui->async_app_did_enable_devtools(*browser_options().devtools_port);
}

void Application::on_devtools_disabled() const
{
    WebView::Application::on_devtools_disabled();
    if (auto* ui = ConnectionFromUI::the())
        ui->async_app_did_disable_devtools();
}

void Application::on_compositor_gpu_painting_changed() const
{
    if (auto* ui = ConnectionFromUI::the())
        ui->async_app_gpu_painting_changed(compositor_gpu_painting_enabled());
}

void Application::create_platform_actions()
{
    if (m_host)
        m_host->create_platform_actions();
    else
        WebView::Application::create_platform_actions();
}

Optional<String> Application::ui_font_family() const
{
    if (m_host)
        return m_host->ui_font_family();
    if (auto const* info = ui_info())
        return info->ui_font_family;
    return WebView::Application::ui_font_family();
}

Web::CSS::PreferredColorScheme Application::interface_color_scheme() const
{
    if (m_host)
        return m_host->interface_color_scheme();
    if (auto const* info = ui_info())
        return info->interface_color_scheme;
    return WebView::Application::interface_color_scheme();
}

Optional<String> Application::system_font_family() const
{
    if (m_host)
        return m_host->system_font_family();
    if (auto const* info = ui_info())
        return info->system_font_family;
    return WebView::Application::system_font_family();
}

bool Application::supports_picture_in_picture() const
{
    if (m_host)
        return m_host->supports_picture_in_picture();
    if (auto const* info = ui_info())
        return info->supports_picture_in_picture;
    return WebView::Application::supports_picture_in_picture();
}

OwnPtr<WebView::PictureInPictureWindow> Application::create_picture_in_picture_window(WebView::WebContentPage& requesting_page, WebView::CanonicalTraversable& traversable, Gfx::IntSize video_size)
{
    if (!ConnectionFromUI::the())
        return WebView::Application::create_picture_in_picture_window(requesting_page, traversable, video_size);

    auto& owner_view = static_cast<View&>(requesting_page.view());
    auto initial_state = owner_view.initial_state_for_related_view();
    initial_state.owner_view_id = owner_view.view_id();
    initial_state.is_tab = false;
    initial_state.scales_frames_to_fit = true;
    auto screen_size = owner_view.screen_size();
    auto& view = create_view(move(initial_state), traversable);
    return make<PictureInPictureWindowInUI>(view, owner_view.view_id(), video_size, WebView::PictureInPictureWindow::initial_size(video_size, screen_size));
}

void Application::focus_page_from_notification(WebView::WebContentPage& page)
{
    if (auto* ui = ConnectionFromUI::the())
        ui->async_app_focus_view_from_notification(page.view().view_id());
}

void Application::open_url_in_new_tab_from_notification(URL::URL const& url, Web::PageId, WebView::CanonicalTraversable* canonical_traversable, WebView::IsPrivate is_private)
{
    Optional<u64> view_id;
    if (canonical_traversable) {
        if (auto view = canonical_traversable->view(); view.has_value())
            view_id = view->view_id();
    }
    if (auto* ui = ConnectionFromUI::the())
        ui->async_app_open_url_in_new_tab_from_notification(url, view_id, is_private);
}

void Application::resolve_external_url_handler(URL::URL const& url, WebView::ExternalURLHandlerCallback callback) const
{
    auto* ui = ConnectionFromUI::the();
    if (!ui) {
        WebView::Application::resolve_external_url_handler(url, move(callback));
        return;
    }
    auto request_id = m_next_ui_request_id++;
    m_pending_external_url_handlers.set(request_id, move(callback));
    ui->async_external_url_resolve_handler(request_id, url);
}

void Application::did_resolve_external_url_handler(u64 request_id, Optional<u64> handler_id, String application_name, bool is_ladybird)
{
    auto callback = m_pending_external_url_handlers.take(request_id);
    if (!callback.has_value())
        return;
    if (handler_id.has_value())
        (*callback)(adopt_ref(*new ExternalURLHandlerInUI(*handler_id, move(application_name), is_ladybird)));
    else
        (*callback)(nullptr);
}

void Application::launch_external_url(u64 handler_id, URL::URL const& url, Function<void(bool)> callback) const
{
    auto* ui = ConnectionFromUI::the();
    if (!ui) {
        callback(false);
        return;
    }
    auto request_id = m_next_ui_request_id++;
    m_pending_external_url_launches.set(request_id, move(callback));
    ui->async_external_url_launch(handler_id, request_id, url);
}

void Application::request_most_visited_sites(Function<void(Vector<WebView::NewTabFavorite>)> callback) const
{
    auto* ui = ConnectionFromUI::the();
    if (!ui) {
        callback({});
        return;
    }
    auto request_id = m_next_ui_request_id++;
    m_pending_most_visited_sites.set(request_id, move(callback));
    ui->async_app_request_most_visited_sites(request_id);
}

void Application::request_bookmarks_for_sync(Function<void(Optional<WebView::BookmarksForSync>)> callback) const
{
    auto* ui = ConnectionFromUI::the();
    if (!ui) {
        callback({});
        return;
    }
    auto request_id = m_next_ui_request_id++;
    m_pending_bookmarks_for_sync.set(request_id, move(callback));
    ui->async_app_request_bookmarks_for_sync(request_id);
}

void Application::did_load_bookmarks_for_sync(u64 request_id, Optional<String> bookmarks, u32 revision)
{
    auto callback = m_pending_bookmarks_for_sync.take(request_id);
    if (!callback.has_value())
        return;
    if (!bookmarks.has_value()) {
        (*callback)({});
        return;
    }
    auto json = JsonValue::from_string(*bookmarks);
    if (json.is_error() || !json.value().is_array()) {
        (*callback)({});
        return;
    }
    (*callback)(WebView::BookmarksForSync { json.value().as_array(), revision });
}

void Application::apply_synced_bookmarks(JsonArray const& bookmarks, u32 revision, Function<void(bool)> callback) const
{
    auto* ui = ConnectionFromUI::the();
    if (!ui) {
        callback(false);
        return;
    }
    auto request_id = m_next_ui_request_id++;
    m_pending_synced_bookmarks.set(request_id, move(callback));
    ui->async_app_apply_synced_bookmarks(request_id, bookmarks.serialized(), revision);
}

void Application::did_apply_synced_bookmarks(u64 request_id, bool applied)
{
    if (auto callback = m_pending_synced_bookmarks.take(request_id); callback.has_value())
        (*callback)(applied);
}

void Application::choose_sync_folder(Function<void(Optional<ByteString>)> callback) const
{
    auto* ui = ConnectionFromUI::the();
    if (!ui) {
        callback({});
        return;
    }
    auto request_id = m_next_ui_request_id++;
    m_pending_sync_folders.set(request_id, move(callback));
    ui->async_app_choose_sync_folder(request_id);
}

void Application::did_choose_sync_folder(u64 request_id, Optional<ByteString> folder)
{
    if (auto callback = m_pending_sync_folders.take(request_id); callback.has_value())
        (*callback)(move(folder));
}

void Application::choose_download_folder(ByteString const& start_directory, Function<void(Optional<ByteString>)> callback, String const& title) const
{
    // NB: One folder dialog at a time, however often the settings page asks for one.
    auto* ui = ConnectionFromUI::the();
    if (!ui || !m_pending_download_folders.is_empty()) {
        callback({});
        return;
    }
    auto request_id = m_next_ui_request_id++;
    m_pending_download_folders.set(request_id, move(callback));
    ui->async_app_choose_download_folder(request_id, start_directory, title);
}

void Application::did_choose_download_folder(u64 request_id, Optional<ByteString> folder)
{
    if (auto callback = m_pending_download_folders.take(request_id); callback.has_value())
        (*callback)(move(folder));
}

void Application::did_load_most_visited_sites(u64 request_id, Vector<String> urls, Vector<String> titles)
{
    auto callback = m_pending_most_visited_sites.take(request_id);
    if (!callback.has_value())
        return;
    Vector<WebView::NewTabFavorite> sites;
    for (size_t i = 0; i < min(urls.size(), titles.size()) && sites.size() < WebView::Settings::maximum_new_tab_favorites; ++i)
        sites.append({ move(urls[i]), move(titles[i]) });
    (*callback)(move(sites));
}

void Application::did_launch_external_url(u64 request_id, bool launched)
{
    if (auto callback = m_pending_external_url_launches.take(request_id); callback.has_value())
        (*callback)(launched);
}

bool Application::supports_clipboard_type(WebView::Application::ClipboardType type) const
{
    if (m_host)
        return m_host->supports_clipboard_type(type);
    if (auto const* info = ui_info())
        return type == ClipboardType::Text || info->supports_selection_clipboard;
    return WebView::Application::supports_clipboard_type(type);
}

bool Application::supports_system_menu_bar() const
{
    if (m_host)
        return m_host->supports_system_menu_bar();
    if (auto const* info = ui_info())
        return info->supports_system_menu_bar;
    return WebView::Application::supports_system_menu_bar();
}

bool Application::supports_vertical_tabs() const
{
    if (m_host)
        return m_host->supports_vertical_tabs();
    if (auto const* info = ui_info())
        return info->supports_vertical_tabs;
    return WebView::Application::supports_vertical_tabs();
}

bool Application::supports_private_browsing_windows() const
{
    if (m_host)
        return m_host->supports_private_browsing_windows();
    if (auto const* info = ui_info())
        return info->supports_private_browsing_windows;
    return WebView::Application::supports_private_browsing_windows();
}

bool Application::supports_client_side_window_decorations() const
{
    if (m_host)
        return m_host->supports_client_side_window_decorations();
    if (auto const* info = ui_info())
        return info->supports_client_side_window_decorations;
    return WebView::Application::supports_client_side_window_decorations();
}

bool Application::platform_reports_scroll_momentum() const
{
    if (m_host)
        return m_host->platform_reports_scroll_momentum();
    if (auto const* info = ui_info())
        return info->reports_scroll_momentum;
    return WebView::Application::platform_reports_scroll_momentum();
}

bool Application::platform_scrolls_elastically() const
{
    if (m_host)
        return m_host->platform_scrolls_elastically();
    if (auto const* info = ui_info())
        return info->scrolls_elastically;
    return WebView::Application::platform_scrolls_elastically();
}

bool Application::platform_scrollbar_track_press_jumps() const
{
    if (m_host)
        return m_host->platform_scrollbar_track_press_jumps();
    if (auto const* info = ui_info())
        return info->scrollbar_track_press_jumps;
    return WebView::Application::platform_scrollbar_track_press_jumps();
}

bool Application::platform_prefers_reduced_motion() const
{
    if (m_host)
        return m_host->platform_prefers_reduced_motion();
    if (auto const* info = ui_info())
        return info->prefers_reduced_motion;
    return WebView::Application::platform_prefers_reduced_motion();
}

bool Application::platform_prefers_more_contrast() const
{
    if (m_host)
        return m_host->platform_prefers_more_contrast();
    if (auto const* info = ui_info())
        return info->prefers_more_contrast;
    return WebView::Application::platform_prefers_more_contrast();
}

Vector<String> Application::platform_preferred_languages() const
{
    if (m_host)
        return m_host->platform_preferred_languages();
    if (auto const* info = ui_info())
        return info->preferred_languages;
    return WebView::Application::platform_preferred_languages();
}

Optional<Gfx::GpuDeviceIdentity> Application::platform_presentation_gpu_device() const
{
    if (m_host)
        return m_host->platform_presentation_gpu_device();
    if (auto const* info = ui_info())
        return info->presentation_gpu_device;
    return WebView::Application::platform_presentation_gpu_device();
}

Vector<u64> Application::platform_presentation_drm_format_modifiers() const
{
    if (m_host)
        return m_host->platform_presentation_drm_format_modifiers();
    if (auto const* info = ui_info())
        return info->presentation_drm_format_modifiers;
    return WebView::Application::platform_presentation_drm_format_modifiers();
}

}
