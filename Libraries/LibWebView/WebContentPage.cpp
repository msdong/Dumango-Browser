/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/AnyOf.h>
#include <AK/Array.h>
#include <AK/Random.h>
#include <AK/Base64.h>
#include <AK/Debug.h>
#include <AK/HashMap.h>
#include <AK/JsonArray.h>
#include <AK/JsonObject.h>
#include <LibCore/ElapsedTimer.h>
#include <LibCore/Environment.h>
#include <LibCore/File.h>
#include <LibCore/EventLoop.h>
#include <LibCore/StatsLog.h>
#include <LibCrypto/Hash/Hash.h>
#include <LibHTTP/Cookie/ParsedCookie.h>
#include <LibURL/PublicSuffixData.h>
#include <LibWakeLock/SystemSleepInhibitor.h>
#include <LibWebCommon/Geolocation/GeolocationPositionErrorCode.h>
#include <LibWebCommon/HTML/BrowsingContext.h>
#include <LibWebCommon/Page/InputEvent.h>
#include <LibWebCommon/SecureContexts/AbstractOperations.h>
#include <LibURL/Site.h>
#include <LibWebCommon/WebDriver/Error.h>
#include <LibURL/Parser.h>
#include <LibWebView/AddressStore.h>
#include <LibWebView/Application.h>
#include <LibWebView/ExtensionNetRequest.h>
#include <LibWebView/TabDiscarder.h>
#include <LibWebView/BlobURLStore.h>
#include <LibWebView/CameraProvider.h>
#include <LibWebView/BrowsingSession.h>
#include <LibWebView/BankingSites.h>
#include <LibWebView/PushMessagesPrompt.h>
#include <LibWebView/CanonicalBrowsingContext.h>
#include <LibWebView/CanonicalBrowsingContextGroup.h>
#include <LibWebView/CanonicalDocument.h>
#include <LibWebView/CanonicalEnvironmentSettingsObject.h>
#include <LibWebView/CanonicalTraversable.h>
#include <LibWebView/CanonicalWindow.h>
#include <LibWebView/CookieJar.h>
#include <LibWebView/GamepadManager.h>
#include <LibWebView/HistoryOperationAuthorization.h>
#include <LibWebView/MicrophoneAuthorizer.h>
#include <LibWebView/NavigationLoader.h>
#include <LibWebView/NotificationManager.h>
#include <LibWebView/PageTranslation.h>
#include <LibWebView/ExtensionHost.h>
#include <LibWebView/Extensions.h>
#include <LibWebView/PermissionManager.h>
#include <LibWebView/PushService.h>
#include <LibWebView/PictureInPictureManager.h>
#include <LibWebView/RecordingNotificationBackend.h>
#include <LibWebView/ReaderSanitizer.h>
#include <LibWebView/RequestServerManager.h>
#include <LibWebView/StorageAreaRegistry.h>
#include <LibWebView/StorageJar.h>
#include <LibWebView/URL.h>
#include <LibWebView/Utilities.h>
#include <LibWebView/ViewImplementation.h>
#include <LibWebView/WebContentClient.h>
#include <LibWebView/PasskeyStore.h>
#include <LibWebView/SecurityKey.h>
#include <LibWebView/FileSystemStore.h>
#include <LibWebView/WebContentPage.h>
#include <LibWebView/WebContentTestClient.h>
#include <LibWebView/WebDriverBiDi.h>
#include <LibWebView/WebUI.h>
#include <LibWebView/WorkerAgentManager.h>

namespace WebView {

// Audible pages with the same reason share an inhibition, so that the desktop lists each site once.
class SharedSystemSleepInhibitor : public RefCounted<SharedSystemSleepInhibitor> {
public:
    AK_ALLOC_WITH_KMALLOC;

    static NonnullRefPtr<SharedSystemSleepInhibitor> for_reason(ByteString const& reason)
    {
        if (auto existing = inhibitors().get(reason); existing.has_value())
            return *existing.value();
        auto shared = adopt_ref(*new SharedSystemSleepInhibitor(reason));
        inhibitors().set(reason, shared.ptr());
        return shared;
    }

    ~SharedSystemSleepInhibitor() { inhibitors().remove(m_reason); }

private:
    explicit SharedSystemSleepInhibitor(ByteString const& reason)
        : m_reason(reason)
        , m_inhibitor(WakeLock::SystemSleepInhibitor::create(reason))
    {
    }

    static HashMap<ByteString, SharedSystemSleepInhibitor*>& inhibitors()
    {
        static auto* inhibitors = new HashMap<ByteString, SharedSystemSleepInhibitor*>;
        return *inhibitors;
    }

    ByteString m_reason;
    WakeLock::SystemSleepInhibitor m_inhibitor;
};

static JsonObject parse_json(StringView json, StringView name)
{
    auto parsed_tree = JsonValue::from_string(json);
    if (parsed_tree.is_error()) {
        dbgln("Unable to parse {}: {}", name, parsed_tree.error());
        return {};
    }

    if (!parsed_tree.value().is_object()) {
        dbgln("Expected {} to be an object: {}", name, parsed_tree.value());
        return {};
    }

    return move(parsed_tree.release_value().as_object());
}

static JsonArray parse_json_array(StringView json, StringView name)
{
    auto parsed_tree = JsonValue::from_string(json);
    if (parsed_tree.is_error()) {
        dbgln("Unable to parse {}: {}", name, parsed_tree.error());
        return {};
    }

    if (!parsed_tree.value().is_array()) {
        dbgln("Expected {} to be an array: {}", name, parsed_tree.value());
        return {};
    }

    return move(parsed_tree.release_value().as_array());
}

static Optional<JsonObject> parse_optional_json_object(StringView json, StringView name)
{
    auto parsed_tree = JsonValue::from_string(json);
    if (parsed_tree.is_error()) {
        dbgln("Unable to parse {}: {}", name, parsed_tree.error());
        return {};
    }

    if (parsed_tree.value().is_null())
        return {};

    if (!parsed_tree.value().is_object()) {
        dbgln("Expected {} to be an object or null: {}", name, parsed_tree.value());
        return {};
    }

    return move(parsed_tree.release_value().as_object());
}

static ErrorOr<Vector<DevTools::DevToolsDelegate::StorageItem>> parse_storage_items(String const& storage_items)
{
    auto parsed_items = JsonValue::from_string(storage_items);
    if (parsed_items.is_error())
        return Error::from_string_literal("Unable to parse storage items");

    if (!parsed_items.value().is_array())
        return Error::from_string_literal("Expected storage items to be an array");

    Vector<DevTools::DevToolsDelegate::StorageItem> items;
    parsed_items.value().as_array().for_each([&](auto const& item) {
        if (!item.is_object())
            return;

        auto name = item.as_object().get_string("name"sv);
        auto value = item.as_object().get_string("value"sv);
        if (!name.has_value() || !value.has_value())
            return;

        items.append({ name.release_value(), value.release_value() });
    });
    return items;
}

static Optional<LexicalPath> choose_download_destination_or_report_error(URL::URL const& url, ByteString const& suggested_filename)
{
    if (Application::the().is_banking_profile()) {
        if (auto reason = FileDownloader::reason_the_banking_window_refuses_download(url, suggested_filename); reason.has_value()) {
            Application::the().display_error_dialog(ByteString::formatted("{} ({})", *reason, url));
            return {};
        }
    }

    auto destination = Application::the().default_path_for_downloaded_file(suggested_filename);
    if (destination.is_error()) {
        if (!destination.error().is_errno() || destination.error().code() != ECANCELED)
            Application::the().display_error_dialog(ByteString::formatted("Download von {} nicht möglich: {}", url, destination.error()));
        return {};
    }

    return destination.release_value();
}

static bool is_download_in_progress(FileDownloader const& file_downloader, u64 download_id)
{
    auto download = file_downloader.download(download_id);
    return download.has_value() && download->status == FileDownloader::DownloadStatus::InProgress;
}

// An error page's title is about the failure, not the page it couldn't load, so it's never recorded in history.
static bool shows_error_page(ViewImplementation const& view)
{
    return view.has_traversable() && view.traversable().active_document().creation_url() == URL::about_error();
}

static Optional<String> history_title(Utf16String const& title, URL::URL const& url)
{
    if (title.is_empty())
        return {};

    auto title_utf8 = title.to_utf8();
    if (title_utf8 == url.serialize() || title_utf8 == url.serialize(URL::ExcludeFragment::Yes))
        return {};

    return title_utf8;
}

WebContentPage::WebContentPage(WebContentClient& client, Web::PageId id, CanonicalTraversable& traversable)
    : m_client(client)
    , m_id(id)
    , m_traversable(traversable.make_weak_ptr<CanonicalTraversable>())
{
}

WebContentPage::~WebContentPage() = default;

WebContentServerProxy* WebContentPage::routed_proxy() const
{
    return routed_connection();
}

WebContentClient& WebContentPage::client() const
{
    VERIFY(m_client);
    return *m_client;
}

CanonicalTraversable& WebContentPage::traversable() const
{
    VERIFY(m_traversable);
    return *m_traversable;
}

ViewImplementation& WebContentPage::view() const
{
    auto view = traversable().view();
    VERIFY(view.has_value());
    return *view;
}

bool WebContentPage::displays_tab() const
{
    return traversable().display_page() == this;
}

String WebContentPage::dump_process_tree() const
{
    StringBuilder builder;
    Vector<WebContentClient const*> processes;

    auto process_index = [&](WebContentClient const& process) -> size_t {
        for (size_t i = 0; i < processes.size(); ++i) {
            if (processes[i] == &process)
                return i;
        }
        processes.append(&process);
        return processes.size() - 1;
    };

    Function<void(CanonicalNavigable const&, size_t)> dump_frame_tree;
    dump_frame_tree = [&](CanonicalNavigable const& parent, size_t depth) {
        for (size_t i = 0; i < parent.children().size(); ++i) {
            auto const& child_frame = *parent.children()[i];

            builder.append_repeated(' ', depth * 2);
            builder.appendff("iframe#{}: {}", i, child_frame.has_remote_host() ? "remote"sv : "local"sv);
            if (child_frame.has_remote_host())
                builder.appendff(" WebContent#{}", process_index(child_frame.remote_host().client()));
            builder.append('\n');

            dump_frame_tree(child_frame, depth + 1);
        }
    };

    builder.appendff("WebContent#{}\n", process_index(client()));
    dump_frame_tree(traversable(), 1);
    return builder.to_string_without_validation();
}

Optional<CanonicalNavigable&> WebContentPage::hosted_navigable(Web::HTML::CrossProcessId navigable_id) const
{
    auto navigable = traversable().find(navigable_id);
    if (!navigable.has_value() || !traversable().hosts(*navigable, *this))
        return {};
    return *navigable;
}

// A page standing in for a lost document hosts its navigable, but not the document.
bool WebContentPage::hosts_active_document_of(CanonicalNavigable const& navigable) const
{
    return navigable.active_document().host() == this;
}

// The environments a page names are the window environments of the documents it hosts, and of those populated for it
// to host.
void WebContentPage::for_each_hosted_document(Function<IterationDecision(CanonicalDocument&)> const& callback) const
{
    traversable().for_each_in_inclusive_subtree([&](CanonicalNavigable const& navigable) {
        auto decision = IterationDecision::Continue;
        if (traversable().hosts(navigable, *this))
            decision = callback(navigable.active_document());
        navigable.for_each_populated_document_state([&](CanonicalDocumentState const& document_state) {
            auto& document = *document_state.populated_document->document;
            if (decision == IterationDecision::Continue && document.host() == this)
                decision = callback(document);
        });
        return decision;
    });
}

Optional<CanonicalDocument&> WebContentPage::document_with_hosted_environment(Web::HTML::EnvironmentId const& environment_id) const
{
    Optional<CanonicalDocument&> found_document;
    for_each_hosted_document([&](CanonicalDocument& document) {
        if (document.relevant_global_object().relevant_settings_object().id() != environment_id)
            return IterationDecision::Continue;
        found_document = document;
        return IterationDecision::Break;
    });
    return found_document;
}

bool WebContentPage::hosts_an_environment_with_storage_key(Web::StorageAPI::StorageKey const& storage_key) const
{
    bool hosts_one = false;
    for_each_hosted_document([&](CanonicalDocument& document) {
        hosts_one = obtain_a_storage_key_for_non_storage_purposes(document.relevant_global_object().relevant_settings_object()) == storage_key;
        return hosts_one ? IterationDecision::Break : IterationDecision::Continue;
    });
    return hosts_one;
}

Optional<CanonicalEnvironmentSettingsObject const&> WebContentPage::hosted_environment(Web::HTML::EnvironmentId const& environment_id) const
{
    auto document = document_with_hosted_environment(environment_id);
    if (!document.has_value())
        return {};
    return document->relevant_global_object().relevant_settings_object();
}

void WebContentPage::spoof_document_origin_for_testing(Web::HTML::EnvironmentId const& environment_id, URL::Origin origin)
{
    if (auto document = document_with_hosted_environment(environment_id); document.has_value())
        document->set_origin_for_testing(move(origin));
}

// A child frame's container speaks for it only in the page holding the container. Any other page naming it, the
// traversable included, misbehaves.
bool WebContentPage::holds_container_of(CanonicalNavigable const& child_frame, StringView message_name)
{
    if (child_frame.reporting_page() == *this)
        return true;
    client().did_misbehave(message_name, "frame whose container the page does not hold"sv);
    return false;
}

RefPtr<WebContentPage> WebContentPage::endpoint_hosting_navigable_represented_by(Web::HTML::CrossProcessId navigable_id) const
{
    auto target = traversable().find(navigable_id);
    if (!target.has_value() || traversable().hosts(*target, *this))
        return {};
    auto endpoint = traversable().page_hosting(*target);
    if (!endpoint || !endpoint->is_open())
        return {};
    return endpoint;
}

bool WebContentPage::continue_navigation_population_in_selected_process(Web::HTML::CrossProcessId navigable_id, Utf16String navigation_id)
{
    // The population steps up to the response ran in the population worker, which delivered the result here.
    auto navigable = population_worker_navigable(navigable_id);
    if (!navigable.has_value())
        return false;

    auto navigation = navigable->navigation_with_id(navigation_id);
    if (!navigation || !navigation->state.has<CanonicalNavigation::AcquiringResponseBody>())
        return false;

    navigation->loader()->obtain_the_response_policies(*navigable);
    navigation->loader()->check_the_responses_adherence_to_its_embedder_policy(*navigable);

    NonnullRefPtr history_entry = *navigation->history_entry;
    auto host_or_error = navigable->obtain_page_to_populate_document(history_entry, *navigation->loader(), *this);
    if (host_or_error.is_error()) {
        warnln("Unable to obtain a page to populate the navigation's document: {}", host_or_error.error());
        return false;
    }
    auto host = host_or_error.release_value().page;

    // Obtaining the page can replace the tab's process, whose change callbacks can end the navigation.
    navigation = navigable->navigation_with_id(navigation_id);
    if (!navigation || !navigation->state.has<CanonicalNavigation::AcquiringResponseBody>())
        return false;

    auto& acquiring = navigation->state.get<CanonicalNavigation::AcquiringResponseBody>();
    auto loader = move(acquiring.loader);
    auto weak_loader = loader->make_weak_ptr();
    navigation->state = CanonicalNavigation::Populating { move(loader) };
    navigation->page = host;

    auto finish_handoff = [host, navigable_id, navigation_id, weak_loader](bool succeeded) {
        if (!weak_loader || !host->is_open())
            return;
        auto navigable = host->traversable().top_level_traversable().find(navigable_id);
        if (!navigable.has_value())
            return;
        auto navigation = navigable->navigation_with_id(navigation_id);
        if (!navigation || !navigation->state.has<CanonicalNavigation::Populating>() || navigation->loader().ptr() != weak_loader.ptr())
            return;
        if (!succeeded) {
            navigable->did_cancel_navigation(navigation_id);
            return;
        }
        weak_loader->let_host_adopt_response_body(*host, [host, navigable_id, navigation_id, weak_loader] {
            if (!weak_loader || !host->is_open())
                return;
            auto navigable = host->traversable().top_level_traversable().find(navigable_id);
            if (!navigable.has_value())
                return;
            auto navigation = navigable->navigation_with_id(navigation_id);
            if (!navigation || !navigation->state.has<CanonicalNavigation::Populating>() || navigation->loader().ptr() != weak_loader.ptr())
                return;

            // https://html.spec.whatwg.org/multipage/browsing-the-web.html#attempt-to-populate-the-history-entry's-document
            // 5. Queue a global task on the navigation and traversal task source, given navigable's active window, to run
            //    these steps:
            // NB: The page to host the document runs the task.
            host->async_populate_navigation(weak_loader->request(), weak_loader->take_result());
        });
    };
    // Wait for the destination RequestServer to acknowledge the import before the host adopts it.
    weak_loader->move_response_body_to(host->client().request_server_site_bindings(), move(finish_handoff));
    return true;
}

// A navigation's population steps run in the process recorded as its population worker at admission, which is
// the process with the live source document. That is not necessarily the process hosting the target's document.
Optional<CanonicalNavigable&> WebContentPage::population_worker_navigable(Web::HTML::CrossProcessId navigable_id) const
{
    if (auto navigable = hosted_navigable(navigable_id); navigable.has_value())
        return navigable;

    auto navigable = traversable().top_level_traversable().find(navigable_id);
    if (!navigable.has_value() || !navigable->uncommitted_navigation() || navigable->uncommitted_navigation()->worker() != this)
        return {};
    return *navigable;
}

StorageJar* WebContentPage::storage_jar(Web::StorageAPI::StorageEndpointType storage_endpoint) const
{
    if (storage_endpoint == Web::StorageAPI::StorageEndpointType::SessionStorage)
        return &traversable().top_level_traversable().session_storage();
    return client().session().storage_jar.ptr();
}

// The browser process obtains a key a page names again from the environment it was obtained for.
Optional<String> WebContentPage::canonical_storage_key(Web::HTML::EnvironmentId const& environment_id) const
{
    auto environment = hosted_environment(environment_id);
    if (!environment.has_value())
        return {};
    auto storage_key = obtain_a_storage_key(*environment);
    if (!storage_key.has_value())
        return {};
    return storage_key->to_string();
}

// A position a page sends is in the viewport of a local root it hosts, which the tab's view places in its own.
Optional<WebContentPage::ViewPosition> WebContentPage::view_position(Web::HTML::CrossProcessId local_root_id, Gfx::IntPoint position) const
{
    auto local_root = hosted_navigable(local_root_id);
    if (!local_root.has_value())
        return {};
    position.translate_by(view().traversable().local_root_offset(*local_root).to_type<int>());
    return ViewPosition { view(), position };
}

// A dialog blocks the whole tab, so every other page of the tab is told of the one a document of this page opened.
void WebContentPage::did_open_dialog(Web::PendingDialog dialog, Utf16String const& message)
{
    traversable().for_each_hosting_page([&](WebContentPage& page) {
        if (&page != this)
            page.async_did_open_dialog_in_another_process(dialog, message);
    });
}

void WebContentPage::maybe_record_history_visit_for_current_load(URL::URL const& url, Optional<String> title, StringView reason)
{
    auto normalized_url = normalize_url_for_history(url);
    if (!normalized_url.has_value())
        return;

    if (m_history_recorded_url_for_current_load == *normalized_url) {
        dbgln_if(WEBVIEW_HISTORY_DEBUG, "[History] Visit for page {} at '{}' was already recorded during this load before {}", m_id, *normalized_url, reason);
        return;
    }

    dbgln_if(WEBVIEW_HISTORY_DEBUG, "[History] Recording history visit for page {} at '{}' after {}", m_id, *normalized_url, reason);

    // Title and favicon updates already give us a useful history entry, so
    // do not wait for did_finish_loading() on pages that never reach it.
    // NB: Only a page that shows a tab has a view to tell the application through.
    if (!displays_tab())
        return;
    view().did_visit_page(url, title, view().m_history_visit_transition_for_current_load);
    m_history_recorded_url_for_current_load = normalized_url.release_value();
}

void WebContentPage::begin_top_level_load(URL::URL const& url)
{
    if (auto process = WebView::Application::process_manager().find_child(client().child_id()); process.has_value())
        process->set_title(OptionalNone {});

    m_history_recorded_url_for_current_load.clear();

    auto& view = this->view();
    view.m_history_visit_transition_for_current_load = view.m_history_visit_transition_for_next_load;
    view.m_history_visit_transition_for_next_load = HistoryVisitTransition::Link;
    view.did_start_navigation();

    view.set_editing_history_state(false, false);

    if (view.on_load_start)
        view.on_load_start();

    for (auto const& [id, listener] : view.m_navigation_listeners) {
        if (listener.on_load_start)
            listener.on_load_start(url);
    }
}

void WebContentPage::request_close()
{
    // The frontend may destroy the view immediately after this for pages that cannot prompt during beforeunload.
    // Keep owning the WebContent close until the page reports that its top-level traversable has been closed.
    m_detached_close_pending = true;
    async_request_close();
}

void WebContentPage::discard()
{
    async_discard_embedded_page();
    // The page stops being a history job endpoint now; queued history work must not start against it. Its
    // client outlives the discard acknowledgement, so a shared process is not closed under the page.
    m_detached_close_pending = true;
    client().unregister_embedded_page(m_id);
}

Web::CompositorContextId WebContentPage::compositor_context_id()
{
    if (!m_is_open)
        return Web::compositor_context_id_for_page(m_id);
    return client().compositor_context_id_for_page(*this);
}

bool WebContentPage::handle_and_dispatch_key_event_in_compositor(Web::KeyEvent const& event, bool allow_keyboard_scroll)
{
    auto posted = Application::the().handle_and_dispatch_key_event_in_compositor(compositor_context_id(), event, allow_keyboard_scroll);
    dbgln_if(COMPOSITOR_DEBUG, "[Compositor] UI posted key event {} for page {} to the compositor: {}", event.id, m_id, posted);
    return posted;
}

bool WebContentPage::handle_and_dispatch_pinch_event_in_compositor(Web::PinchEvent const& event)
{
    auto posted = Application::the().handle_and_dispatch_pinch_event_in_compositor(compositor_context_id(), event);
    dbgln_if(COMPOSITOR_DEBUG, "[Compositor] UI posted pinch event {} for page {} to the compositor: {}", event.id, m_id, posted);
    return posted;
}

bool WebContentPage::handle_and_dispatch_mouse_event_in_compositor(Web::MouseEvent const& event)
{
    auto posted = Application::the().handle_and_dispatch_mouse_event_in_compositor(compositor_context_id(), event);
    dbgln_if(COMPOSITOR_DEBUG, "[Compositor] UI posted mouse event {} (type {}) for page {} to the compositor: {}",
        event.id, to_underlying(event.type), m_id, posted);
    return posted;
}

void WebContentPage::did_consume_input_event_in_compositor(u64 event_id)
{
    dbgln_if(COMPOSITOR_DEBUG, "[Compositor] UI compositor consumed input event {} for page {}", event_id, m_id);
    if (displays_tab()) {
        view().did_consume_input_event_in_compositor({}, event_id);
        return;
    }

    // The view displaying the tab handed the event down; it hears the result.
    if (auto display_page = traversable().display_page(); display_page) {
        if (display_page->is_open() && display_page.ptr() != this)
            display_page->did_consume_input_event_in_compositor(event_id);
    }
}

void WebContentPage::did_update_compositor_layers(Compositing::CompositorLayersDescription const& layers)
{
    if (displays_tab())
        view().did_update_compositor_layers({}, layers);
}

void WebContentPage::did_not_dispatch_input_event_through_compositor(u64 event_id)
{
    dbgln_if(COMPOSITOR_DEBUG, "[Compositor] UI compositor did not dispatch input event {} for page {}; sending it to WebContent directly", event_id, m_id);
    if (displays_tab()) {
        view().did_not_dispatch_input_event_through_compositor({}, event_id);
        return;
    }

    if (auto display_page = traversable().display_page(); display_page) {
        if (display_page->is_open() && display_page.ptr() != this)
            display_page->did_not_dispatch_input_event_through_compositor(event_id);
    }
}

void WebContentPage::did_dispatch_input_event_through_compositor(u64 event_id, bool performed_default_action)
{
    if (displays_tab()) {
        view().did_dispatch_input_event_through_compositor({}, event_id, performed_default_action);
        return;
    }

    if (auto display_page = traversable().display_page(); display_page) {
        if (display_page->is_open() && display_page.ptr() != this)
            display_page->did_dispatch_input_event_through_compositor(event_id, performed_default_action);
    }
}

void WebContentPage::did_present_bitmap(Gfx::IntRect content_rect, Gfx::IntRect damage_rect, i32 bitmap_id, double device_pixel_ratio)
{
    dbgln_if(COMPOSITOR_DEBUG, "[Compositor] UI compositor IPC did_paint for page {} bitmap {} rect={}x{} at {},{}",
        m_id, bitmap_id, content_rect.width(), content_rect.height(), content_rect.x(), content_rect.y());
    if (displays_tab()) {
        view().server_did_paint({}, bitmap_id, content_rect.size(), damage_rect, device_pixel_ratio);
        return;
    }
    dbgln_if(COMPOSITOR_DEBUG, "[Compositor] UI dropping did_paint for page {} bitmap {}: no view", m_id, bitmap_id);
    release_presented_bitmap(bitmap_id);
}

void WebContentPage::did_present_frame_in_remote_layer(Gfx::IntRect content_rect, Gfx::IntRect damage_rect, double device_pixel_ratio)
{
    if (displays_tab())
        view().server_did_present_frame_in_remote_layer({}, content_rect.size(), damage_rect, device_pixel_ratio);
}

void WebContentPage::did_present_backing_stores(Vector<i32> bitmap_ids, Vector<Gfx::SharedImage> backing_stores)
{
    dbgln_if(COMPOSITOR_DEBUG, "[Compositor] UI received {} backing stores for page {}", backing_stores.size(), m_id);
    if (!displays_tab()) {
        // The page can begin to display the tab, when the view installs them. The compositor reserves the first
        // published buffer for the UI to install as its front buffer.
        dbgln_if(COMPOSITOR_DEBUG, "[Compositor] UI keeping {} backing stores for page {} until it displays the tab", backing_stores.size(), m_id);
        if (m_presented_backing_stores.has_value() && !m_presented_backing_stores->bitmap_ids.is_empty())
            release_presented_bitmap(m_presented_backing_stores->bitmap_ids[0]);
        m_presented_backing_stores = PresentedBackingStores { move(bitmap_ids), move(backing_stores) };
        return;
    }
    view().did_allocate_backing_stores({}, move(bitmap_ids), move(backing_stores));
}

void WebContentPage::did_add_backing_stores(Vector<i32> bitmap_ids, Vector<Gfx::SharedImage> backing_stores)
{
    dbgln_if(COMPOSITOR_DEBUG, "[Compositor] UI received {} additional backing stores for page {}", backing_stores.size(), m_id);
    if (displays_tab()) {
        view().did_add_backing_stores({}, move(bitmap_ids), move(backing_stores));
        return;
    }
    if (!m_presented_backing_stores.has_value())
        return;
    m_presented_backing_stores->bitmap_ids.extend(move(bitmap_ids));
    m_presented_backing_stores->backing_stores.extend(move(backing_stores));
}

void WebContentPage::did_retire_backing_stores(ReadonlySpan<i32> bitmap_ids)
{
    dbgln_if(COMPOSITOR_DEBUG, "[Compositor] UI retiring backing stores {} for page {}", bitmap_ids, m_id);
    if (displays_tab()) {
        view().did_retire_backing_stores({}, bitmap_ids);
        return;
    }
    if (!m_presented_backing_stores.has_value())
        return;
    // The first store is the one the view installs as its front buffer, which the compositor never retires.
    for (size_t i = m_presented_backing_stores->bitmap_ids.size(); i-- > 1;) {
        if (!bitmap_ids.contains_slow(m_presented_backing_stores->bitmap_ids[i]))
            continue;
        m_presented_backing_stores->bitmap_ids.remove(i);
        m_presented_backing_stores->backing_stores.remove(i);
    }
}

Optional<WebContentPage::PresentedBackingStores> WebContentPage::take_presented_backing_stores()
{
    auto backing_stores = move(m_presented_backing_stores);
    m_presented_backing_stores.clear();
    return backing_stores;
}

void WebContentPage::release_presented_bitmap(i32 bitmap_id)
{
    auto context_id = Web::compositor_context_id_for_page(m_id);
    if (!m_is_open || client().page_id_for_compositor_context_id(context_id) != m_id)
        return;

    Application::the().notify_compositor_presented_bitmap_ready_to_paint(context_id, bitmap_id);
}

void WebContentPage::fail_renderer_owned_downloads()
{
    auto& file_downloader = Application::the().file_downloader();
    for (auto download_id : exchange(m_renderer_owned_downloads, {}))
        file_downloader.fail_download(download_id, "Download process exited"_string);
}

void WebContentPage::close()
{
    if (m_traversable) {
        if (auto view = m_traversable->view(); view.has_value())
            Application::the().media_session_coordinator().remove({ view->view_id(), m_id, view->is_private() == IsPrivate::Yes });
    }
    PictureInPictureManager::the().close_window(*this);
    NotificationManager::the().page_did_close(*this);
    // A closed tab films nothing more.
    stop_all_video_captures();
    if (Application::has_extension_host())
        Application::extension_host().page_did_close(*this);
    m_is_open = false;
    // NB: The process can outlive the page, for the shared workers it runs, or for other pages.
    if (m_client) {
        WorkerAgentManager::the().remove_web_content_page_owner(*m_client, m_id);
        // NB: This may have been the only page of the process with a tab that is shown.
        m_client->did_change_visibility_of_a_tab();
    }
    // NB: Nothing finishes the input this page held, including a page discarded while its process hosts other pages.
    if (m_traversable) {
        if (auto view = m_traversable->view(); view.has_value())
            view->did_lose_input_event_endpoint({}, *this);
    }
    m_needs_beforeunload_check = true;
    m_had_user_edits = false;
    m_history_recorded_url_for_current_load.clear();
    if (m_client) {
        m_client->update_audio_capture_permission();
        if (auto* bidi = WebDriverBiDi::the())
            bidi->push_session_state_for_client(*m_client);
        m_client->forget_audio_playback(m_id);
        GamepadManager::the().page_closed(*this);
    }
    set_audibility(Audio::Audibility::Inaudible);
    m_web_ui = nullptr;
    auto owed_replies = move(m_owed_replies);
    for (auto owed : owed_replies)
        owe_reply(owed);
}

void WebContentPage::set_web_ui(RefPtr<WebUI> web_ui)
{
    m_web_ui = move(web_ui);
}

// A WebUI whose connection closed is dropped, unless the page has another by then.
void WebContentPage::web_ui_disconnected(Badge<WebUI>, WebUI& web_ui)
{
    if (m_web_ui == &web_ui)
        m_web_ui = nullptr;
}

void WebContentPage::owe_reply(OwedReply owed)
{
    if (m_is_open) {
        m_owed_replies.set(owed);
        return;
    }
    Core::deferred_invoke([traversable = m_traversable, owed] {
        if (traversable)
            traversable->did_not_receive_reply(owed);
    });
}

bool WebContentPage::take_owed_reply(OwedReply owed)
{
    return m_owed_replies.remove(owed);
}

static bool may_navigate_to_a_local_file(WebContentClient& requesting_client);

// The browser's own pages, such as the settings, open from its UI and from each other. A website cannot open them, which
// would let it set them up for the user to click through, as the settings are reachable by their address.
static bool may_web_content_navigate_to_an_about_url(URL::URL const& url, WebContentClient& requesting_client)
{
    if (url.serialize_path().is_one_of("blank"sv, "srcdoc"sv))
        return true;
    // NB: The browser's own pages run in processes of their own, which no website shares.
    return requesting_client.hosted_web_ui().has_value();
}

// A data: URL holds a whole page that the URL does not tell apart from any other, which fake sign-in pages use. A website
// cannot open one in a tab, as other browsers keep it from doing, but for kinds that only show something: pictures other
// than SVG, plain text, JSON and PDF. Frames and the address bar open them all.
static bool may_web_content_open_a_data_url_in_a_tab(URL::URL const& url)
{
    auto path = url.serialize_path();
    auto media_type = path.substring_view(0, path.find_any_of(",;"sv).value_or(path.length())).trim_whitespace();
    // NB: A data: URL that names no type is plain text.
    if (media_type.is_empty())
        return true;
    if (media_type.starts_with("image/"sv, CaseSensitivity::CaseInsensitive))
        return !media_type.equals_ignoring_ascii_case("image/svg+xml"sv);
    return media_type.equals_ignoring_ascii_case("text/plain"sv)
        || media_type.equals_ignoring_ascii_case("application/json"sv)
        || media_type.equals_ignoring_ascii_case("application/pdf"sv);
}

static bool may_web_content_open_in_a_tab(URL::URL const& url, WebContentClient& requesting_client)
{
    if (url.scheme() == "about"sv)
        return may_web_content_navigate_to_an_about_url(url, requesting_client);
    if (url.scheme() == "data"sv)
        return requesting_client.hosted_web_ui().has_value() || may_web_content_open_a_data_url_in_a_tab(url);
    return true;
}

// The user opens an image, video or sound from its context menu in a tab of its own. A data: URL holding one shows just
// that, whatever its format, while one of another kind would show a page the element never displayed.
static bool may_user_open_media_of_web_content_in_a_tab(URL::URL const& url, WebContentClient& requesting_client)
{
    if (may_web_content_open_in_a_tab(url, requesting_client))
        return true;
    if (url.scheme() != "data"sv)
        return false;
    auto path = url.serialize_path();
    return any_of(Array { "image/"sv, "video/"sv, "audio/"sv }, [&](auto type) {
        return path.trim_whitespace(TrimMode::Left).starts_with(type, CaseSensitivity::CaseInsensitive);
    });
}

void WebContentPage::did_request_navigation_of_navigable(Web::HTML::CrossProcessId navigable_id, Web::HTML::CrossProcessId source_navigable_id, Web::HTML::CrossProcessId source_document_id, Web::HTML::PreparedNavigationDescriptor navigation)
{
    if (navigation.url.scheme() == "file"sv && !may_navigate_to_a_local_file(client()))
        return;

    auto target = traversable().find(navigable_id);
    if (!target.has_value())
        return;

    // https://html.spec.whatwg.org/multipage/browsing-the-web.html#navigate
    // NB: The page ran the steps up to 7 for a sourceDocument it hosts. The UI process runs those guarding navigable
    //     again, with the sourceDocument and sandboxing flags it holds. sourceDocument can be in another tab, in this
    //     process's page for it.
    Optional<CanonicalNavigable&> source;
    RefPtr<WebContentPage> source_page;
    client().for_each_page([&](WebContentPage& page) {
        auto navigable = page.traversable().find(source_navigable_id);
        if (!navigable.has_value() || navigable->active_document().id() != source_document_id || !page.hosts_active_document_of(*navigable))
            return IterationDecision::Continue;
        source = *navigable;
        source_page = page;
        return IterationDecision::Break;
    });
    if (!source.has_value())
        return;
    auto& source_document = source->active_document();
    if ((navigation.url.scheme() == "about"sv && !may_web_content_navigate_to_an_about_url(navigation.url, client()))
        || (navigation.url.scheme() == "data"sv && target->is_top_level_traversable() && !client().hosted_web_ui().has_value() && !may_web_content_open_a_data_url_in_a_tab(navigation.url))) {
        refuse_navigation_from_web_content(*target, navigation.url, navigation.navigation_id);
        return;
    }
    auto const& fetch_client = navigation.source_snapshot_params.fetch_client;
    if (!fetch_client.has_value() || fetch_client->id != source_document.relevant_global_object().relevant_settings_object().id()) {
        client().did_misbehave("did_request_navigation_of_navigable"sv, "fetch client is not the source document's environment"sv);
        return;
    }

    // 6. Otherwise:
    //    2. If sourceDocument's node navigable is not allowed by sandboxing to navigate navigable given
    //       sourceSnapshotParams:
    //       2. Return.
    Web::InitiatorSourceSnapshot source_snapshot_params {
        .sandboxing_flags = navigation.source_snapshot_params.sandboxing_flags | source_document.active_sandboxing_flag_set(),
        .has_transient_activation = navigation.source_snapshot_params.has_transient_activation,
    };
    if (!source->allowed_by_sandboxing_to_navigate(*target, source_snapshot_params))
        return;

    //    3. Set initiatorOriginSnapshot to sourceDocument's origin.
    navigation.initiator_origin_snapshot = source_document.origin();

    target->begin_navigation(move(navigation), move(source_page), client().local_file_access());
}

// A navigation the browser refuses ends as canceled, so that whoever waits for it, such as WebDriver, does not wait for a
// load that never comes, and the tab says quietly why nothing happened.
void WebContentPage::refuse_navigation_from_web_content(CanonicalNavigable& target, URL::URL const& url, Utf16String const& navigation_id)
{
    if (auto* webdriver_bidi = WebDriverBiDi::the())
        webdriver_bidi->navigation_failed(target, { .id = navigation_id, .status = WebDriverBiDi::NavigationStatusType::Canceled, .url = url });
    if (displays_tab())
        view().did_refuse_navigation_from_web_content({}, url);
}

static bool navigation_can_violate(Web::ContentSecurityPolicy::RemoteViolationDirective directive, CanonicalNavigable const& navigable, Web::HTML::NavigationPopulationRequest const& request)
{
    switch (directive) {
    case Web::ContentSecurityPolicy::RemoteViolationDirective::FrameSrc:
    case Web::ContentSecurityPolicy::RemoteViolationDirective::ObjectSrc:
        return !navigable.is_top_level_traversable();
    case Web::ContentSecurityPolicy::RemoteViolationDirective::FormAction:
        return request.csp_navigation_type == Web::ContentSecurityPolicy::Directives::NavigationType::FormSubmission;
    }
    VERIFY_NOT_REACHED();
}

// The request's URL can be upgraded from http to https before the check, by upgrade-insecure-requests or HSTS, so the
// report then names the upgraded URL.
static URL::URL reported_navigation_url(Web::HTML::NavigationPopulationRequest const& request, bool url_is_https)
{
    auto url = request.history_entry.url;
    if (url_is_https && url.scheme() == "http"sv) {
        url.set_scheme("https"_string);
        // NB: Unlike the URL parser, setting the scheme does not remove a port that is the new scheme's default port.
        if (url.port() == 443)
            url.set_port({});
    }
    return url;
}

// The process populating a navigation reports a violation of a policy of its source, which goes to the page found
// hosting the source when the navigation was requested, while that page still hosts it.
void WebContentPage::did_report_navigation_violation(Web::HTML::CrossProcessId navigable_id, Utf16String navigation_id, u64 policy_index, Web::ContentSecurityPolicy::RemoteViolationDirective directive, bool url_is_https)
{
    auto navigable = population_worker_navigable(navigable_id);
    if (!navigable.has_value())
        return;
    auto navigation = navigable->navigation_with_id(navigation_id);
    auto* creating = navigation ? navigation->state.get_pointer<CanonicalNavigation::CreatingNavigationParams>() : nullptr;
    if (!creating || navigation->worker() != this)
        return;

    auto const& request = creating->loader->request();
    auto const& fetch_client = request.source_snapshot_params.fetch_client;
    if (!fetch_client.has_value() || !navigation_can_violate(directive, *navigable, request)) {
        client().did_misbehave("did_report_navigation_violation"sv, "violation the navigation cannot have"sv);
        return;
    }

    auto const& source_page = navigation->source_page;
    if (!source_page || !source_page->is_open() || !source_page->hosted_environment(fetch_client->id).has_value())
        return;

    source_page->async_report_violation_of_environment(fetch_client->id, policy_index, directive, reported_navigation_url(request, url_is_https));
}

// The process populating a child navigable's navigation reports a violation of a policy of the navigable's container's
// node document, which goes to the page hosting that document.
void WebContentPage::did_report_container_document_navigation_violation(Web::HTML::CrossProcessId navigable_id, Utf16String navigation_id, u64 policy_index, Web::ContentSecurityPolicy::RemoteViolationDirective directive, bool url_is_https)
{
    auto navigable = population_worker_navigable(navigable_id);
    if (!navigable.has_value())
        return;
    auto navigation = navigable->navigation_with_id(navigation_id);
    auto* creating = navigation ? navigation->state.get_pointer<CanonicalNavigation::CreatingNavigationParams>() : nullptr;
    if (!creating || navigation->worker() != this)
        return;

    auto const& request = creating->loader->request();
    if (directive == Web::ContentSecurityPolicy::RemoteViolationDirective::FormAction || !navigation_can_violate(directive, *navigable, request)) {
        client().did_misbehave("did_report_container_document_navigation_violation"sv, "violation the navigation cannot have"sv);
        return;
    }

    auto* container_document = navigable->container_document();
    if (!container_document)
        return;
    auto const& host = container_document->host();
    if (!host || !host->is_open())
        return;

    auto const& environment_id = container_document->relevant_global_object().relevant_settings_object().id();
    host->async_report_violation_of_environment(environment_id, policy_index, directive, reported_navigation_url(request, url_is_https));
}

void WebContentPage::did_post_message_to_navigable(Web::HTML::CrossProcessId navigable_id, Web::HTML::PostedMessageDescriptor posted_message)
{
    // https://html.spec.whatwg.org/multipage/web-messaging.html#window-post-message-steps
    // 2. Let incumbentSettings be the incumbent settings object.
    // NB: The posting process determined it. Any page of that process can host it, since the request comes through the
    //     page holding the target's tab.
    auto incumbent_settings = client().hosted_environment(posted_message.incumbent_settings_id);

    // 8. Queue a global task on the posted message task source given targetWindow to run the following steps:
    // NB: The process hosting targetWindow's document queues it, with the origin and source given here.
    auto endpoint = endpoint_hosting_navigable_represented_by(navigable_id);
    if (!endpoint)
        return;

    // 8.2. Let origin be incumbentSettings's origin.
    // AD-HOC: For a window whose document this process no longer holds, which a same-origin document can still call
    //         into, the origin the posting process gives is taken if that process hosts a document of that origin.
    Optional<URL::Origin> origin;
    if (incumbent_settings.has_value())
        origin = incumbent_settings->origin();
    else if (client().hosts_a_document_of_origin(posted_message.source_origin))
        origin = move(posted_message.source_origin);
    if (!origin.has_value())
        return;

    // 8.3. Let source be the WindowProxy object corresponding to incumbentSettings's global object (a Window object).
    // NB: The source must be a navigable the posting process hosts.
    Optional<Web::HTML::CrossProcessId> source_navigable_id;
    if (posted_message.source_navigable_id.has_value() && client().hosted_navigable(*posted_message.source_navigable_id).has_value())
        source_navigable_id = posted_message.source_navigable_id;

    Web::HTML::MessageDescriptor message {
        .serialize_with_transfer_result = move(posted_message.serialize_with_transfer_result),
        .target_origin = move(posted_message.target_origin),
        .source_origin = origin.release_value(),
        .source_navigable_id = source_navigable_id,
    };
    endpoint->async_deliver_posted_message(navigable_id, move(message));
}

void WebContentPage::did_request_focusing_steps_for_navigable(Web::HTML::CrossProcessId navigable_id, Web::HTML::FocusTrigger focus_trigger)
{
    auto navigable = traversable().find(navigable_id);
    if (!navigable.has_value() || !holds_container_of(*navigable, "did_request_focusing_steps_for_navigable"sv))
        return;

    // The focusing steps for a navigable container go on in the process hosting its content navigable's document.
    auto endpoint = endpoint_hosting_navigable_represented_by(navigable_id);
    if (!endpoint)
        return;
    // The requesting page has moved focus to the container, so the tab's focused navigable is the content navigable
    // from here on. Recording it before the host runs the steps keeps a report the requesting page makes meanwhile
    // ahead of the host's, which only confirms this.
    traversable().set_focused_navigable(*navigable, *this);
    endpoint->async_run_focusing_steps_for_navigable(navigable_id, focus_trigger);
}

void WebContentPage::did_request_window_focus_of_navigable(Web::HTML::CrossProcessId navigable_id)
{
    // window.focus() on a window another process hosts runs there.
    auto endpoint = endpoint_hosting_navigable_represented_by(navigable_id);
    if (!endpoint)
        return;
    endpoint->async_focus_window_of_navigable(navigable_id);
}

void WebContentPage::did_request_set_opener_of_navigable(Web::HTML::CrossProcessId navigable_id, Web::HTML::CrossProcessId opener_navigable_id)
{
    // window.open() on a navigable another process hosts sets the opener of its active browsing context there, to that
    // of a navigable the requesting process hosts. The request comes through the page holding the target's tab, which
    // is not the opener's when the two are different tabs.
    if (!client().hosted_navigable(opener_navigable_id).has_value())
        return;

    auto endpoint = endpoint_hosting_navigable_represented_by(navigable_id);
    if (!endpoint)
        return;
    endpoint->async_set_opener_of_navigable(navigable_id, opener_navigable_id);
}

void WebContentPage::did_completely_finish_loading(Web::HTML::CrossProcessId navigable_id, Web::HTML::CrossProcessId document_id)
{
    // Only the process hosting a document speaks for it.
    auto navigable = traversable().find(navigable_id);
    if (!navigable.has_value())
        return;
    auto document = navigable->document_with_id(document_id);
    if (!document || document->host() != this)
        return;
    navigable->document_completely_finished_loading(*document);
}

void WebContentPage::did_create_populated_document_with_an_origin_of_its_own(Web::HTML::CrossProcessId navigable_id, Web::HTML::CrossProcessId document_id, Web::HTML::PopulatedDocumentOrigin origin, Web::HTML::EnvironmentId environment_id)
{
    if (auto navigable = traversable().find(navigable_id); navigable.has_value())
        navigable->did_create_populated_document_with_an_origin_of_its_own(*this, document_id, origin, environment_id);
}

void WebContentPage::did_create_child_frame(Web::HTML::CrossProcessId parent_frame_id, Web::HTML::CrossProcessId container_document_id, Web::HTML::CrossProcessId frame_id, Web::HTML::HostedNavigableState hosted_state, Web::HTML::PendingSessionHistoryEntryDescriptor initial_history_entry, URL::Origin origin, Web::HTML::EnvironmentId environment_id, Web::HTML::CrossProcessId document_id)
{
    auto& traversable = this->traversable();

    // The parent can be gone by the time its frame is reported: its own container was removed meanwhile.
    auto parent_navigable = traversable.find(parent_frame_id);
    if (!parent_navigable.has_value())
        return;

    auto container_document = parent_navigable->document_with_id(container_document_id);
    if (!container_document || container_document->host() != this) {
        client().did_misbehave("did_create_child_frame"sv, "frame created in a document the page does not hold"sv);
        return;
    }

    if (traversable.find(frame_id).has_value()) {
        client().did_misbehave("did_create_child_frame"sv, "frame created with an existing navigable's id"sv);
        return;
    }

    // NB: A new frame takes over a nested history below, which gets the frame's ID. One that already has it is another
    //     frame's, possibly of another site.
    if (traversable.session_history().has_nested_history(frame_id)) {
        client().did_misbehave("did_create_child_frame"sv, "frame created with the id of another frame's history"sv);
        return;
    }

    hosted_state.container.document_active_sandboxing_flag_set = container_document->active_sandboxing_flag_set();
    hosted_state.container.document_embedder_policy = container_document->embedder_policy();
    hosted_state.container.document_permissions_policy = container_document->permissions_policy();
    traversable.adopt_nested_history_for_created_child(*parent_navigable, *container_document, frame_id);

    // https://html.spec.whatwg.org/multipage/document-sequences.html#create-a-new-child-navigable
    // NB: The process creating the navigable reports the entry that initializing it, in step 8, created.
    auto initial_entry = CanonicalSessionHistoryEntry::create_from_descriptor(Web::HTML::create_session_history_entry_descriptor(move(initial_history_entry), 0));
    if (initial_entry.is_error()) {
        client().did_misbehave("did_create_child_frame"sv, "invalid initial session history entry"sv);
        return;
    }

    // 2. Let group be element's node document's browsing context's top-level browsing context's group.
    auto group = container_document->browsing_context().top_level_browsing_context().group();

    // 3. Let browsingContext and document be the result of creating a new browsing context and document given element's node document, element, and group.
    auto document = CanonicalBrowsingContext::create_a_new_browsing_context_and_document(container_document.ptr(), hosted_state.container, *group, document_id, move(environment_id), move(origin)).document;

    // 6. Let documentState be a new document state, with
    //    document: document
    //    initiator origin: document's origin
    //    origin: document's origin
    //    navigable target name: targetName
    //    about base URL: document's about base URL
    // NB: The process creating the navigable holds documentState's other fields, and reports its ID with the navigable's
    //     state.
    auto& document_state = *initial_entry.value()->document_state;
    document_state.initiator_origin = document->origin();
    document_state.origin = document->origin();

    // 7. Let navigable be a new navigable.
    // 8. Initialize the navigable navigable given documentState and parentNavigable.
    traversable.insert(*this, *parent_navigable, *container_document, frame_id, move(hosted_state), initial_entry.release_value(), move(document));
}

void WebContentPage::did_set_browser_zoom(double factor)
{
    // NB: Only the internals object asks for this. The user zooms through the browser's own commands.
    if (!WebContentClient::renderers_may_synthesize_input_for_testing()) {
        client().did_misbehave("did_set_browser_zoom"sv, "not a test"sv);
        return;
    }
    view().set_zoom(factor);
}

void WebContentPage::did_set_device_pixel_ratio_for_testing(double device_pixel_ratio)
{
    if (!WebContentClient::renderers_may_synthesize_input_for_testing()) {
        client().did_misbehave("did_set_device_pixel_ratio_for_testing"sv, "not a test"sv);
        return;
    }
    view().set_device_pixel_ratio_for_testing(*this, device_pixel_ratio);
}

void WebContentPage::did_find_in_page(size_t current_match_index, Optional<size_t> total_match_count)
{
    if (displays_tab()) {
        if (view().on_find_in_page)
            view().on_find_in_page(current_match_index, total_match_count);
    }
}

void WebContentPage::did_request_certificate_warning(URL::URL url, Web::HTML::CrossProcessId document_state_id)
{
    if (displays_tab())
        view().did_request_certificate_warning({}, url, document_state_id);
}

void WebContentPage::did_request_https_only_warning(URL::URL url, Web::HTML::CrossProcessId document_state_id, bool tls_problem)
{
    if (displays_tab())
        view().did_request_https_only_warning({}, url, document_state_id, tls_problem);
}

void WebContentPage::did_change_reader_view_availability(Web::HTML::CrossProcessId document_state_id, bool available)
{
    if (displays_tab())
        view().did_change_reader_view_availability({}, document_state_id, available);
}

void WebContentPage::did_find_web_app_manifest(Web::HTML::CrossProcessId document_state_id, URL::URL manifest_url)
{
    if (displays_tab())
        view().did_find_web_app_manifest({}, document_state_id, move(manifest_url));
}

void WebContentPage::did_block_pop_up(Web::HTML::CrossProcessId document_state_id)
{
    if (displays_tab())
        view().did_block_pop_up({}, document_state_id);
}

void WebContentPage::did_extract_reader_article(Web::HTML::CrossProcessId document_state_id, bool found, String title, Optional<String> byline, Optional<String> site_name, String content_html, u32 word_count)
{
    if (!displays_tab())
        return;
    Optional<Web::ReaderArticle> article;
    if (found)
        article = Web::ReaderArticle { .title = move(title), .byline = move(byline), .site_name = move(site_name), .content_html = sanitize_reader_html(content_html), .word_count = word_count };
    view().did_extract_reader_article({}, document_state_id, move(article));
}

void WebContentPage::did_request_cursor_change(Gfx::Cursor cursor)
{
    view().did_request_cursor_change({}, move(cursor));
}

void WebContentPage::did_update_editing_history_state(bool can_undo, bool can_redo)
{
    // Undo and redo go to the page hosting the tab's focused navigable.
    auto host = view().traversable().focused_navigable_host();
    if (host != *this)
        return;
    view().set_editing_history_state(can_undo, can_redo);
}

void WebContentPage::did_set_text_fragment_indication_visibility(bool visible)
{
    if (displays_tab())
        view().set_text_fragment_indication_visibility({}, visible);
}

void WebContentPage::did_enter_tooltip_area(ByteString title)
{
    view().did_enter_tooltip_area({}, move(title));
}

void WebContentPage::did_leave_tooltip_area()
{
    view().did_leave_tooltip_area({});
}

void WebContentPage::did_hover_link(URL::URL url)
{
    if (view().on_link_hover)
        view().on_link_hover(url);
}

void WebContentPage::did_unhover_link()
{
    if (view().on_link_unhover)
        view().on_link_unhover();
}

static Optional<URL::Origin> initiator_origin_snapshot(URL::Origin const& given_origin, Web::HTML::NavigationSourceSnapshot const& source_snapshot_params, WebContentClient& hosting_client);

// A page reaches local file content only by navigating there from local file content, or from the browser's UI: a
// process holding none could otherwise come to host a file: document, and with it read every file the user can.
static bool may_navigate_to_a_local_file(WebContentClient& requesting_client)
{
    return requesting_client.may_read_local_files();
}

// A navigation a page asked the browser's UI to start for it, with the initiator origin the UI process takes from the
// fetch client — as it does for a navigation the page starts itself, so a process names only a source it hosts.
static Optional<Web::HTML::PreparedNavigationDescriptor> navigation_from_page(WebContentClient& requesting_client, Web::HTML::PreparedNavigationDescriptor navigation)
{
    // A page's own click or context menu names a document the page's process hosts, so only that process vouches for it.
    auto initiator_origin = initiator_origin_snapshot(navigation.initiator_origin_snapshot, navigation.source_snapshot_params, requesting_client);
    if (!initiator_origin.has_value())
        return {};
    if (navigation.url.scheme() == "file"sv && !may_navigate_to_a_local_file(requesting_client))
        return {};
    navigation.initiator_origin_snapshot = initiator_origin.release_value();
    return navigation;
}

void WebContentPage::did_click_link(Web::HTML::PreparedNavigationDescriptor navigation, ByteString, unsigned modifiers)
{
    // A page follows a link in its own tab by navigating, which the checks for navigations cover. The browser opens only
    // the links the user clicks to get a new tab.
    if ((modifiers & Web::UIEvents::Mod_PlatformCtrl) == 0) {
        client().did_misbehave("did_click_link"sv, "not a click that opens a new tab"sv);
        return;
    }
    auto verified_navigation = navigation_from_page(client(), move(navigation));
    if (!verified_navigation.has_value())
        return;
    // NB: A link the browser does not handle itself is an external application's. The page asking to open it is not
    //     the browser's UI, so the request takes the page's path, which honors only input the UI process saw.
    if (!is_url_handled_internally(verified_navigation->url)) {
        view().handle_external_url({}, verified_navigation->url, verified_navigation->initiator_origin_snapshot, verified_navigation->source_snapshot_params.has_transient_activation && has_transient_user_activation());
        return;
    }
    open_clicked_link_in_new_tab(verified_navigation.release_value(), (modifiers & Web::UIEvents::Mod_Shift) ? Web::HTML::ActivateTab::Yes : Web::HTML::ActivateTab::No);
}

void WebContentPage::open_clicked_link_in_new_tab(Web::HTML::PreparedNavigationDescriptor navigation, Web::HTML::ActivateTab activate_tab)
{
    // NB: The renderer sends a link to open in a new tab only for the user's own click, which the view delivered. That
    //     click opens the link whatever activation the page used up for other things, such as a popup its click handler
    //     opened.
    if (!view().take_input_to_open_link_in_new_tab({}, *this))
        return;
    // A link opens in a new tab only what it could open in its own.
    if (!may_web_content_open_in_a_tab(navigation.url, client())) {
        view().did_refuse_navigation_from_web_content({}, navigation.url);
        return;
    }
    view().open_navigation_in_new_tab(move(navigation), activate_tab);
}

void WebContentPage::did_middle_click_link(Web::HTML::PreparedNavigationDescriptor navigation, ByteString, unsigned)
{
    auto verified_navigation = navigation_from_page(client(), move(navigation));
    if (!verified_navigation.has_value())
        return;
    // NB: A link the browser does not handle itself is an external application's. The page asking to open it is not
    //     the browser's UI, so the request takes the page's path, which honors only input the UI process saw.
    if (!is_url_handled_internally(verified_navigation->url)) {
        view().handle_external_url({}, verified_navigation->url, verified_navigation->initiator_origin_snapshot, verified_navigation->source_snapshot_params.has_transient_activation && has_transient_user_activation());
        return;
    }
    open_clicked_link_in_new_tab(verified_navigation.release_value(), Web::HTML::ActivateTab::No);
}

void WebContentPage::did_request_external_url(URL::URL url, URL::Origin initiator_origin, bool has_transient_activation)
{
    // The banking window opens no other app.
    if (Application::the().is_banking_profile())
        return;
    // The user is told which site asks, so a page names only a site its process hosts. Without one, as when another
    // site's server redirected to the URL, the prompt speaks of the page.
    if (!client().hosts_a_document_of_origin(initiator_origin))
        initiator_origin = URL::Origin::create_opaque();
    // NB: The page's own claim of activation counts only along with input the UI process delivered to it.
    view().handle_external_url({}, move(url), move(initiator_origin), has_transient_activation && has_transient_user_activation());
}

void WebContentPage::did_inspect_storage(u64 request_id, String storage_items)
{
    if (displays_tab()) {
        auto handler = view().on_received_storage_items.take(request_id);
        if (handler.has_value())
            (*handler)(parse_storage_items(storage_items));
    }
}

void WebContentPage::did_inspect_grid_layouts(String grid_layouts)
{
    if (displays_tab()) {
        if (view().on_received_grid_layouts)
            view().on_received_grid_layouts(parse_json_array(grid_layouts, "grid layouts"sv));
    }
}

void WebContentPage::did_inspect_current_grid(String grid_layout)
{
    if (displays_tab()) {
        if (view().on_received_current_grid)
            view().on_received_current_grid(parse_optional_json_object(grid_layout, "current grid"sv));
    }
}

void WebContentPage::did_inspect_current_flexbox(String flexbox_layout)
{
    if (displays_tab()) {
        if (view().on_received_current_flexbox)
            view().on_received_current_flexbox(parse_optional_json_object(flexbox_layout, "current flexbox"sv));
    }
}

void WebContentPage::did_inspect_indexed_database(u64 request_id, String result)
{
    if (displays_tab())
        view().did_receive_indexed_database_inspection(request_id, parse_json(result, "IndexedDB inspection result"sv));
}

void WebContentPage::did_inspect_accessibility_tree(String accessibility_tree)
{
    if (displays_tab()) {
        if (view().on_received_accessibility_tree)
            view().on_received_accessibility_tree(parse_json(accessibility_tree, "accessibility tree"sv));
    }
}

void WebContentPage::did_get_accessibility_tree(u64 sequence, Vector<AccessibilityNodeData> nodes)
{
    if (displays_tab()) {
        if (view().on_accessibility_tree_received)
            view().on_accessibility_tree_received(sequence, move(nodes));
    }
}

void WebContentPage::did_change_accessibility_tree(u64 base_sequence, u64 sequence, AccessibilityTreeDelta delta)
{
    if (displays_tab()) {
        if (view().on_accessibility_tree_changed)
            view().on_accessibility_tree_changed(base_sequence, sequence, move(delta));
    }
}

void WebContentPage::did_accessibility_focus_change(i64 focused_node_id)
{
    if (displays_tab()) {
        if (view().on_accessibility_focus_changed)
            view().on_accessibility_focus_changed(focused_node_id);
    }
}

void WebContentPage::did_get_hovered_node_id(Web::UniqueNodeID node_id)
{
    if (displays_tab()) {
        if (view().on_received_hovered_node_id)
            view().on_received_hovered_node_id(node_id);
    }
}

void WebContentPage::did_get_node_id_at_position(u64 request_id, Web::UniqueNodeID node_id)
{
    if (displays_tab()) {
        view().did_receive_node_hit_test(request_id, node_id);
    }
}

void WebContentPage::did_get_element_blocking_candidates(u64 request_id, String candidates_json)
{
    if (displays_tab())
        view().did_receive_element_blocking_candidates(request_id, candidates_json);
}

void WebContentPage::did_list_style_sheets(Vector<Web::CSS::StyleSheetIdentifier> stylesheets)
{
    if (displays_tab()) {
        if (view().on_received_style_sheet_list)
            view().on_received_style_sheet_list(stylesheets);
    }
}

void WebContentPage::did_get_style_sheet_source(Web::CSS::StyleSheetIdentifier identifier, URL::URL base_url, Utf16String source)
{
    if (displays_tab()) {
        if (view().on_received_style_sheet_source)
            view().on_received_style_sheet_source(identifier, base_url, source);
    }
}

void WebContentPage::did_list_devtools_sources(u64 request_id, Vector<Web::HTML::ScriptRegistryDescription> sources)
{
    if (displays_tab()) {
        auto handler = view().on_received_devtools_sources.take(request_id);
        if (handler.has_value())
            (*handler)(move(sources));
    }
}

void WebContentPage::did_get_devtools_source(Web::HTML::ScriptRegistryIdentifier source_id, Optional<Web::HTML::ScriptRegistryContent> source)
{
    if (displays_tab()) {
        auto handler = view().on_received_devtools_source.take(source_id);
        if (handler.has_value())
            (*handler)(move(source));
    }
}

void WebContentPage::did_add_devtools_source(Web::HTML::ScriptRegistryDescription source)
{
    if (displays_tab()) {
        if (view().on_devtools_source_available)
            view().on_devtools_source_available(move(source));
    }
}

void WebContentPage::did_pause_debugger(DebuggerPause pause)
{
    if (displays_tab()) {
        view().did_pause_debugger({});
        if (view().on_debugger_paused)
            view().on_debugger_paused(move(pause));
    }
}

void WebContentPage::did_resume_debugger()
{
    if (displays_tab())
        view().did_resume_debugger({});
}

void WebContentPage::did_complete_debugger_breakpoint_operation(u64 request_id, Optional<String> error)
{
    if (displays_tab())
        view().did_complete_debugger_breakpoint_operation(request_id, move(error));
}

void WebContentPage::did_take_screenshot(Gfx::ShareableBitmap screenshot)
{
    if (displays_tab())
        view().did_receive_screenshot({}, screenshot);
}

// A page that does not display its tab has no one to offer printing to, so its printing steps go on at once.
void WebContentPage::did_request_print()
{
    if (displays_tab())
        view().did_request_print({});
    else
        async_print_dialog_closed();
}

void WebContentPage::did_render_print_page(u32 page_index, u32 page_count, Gfx::ShareableBitmap page, i32 content_top, i32 content_height)
{
    if (displays_tab())
        view().did_render_print_page({}, page_index, page_count, page, content_top, content_height);
}

void WebContentPage::did_finish_print_rendering(bool success)
{
    if (displays_tab())
        view().did_finish_print_rendering({}, success);
}

void WebContentPage::did_get_internal_page_info(WebView::PageInfoType type, Optional<Core::AnonymousBuffer> info)
{
    if (displays_tab())
        view().did_receive_internal_page_info({}, type, info);
}

void WebContentPage::did_describe_owners_of_visual_context_nodes(u64 structural_epoch, Vector<u32> spatial_node_indices, Vector<u32> effect_node_indices, Vector<String> owners)
{
    if (displays_tab())
        view().did_describe_owners_of_visual_context_nodes({}, structural_epoch, spatial_node_indices, effect_node_indices, owners);
}

void WebContentPage::did_get_selected_text(u64 request_id, ByteString selection)
{
    view().did_receive_selected_text({}, request_id, move(selection));
}

void WebContentPage::did_get_selected_text_for_lookup(u64 request_id, Optional<DictionaryLookup> lookup)
{

    // The page hosting the tab's focused navigable gives the baseline origin in the viewport of its local root.
    if (lookup.has_value() && lookup->baseline_origin.has_value())
        lookup->baseline_origin->translate_by(view().traversable().focused_navigable_host_offset().to_type<int>());
    view().did_receive_selected_text_for_lookup({}, request_id, move(lookup));
}

void WebContentPage::did_select_word_for_dictionary_lookup(u64 request_id, bool selected)
{
    view().did_select_word_for_dictionary_lookup({}, request_id, selected);
}

void WebContentPage::did_cut_selected_text(u64 request_id, ByteString selection)
{
    view().did_cut_selected_text({}, request_id, move(selection));
}

void WebContentPage::did_execute_js_console_input(DebuggerValue result)
{
    if (displays_tab()) {
        if (view().on_received_js_console_result)
            view().on_received_js_console_result(move(result));
    }
}

void WebContentPage::did_output_js_console_message(ConsoleOutput console_output)
{
    if (displays_tab()) {
        if (view().on_console_message)
            view().on_console_message(move(console_output));
    }
}

static void write_network_log_for_blocked_request(Web::PageId, URL::URL const&, String const&);

// https://developer.chrome.com/docs/extensions/reference/api/declarativeNetRequest#type-Redirect: a page that a rule
// sends to a file of its extension, such as a notice that the site is blocked. The browser checks what the page asks:
// the extension must be one that sets such rules, and the file one that it lets web pages open.
void WebContentPage::did_request_extension_navigation(URL::URL url, URL::URL redirected_url)
{
    if (!Application::has_extension_net_request() || url.scheme() != "dumango-extension"sv || !url.host().has_value())
        return;
    auto extension = Application::extension_store().find(MUST(String::from_utf8(url.serialized_host())));
    if (!extension.has_value() || !extension->enabled || !(extension->manifest.has_permission("declarativeNetRequest"sv) || extension->manifest.has_permission("declarativeNetRequestWithHostAccess"sv)))
        return;
    // NB: Only the process loading the tab's page learns that a rule redirects it, not one that hosts a frame of it.
    if (!population_worker_navigable(traversable().top_level_traversable().id()).has_value())
        return;
    // NB: As in Chrome, the file must be one that the site the tab was going to may open.
    auto path_bytes = URL::percent_decode(url.serialize_path());
    auto path = StringView { path_bytes }.trim("/"sv, TrimMode::Left);
    if (!extension->manifest.is_web_accessible(path, redirected_url))
        return;
    view().load_from_browser_ui(url);
}

void WebContentPage::did_match_extension_rules(Vector<String> extension_ids, Vector<String> ruleset_ids, Vector<i32> rule_ids, Vector<u8> actions)
{
    if (!Application::has_extension_net_request() || extension_ids.size() != ruleset_ids.size() || extension_ids.size() != rule_ids.size() || extension_ids.size() != actions.size())
        return;
    Vector<Web::Extensions::NetRequest::MatchedRule> matched;
    for (size_t i = 0; i < extension_ids.size() && i < 64; ++i) {
        if (actions[i] > to_underlying(Web::Extensions::NetRequest::ActionType::AllowAllRequests))
            continue;
        matched.append({ move(extension_ids[i]), move(ruleset_ids[i]), rule_ids[i], static_cast<Web::Extensions::NetRequest::ActionType>(actions[i]) });
    }
    Optional<u64> tab_id;
    if (Application::has_extension_host())
        tab_id = Application::extension_host().tab_id_for(view());
    Application::extension_net_request().did_match_rules(tab_id, matched);
}

void WebContentPage::did_block_resource(URL::URL url, String kind)
{
    write_network_log_for_blocked_request(m_id, url, kind);
    Application::the().note_blocked_request();
    view().did_block_resource({}, url, kind);
}

// A log of the requests of all tabs, for finding which layer answers a request, when the environment variable
// DUMANGO_NETLOG names a file. Queries keep the names of their parameters only, as their values may be tokens.
static Core::File* network_log()
{
    static OwnPtr<Core::File> file;
    static bool opened = false;
    if (!opened) {
        opened = true;
        if (auto path = Core::Environment::get("DUMANGO_NETLOG"sv); path.has_value() && !path->is_empty()) {
            if (auto result = Core::File::open(*path, Core::File::OpenMode::Write | Core::File::OpenMode::Append, 0600); !result.is_error())
                file = result.release_value();
        }
    }
    return file.ptr();
}

static ByteString url_for_network_log(URL::URL const& url)
{
    StringBuilder builder;
    builder.appendff("{}://{}{}", url.scheme(), url.serialized_host(), url.serialize_path());
    if (auto query = url.query(); query.has_value() && !query->is_empty()) {
        builder.append('?');
        bool first = true;
        for (auto part : query->split_view('&')) {
            if (!first)
                builder.append('&');
            first = false;
            auto name = part.find('=').has_value() ? part.substring_view(0, *part.find('=')) : part;
            builder.appendff("{}=<{}>", name, part.length() - name.length());
        }
    }
    return builder.to_byte_string();
}

template<typename... Parameters>
static void write_network_log(CheckedFormatString<Parameters...>&& format, Parameters const&... parameters)
{
    auto* file = network_log();
    if (!file)
        return;
    StringBuilder builder;
    builder.appendff("{} ", UnixDateTime::now().milliseconds_since_epoch());
    builder.appendff(move(format), parameters...);
    builder.append('\n');
    (void)file->write_until_depleted(builder.string_view().bytes());
}

static void write_network_log_for_blocked_request(Web::PageId page_id, URL::URL const& url, String const& kind)
{
    write_network_log("blocked page={} {} ({})", page_id, url_for_network_log(url), kind);
}

void WebContentPage::did_start_network_request(u64 request_id, URL::URL url, ByteString method, Vector<HTTP::Header> request_headers, ByteBuffer request_body, Optional<String> initiator_type, String referrer_policy, bool is_navigation_request, Web::Fetch::Infrastructure::RequestPriority priority)
{
    if (network_log()) {
        StringBuilder cache_headers;
        for (auto const& header : request_headers) {
            if (header.name.is_one_of_ignoring_ascii_case("cache-control"sv, "pragma"sv, "if-none-match"sv, "if-modified-since"sv, "service-worker"sv))
                cache_headers.appendff(" {}: {};", header.name, header.value);
        }
        write_network_log("start page={} id={} {} {} navigation={} initiator={} body={}{}", m_id, request_id, method, url_for_network_log(url), is_navigation_request, initiator_type.value_or("-"_string), request_body.size(), cache_headers.string_view());
        // NB: The bodies of the requests whose path holds DUMANGO_NETLOG_BODIES, such as a site's error reports, go
        //     to the log too, as the only way to see what a site complains about.
        if (auto pattern = Core::Environment::get("DUMANGO_NETLOG_BODIES"sv); pattern.has_value() && !pattern->is_empty() && url.serialize_path().contains(*pattern))
            write_network_log("body page={} id={} {}", m_id, request_id, StringView { request_body.bytes().trim(65536) });
    }
    if (displays_tab()) {
        if (view().on_network_request_started)
            view().on_network_request_started(request_id, url, method, request_headers, move(request_body), move(initiator_type), move(referrer_policy), is_navigation_request, priority);
    }
}

void WebContentPage::did_receive_network_response_body(u64 request_id, ByteBuffer data)
{
    write_network_log("data page={} id={} bytes={}", m_id, request_id, data.size());
    if (displays_tab()) {
        if (view().on_network_response_body_received)
            view().on_network_response_body_received(request_id, move(data));
    }
}

void WebContentPage::did_finish_network_request(u64 request_id, u64 body_size, Requests::RequestTimingInfo timing_info, Optional<Requests::NetworkError> network_error)
{
    write_network_log("finish page={} id={} size={} error={}", m_id, request_id, body_size, network_error.has_value() ? Requests::network_error_to_string(*network_error) : "-"sv);
    if (displays_tab()) {
        if (view().on_network_request_finished)
            view().on_network_request_finished(request_id, body_size, timing_info, network_error);
    }
}

// A dialog is the user's to answer. Only WebDriver answers one through a page, for which any page of the tab, such as an
// advertisement's frame, could otherwise confirm what another site asks.
bool WebContentPage::may_answer_dialogs(StringView message_name)
{
    if (WebContentClient::renderers_may_synthesize_input_for_testing() || Application::the().is_driven_by_webdriver())
        return true;
    client().did_misbehave(message_name, "not driven by WebDriver or a test"sv);
    return false;
}

void WebContentPage::did_request_set_prompt_text(Utf16String message)
{
    if (!may_answer_dialogs("did_request_set_prompt_text"sv))
        return;
    if (view().on_request_set_prompt_text)
        view().on_request_set_prompt_text(message);
}

void WebContentPage::did_request_accept_dialog()
{
    if (!may_answer_dialogs("did_request_accept_dialog"sv))
        return;
    if (view().on_request_accept_dialog)
        view().on_request_accept_dialog();
}

void WebContentPage::did_request_dismiss_dialog()
{
    if (!may_answer_dialogs("did_request_dismiss_dialog"sv))
        return;
    if (view().on_request_dismiss_dialog)
        view().on_request_dismiss_dialog();
}

void WebContentPage::did_request_document_cookie_version_index(Web::HTML::EnvironmentId environment_id, i64 document_id, String domain)
{
    auto environment = hosted_environment(environment_id);
    if (!environment.has_value() || environment->origin().is_opaque() || domain != environment->origin().host().serialize().to_ascii_lowercase())
        return;

    if (displays_tab()) {
        if (auto document_index = view().ensure_document_cookie_version_index({}, domain); !document_index.is_error())
            async_set_document_cookie_version_index(document_id, document_index.value());
    }
}

void WebContentPage::clear_storage_for_testing(Web::StorageAPI::StorageEndpointType storage_endpoint, Web::HTML::EnvironmentId const& environment_id)
{
    auto canonical_key = canonical_storage_key(environment_id);
    auto* storage_jar = this->storage_jar(storage_endpoint);
    if (canonical_key.has_value() && storage_jar)
        storage_jar->clear_storage_key(storage_endpoint, *canonical_key);
}

Messages::WebContentClient::ConnectToStorageAreaResponse WebContentPage::connect_to_storage_area(Web::StorageAPI::StorageEndpointType storage_endpoint, Web::HTML::EnvironmentId environment_id)
{
    auto canonical_key = canonical_storage_key(environment_id);
    auto* storage_jar = this->storage_jar(storage_endpoint);
    if (!canonical_key.has_value() || !storage_jar)
        return { {}, {}, {}, 0 };

    auto connection = StorageAreaRegistry::the().connect(client(), *storage_jar, storage_endpoint, *canonical_key);
    if (!connection.has_value())
        return { {}, {}, {}, 0 };

    Vector<Utf16String> keys;
    Vector<Utf16String> values;
    keys.ensure_capacity(connection->items.size());
    values.ensure_capacity(connection->items.size());
    for (auto& item : connection->items) {
        keys.unchecked_append(move(item.key));
        values.unchecked_append(move(item.value));
    }
    return { connection->id, move(keys), move(values), connection->usage };
}

void WebContentPage::did_change_needs_beforeunload_check(bool needs_beforeunload_check)
{
    m_needs_beforeunload_check = needs_beforeunload_check;
}

void WebContentPage::did_change_had_user_edits(bool had_user_edits)
{
    m_had_user_edits = had_user_edits;
}

void WebContentPage::did_save_session_history_entry_state(Web::HTML::CrossProcessId navigable_id, Web::HTML::SessionHistoryEntryPersistedState persisted_state)
{
    if (!has_traversable())
        return;
    // NB: A page saves the state of the documents it hosts alone.
    auto navigable = hosted_navigable(navigable_id);
    if (!navigable.has_value() || !hosts_active_document_of(*navigable))
        return;
    traversable().save_session_history_entry_persisted_state({}, *navigable, persisted_state);
}

void WebContentPage::did_save_session_history_entry_states()
{
    if (!has_traversable())
        return;
    if (auto view = traversable().view(); view.has_value())
        view->did_save_session_history_entry_states({}, *this);
}

// https://html.spec.whatwg.org/multipage/interaction.html#transient-activation-duration
static constexpr auto transient_activation_duration = AK::Duration::from_seconds(5);

void WebContentPage::give_user_activation()
{
    m_last_user_activation = MonotonicTime::now();
}

void WebContentPage::notify_about_user_activation(Web::HTML::CrossProcessId document_id)
{
    give_user_activation();
    async_notify_about_user_activation(document_id);
}

// NB: The internals object of a test, and a WebDriver input command in the page it runs in, dispatch input as though
//     the user produced it.
static bool may_synthesize_input(WebContentPage const& page)
{
    if (WebContentClient::renderers_may_synthesize_input_for_testing())
        return true;
    auto view = page.traversable().view();
    return view.has_value() && view->is_running_webdriver_input_command_in(page);
}

bool WebContentPage::has_transient_user_activation() const
{
    // NB: Automation lets a renderer synthesize the input that gives it activation.
    if (may_synthesize_input(*this))
        return true;
    if (m_last_user_activation.has_value() && MonotonicTime::now() - *m_last_user_activation < transient_activation_duration)
        return true;
    auto view = traversable().view();
    return view.has_value() && view->is_delivering_user_activation_to(*this);
}

// NB: The UI process consumes its activation only where the renderer consumes the activation of its windows too, so
//     the two agree on what is left of it. As the renderer does, it consumes the activation every page of the tab has
//     from input they finished handling, along with that of the input the page is handling, which the renderer gave
//     the activation it consumes. A page whose activation comes only from input it has yet to finish handling consumes
//     that of the earliest such input. Input queued behind keeps its activation either way, as the renderer gives
//     activation anew for each press it handles.
bool WebContentPage::consume_transient_user_activation()
{
    if (!has_transient_user_activation())
        return false;

    auto has_activation_of_handled_input = m_last_user_activation.has_value() && MonotonicTime::now() - *m_last_user_activation < transient_activation_duration;
    auto& top_level_traversable = traversable().top_level_traversable();
    top_level_traversable.for_each_hosting_page([](WebContentPage& page) {
        page.m_last_user_activation.clear();
    });
    if (auto view = top_level_traversable.view(); view.has_value()) {
        if (has_activation_of_handled_input)
            view->consume_user_activation_of_input_handled_by({}, *this);
        else
            view->consume_user_activation_of_input_in_flight_to({}, *this);
    }
    return true;
}

void WebContentPage::did_consume_user_activation(Web::HTML::UserActivationConsumption consumption)
{
    auto& page_host = this->traversable();
    page_host.top_level_traversable().for_each_hosting_page([&](WebContentPage& page) {
        if (&page == this)
            return;
        page.async_consume_user_activation(consumption);
    });
}

// https://html.spec.whatwg.org/multipage/interaction.html#activation-notification
// NB: The renderer ran the steps for input in the document with the given ID, and notified the windows this page hosts.
//     The windows of the steps that other pages host are notified here.
void WebContentPage::did_notify_about_user_activation(Web::HTML::CrossProcessId document_id)
{
    // NB: The renderer runs the steps for input the view is delivering to it, and it sends this before it reports that
    //     it finished handling that input. So any other claim is a renderer handing out activation for input it never
    //     got, unless automation lets it synthesize input.
    if (!may_synthesize_input(*this)) {
        auto view = traversable().view();
        if (!view.has_value() || !view->is_delivering_user_activation_to(*this))
            return;
    }

    HashTable<Web::HTML::CrossProcessId> notified_document_ids;
    CanonicalNavigable const* navigable = nullptr;
    for_each_navigable_with_a_hosted_active_document([&](CanonicalNavigable const& hosted_navigable) {
        auto hosted_document_id = hosted_navigable.active_document().id();
        notified_document_ids.set(hosted_document_id);
        if (hosted_document_id == document_id)
            navigable = &hosted_navigable;
        return IterationDecision::Continue;
    });
    if (navigable)
        navigable->run_activation_notification_steps_for_active_document(notified_document_ids);
}

void WebContentPage::webdriver_user_prompt_handling_complete(u64 request_id, Web::WebDriver::Response response)
{
    if (displays_tab())
        view().did_complete_webdriver_user_prompt_handling({}, request_id, move(response));
}

void WebContentPage::webdriver_did_set_current_browsing_context(u64 command_id, Web::HTML::CrossProcessId navigable_id)
{
    view().did_set_webdriver_current_browsing_context({}, command_id, navigable_id);
}

void WebContentPage::webdriver_command_complete(u64 command_id, Web::WebDriver::Response response)
{
    view().did_complete_webdriver_content_command(*this, command_id, move(response));
}

void WebContentPage::webdriver_bidi_event(Web::HTML::CrossProcessId navigable_id, String name, JsonValue params)
{
    if (auto* webdriver_bidi = WebDriverBiDi::the())
        webdriver_bidi->did_receive_event(*this, navigable_id, name, move(params));
}

void WebContentPage::webdriver_bidi_navigation_event(Web::HTML::CrossProcessId navigable_id, String name, Optional<Utf16String> navigation_id, URL::URL url)
{
    if (auto* webdriver_bidi = WebDriverBiDi::the())
        webdriver_bidi->did_receive_navigation_event(*this, navigable_id, name, move(navigation_id), move(url));
}

void WebContentPage::did_update_resource_count(i32 count_waiting)
{
    if (displays_tab()) {
        if (view().on_resource_status_change)
            view().on_resource_status_change(count_waiting);
    }
}

// Only WebDriver's window commands and the internals object of a test ask for a change to the window.
static bool may_change_window(WebContentPage& page, StringView message)
{
    if (WebContentClient::renderers_may_synthesize_input_for_testing())
        return true;
    if (auto view = page.traversable().view(); view.has_value() && view->is_running_webdriver_window_command_in(page))
        return true;
    page.client().did_misbehave(message, "not driven by WebDriver or a test"sv);
    return false;
}

void WebContentPage::did_request_restore_window()
{
    if (!may_change_window(*this, "did_request_restore_window"sv))
        return;
    if (view().on_restore_window)
        view().on_restore_window();
}

void WebContentPage::did_request_reposition_window(Gfx::IntPoint position, u64 completion_id)
{
    if (!may_change_window(*this, "did_request_reposition_window"sv))
        return;
    if (view().on_reposition_window)
        view().on_reposition_window(position);
    async_did_complete_window_rect_request(completion_id);
}

void WebContentPage::did_request_resize_window(Gfx::IntSize size, u64 completion_id)
{
    if (!may_change_window(*this, "did_request_resize_window"sv))
        return;
    if (view().on_resize_window)
        view().on_resize_window(size);
    async_did_complete_window_rect_request(completion_id);
}

void WebContentPage::did_request_maximize_window(u64 completion_id)
{
    if (!may_change_window(*this, "did_request_maximize_window"sv))
        return;
    if (view().on_maximize_window)
        view().on_maximize_window();
    async_did_complete_window_rect_request(completion_id);
}

void WebContentPage::did_request_minimize_window()
{
    if (!may_change_window(*this, "did_request_minimize_window"sv))
        return;
    if (view().on_minimize_window)
        view().on_minimize_window();
}

void WebContentPage::did_request_fullscreen_window()
{
    // Element fullscreen needs and consumes the activation of the user's input, which the renderer checks. A
    // compromised renderer skips that check. The process of an isolated iframe asks for the window of its tab itself.
    // NB: WebDriver's Fullscreen Window command makes the document element fullscreen with no input from the user.
    auto tab_view = traversable().view();
    auto is_webdriver_window_command = tab_view.has_value() && tab_view->is_running_webdriver_window_command_in(*this);
    if (!is_webdriver_window_command && !consume_transient_user_activation()) {
        async_deny_fullscreen_window();
        return;
    }
    if (view().on_fullscreen_window)
        view().on_fullscreen_window();
}

void WebContentPage::did_request_exit_fullscreen()
{
    if (view().on_exit_fullscreen_window)
        view().on_exit_fullscreen_window();
}

void WebContentPage::did_exit_picture_in_picture()
{
    PictureInPictureManager::the().close_window(*this);
}

void WebContentPage::did_change_picture_in_picture_video_size(Gfx::IntSize video_size)
{
    PictureInPictureManager::the().video_size_did_change(*this, video_size);
}

void WebContentPage::did_change_picture_in_picture_player_controls_visibility(bool shown)
{
    view().did_change_picture_in_picture_player_controls_visibility({}, shown);
}

void WebContentPage::did_request_file(ByteString path, i32 request_id)
{
    // NB: The renderer's sandbox keeps it out of the local file system, so this is the only way it can read a file.
    //     Answer only a process that has hosted local file content, for a file under its roots. The UI process reads
    //     the file a navigation names itself, for the process creating the document.
    auto file = open_local_file_for_renderer(path, client().local_file_roots());
    if (file.is_error())
        async_handle_file_return(file.error().code(), {}, request_id);
    else
        async_handle_file_return(0, move(file.value().file), request_id);
}

// NB: For a file input, Element Send Keys selects the files listed in its text. The page running the command may read
//     those files and no others.
void WebContentPage::did_request_file_for_webdriver(u64 command_id, ByteString path, i32 request_id)
{
    auto view = traversable().view();
    if (!view.has_value() || !view->is_running_webdriver_command_to_select_file(*this, command_id, path)) {
        async_handle_file_return(EACCES, {}, request_id);
        return;
    }

    auto file = open_local_file_the_user_chose(path);
    if (file.is_error())
        async_handle_file_return(file.error().code(), {}, request_id);
    else
        async_handle_file_return(0, move(file.value().file), request_id);
}

void WebContentPage::did_request_color_picker(Color current_color)
{
    view().did_request_color_picker({}, *this, current_color);
}

void WebContentPage::did_request_date_picker(Utf16String input_type, Utf16String value, Utf16String minimum, Utf16String maximum)
{
    view().did_request_date_picker({}, *this, move(input_type), move(value), move(minimum), move(maximum));
}

static bool camera_grant_must_not_last(URL::Origin const& origin)
{
    auto url = URL::Parser::basic_parse(origin.serialize());
    if (!url.has_value())
        return false;
    return url_belongs_to_banking_sites(*url, known_banking_sites()) || url_matches_banking_site_patterns(*url, known_banking_site_patterns());
}

static Optional<Web::Permissions::PermissionName> permission_name_from(Utf16String const& name)
{
    if (name == "geolocation"_utf16)
        return Web::Permissions::PermissionName::Geolocation;
    if (name == "microphone"_utf16)
        return Web::Permissions::PermissionName::Microphone;
    if (name == "notifications"_utf16)
        return Web::Permissions::PermissionName::Notifications;
    if (name == "camera"_utf16)
        return Web::Permissions::PermissionName::Camera;
    return {};
}

// The policy-controlled feature that gates a permission, for the permissions that have one.
static Optional<Web::PermissionsPolicy::PolicyControlledFeature> policy_controlled_feature_for(Web::Permissions::PermissionName name)
{
    switch (name) {
    case Web::Permissions::PermissionName::Geolocation:
        return Web::PermissionsPolicy::PolicyControlledFeature::Geolocation;
    case Web::Permissions::PermissionName::Microphone:
        return Web::PermissionsPolicy::PolicyControlledFeature::Microphone;
    case Web::Permissions::PermissionName::Notifications:
        return {};
    case Web::Permissions::PermissionName::Camera:
        return Web::PermissionsPolicy::PolicyControlledFeature::Camera;
    case Web::Permissions::PermissionName::StorageAccess:
        return Web::PermissionsPolicy::PolicyControlledFeature::StorageAccess;
    }
    VERIFY_NOT_REACHED();
}

bool WebContentPage::hosts_a_document_allowed_to_use(Web::PermissionsPolicy::PolicyControlledFeature feature) const
{
    auto is_allowed = false;
    for_each_navigable_with_a_hosted_active_document([&](CanonicalNavigable const& navigable) {
        is_allowed = navigable.active_document().is_allowed_to_use(feature);
        return is_allowed ? IterationDecision::Break : IterationDecision::Continue;
    });
    return is_allowed;
}

// Unlike for_each_hosted_document(), this skips the documents populated for navigations, which are not active yet.
void WebContentPage::for_each_navigable_with_a_hosted_active_document(Function<IterationDecision(CanonicalNavigable const&)> const& callback) const
{
    traversable().for_each_in_inclusive_subtree([&](CanonicalNavigable const& navigable) {
        if (!hosts_active_document_of(navigable))
            return IterationDecision::Continue;
        return callback(navigable);
    });
}

// Notifications has no policy-controlled feature, so the frame check is ours: only a document whose origin is the
// top-level origin, the site the user sees in the location bar, gets to ask for it or to show one.
static bool permission_reaches_document(Web::Permissions::PermissionName name, CanonicalDocument const& document, URL::Origin const& top_level_origin)
{
    if (name != Web::Permissions::PermissionName::Notifications)
        return true;
    return document.origin().is_same_origin(top_level_origin);
}

bool WebContentPage::document_may_use(Web::HTML::CrossProcessId document_id, Web::Permissions::PermissionName name) const
{
    auto document = hosted_document_with_id(document_id);
    if (!document)
        return false;
    auto top_level_origin = document->top_level_origin();
    if (!top_level_origin.has_value())
        return false;
    if (auto feature = policy_controlled_feature_for(name); feature.has_value() && Web::PermissionsPolicy::check_permissions_policy(document->permissions_policy(), *feature, document->origin(), document->origin()) != Web::PermissionsPolicy::FeatureValue::Enabled)
        return false;
    if (!permission_reaches_document(name, *document, *top_level_origin))
        return false;
    auto& manager = *view().session().permission_manager;
    if (top_level_origin->is_opaque()) {
        // A file: page's grant lasts as long as the page, but the global default still binds it.
        if (manager.global_default(name) == Web::Permissions::EffectiveState::Denied)
            return false;
        return m_file_permission_grants.find_first_index_if([&](auto const& grant) { return grant.document_id == document_id && grant.name == name; }).has_value();
    }
    return manager.effective_state(name, *top_level_origin) == Web::Permissions::EffectiveState::Granted;
}

bool WebContentPage::hosts_a_local_file_document_that_may_use(Web::Permissions::PermissionName name) const
{
    return any_of(m_file_permission_grants, [&](auto const& grant) { return grant.name == name && document_may_use(grant.document_id, name); });
}

// Camera and screen capture. The renderer only says what it wants: the UI process checks the permission for the document
// itself, opens the device, and passes each frame on.
// A screen has no lasting permission: the user picks what to share each time, and only right after a click or a key
// press in the page, which the UI process checks itself.
bool WebContentPage::document_may_capture_video(Web::HTML::CrossProcessId document_id, u8 source) const
{
    if (source == to_underlying(VideoCaptureSource::Screen))
        return hosted_document_with_id(document_id) != nullptr;
    return document_may_use(document_id, Web::Permissions::PermissionName::Camera);
}

// A site sees a camera by an id of its own, so the system's name for the device (a path, say) never reaches it, and two
// sites can't tell they see the same camera.
static ByteString camera_id_for_site(ByteString const& device_id, Optional<URL::Origin> const& top_level_origin)
{
    StringBuilder basis;
    basis.append("dumango-camera\n"sv);
    if (top_level_origin.has_value())
        basis.append(top_level_origin->serialize());
    basis.append('\n');
    basis.append(device_id);
    auto digest = Crypto::Hash::digest(Crypto::Hash::HashKind::SHA256, basis.string_view().bytes());
    StringBuilder builder;
    for (size_t i = 0; i < 16; ++i)
        builder.appendff("{:02x}", digest.data[i]);
    return builder.to_byte_string();
}

void WebContentPage::did_request_video_capture_devices(u64 request_id, Web::HTML::CrossProcessId document_id)
{
    auto may_see_labels = document_may_use(document_id, Web::Permissions::PermissionName::Camera);
    auto document = hosted_document_with_id(document_id);
    auto top_level_origin = document ? document->top_level_origin() : Optional<URL::Origin> {};
    m_has_listed_cameras = true;
    Application::the().camera_provider().list_devices([page = NonnullRefPtr(*this), request_id, may_see_labels, top_level_origin = move(top_level_origin)](Vector<CameraDevice> devices) {
        if (!page->is_open())
            return;
        // The camera the user chose in the settings comes first, which makes it the one a site opens by default.
        put_preferred_camera_first(devices);
        // Until the site may film, it only learns how many cameras there are, not what they are.
        Vector<ByteString> ids;
        Vector<ByteString> labels;
        for (auto const& device : devices) {
            auto site_id = camera_id_for_site(device.id, top_level_origin);
            page->m_camera_ids_for_site.set(site_id, device.id);
            ids.append(may_see_labels ? site_id : ByteString {});
            labels.append(may_see_labels ? device.label : ByteString {});
        }
        page->async_video_capture_devices_response(request_id, move(ids), move(labels));
    });
}

void WebContentPage::did_request_video_capture_start(u64 capture_id, Web::HTML::CrossProcessId document_id, u8 source, ByteString device_id, u32 ideal_width, u32 ideal_height, u32 ideal_frame_rate)
{
    auto refuse = [&] {
        async_video_capture_started(capture_id, false, {}, {}, 0, 0);
    };
    if (source > to_underlying(VideoCaptureSource::Screen) || m_video_captures.contains(capture_id) || m_video_captures.size() >= 8) {
        refuse();
        return;
    }
    if (!document_may_capture_video(document_id, source)) {
        refuse();
        return;
    }
    if (source == to_underlying(VideoCaptureSource::Screen) && !consume_transient_user_activation()) {
        refuse();
        return;
    }

    VideoCaptureSettings settings;
    settings.source = static_cast<VideoCaptureSource>(source);
    // A camera the site names by an id it was not given is no camera at all, and the default one is opened instead.
    settings.device_id = m_camera_ids_for_site.get(device_id).value_or({});
    if (auto document = hosted_document_with_id(document_id); document) {
        if (auto origin = document->top_level_origin(); origin.has_value() && !origin->is_opaque())
            settings.site = origin->host().serialize().to_byte_string();
    }
    settings.ideal_width = clamp(ideal_width, 160u, 1920u);
    settings.ideal_height = clamp(ideal_height, 120u, 1080u);
    settings.ideal_frame_rate = clamp(ideal_frame_rate, 1u, 60u);

    CameraProvider::Callbacks callbacks;
    callbacks.on_started = [page = NonnullRefPtr(*this), capture_id](ErrorOr<VideoCaptureStarted> result) {
        if (!page->is_open() || !page->m_video_captures.contains(capture_id))
            return;
        if (result.is_error()) {
            page->m_video_captures.remove(capture_id);
            page->video_captures_changed();
            page->async_video_capture_started(capture_id, false, {}, {}, 0, 0);
            return;
        }
        auto started = result.release_value();
        auto document = page->m_video_captures.get(capture_id).map([&](auto const& capture) { return page->hosted_document_with_id(capture.document_id); }).value_or(nullptr);
        auto site_id = camera_id_for_site(started.device_id, document ? document->top_level_origin() : Optional<URL::Origin> {});
        page->m_camera_ids_for_site.set(site_id, started.device_id);
        page->async_video_capture_started(capture_id, true, site_id, started.label, started.width, started.height);
    };
    callbacks.on_frame = [page = NonnullRefPtr(*this), capture_id](VideoCaptureFrame frame) {
        if (!page->is_open() || !page->m_video_captures.contains(capture_id))
            return;
        page->async_video_capture_frame(capture_id, move(frame.pixels), frame.width, frame.height, frame.pitch);
    };
    callbacks.on_ended = [page = NonnullRefPtr(*this), capture_id] {
        if (!page->m_video_captures.remove(capture_id))
            return;
        page->video_captures_changed();
        if (page->is_open())
            page->async_video_capture_ended(capture_id);
    };

    // NB: The provider may answer at once, so the capture is known before it starts.
    m_video_captures.set(capture_id, { 0, document_id, source });
    video_captures_changed();
    auto provider_capture_id = Application::the().camera_provider().start_capture(move(settings), move(callbacks));
    if (auto it = m_video_captures.find(capture_id); it != m_video_captures.end())
        it->value.provider_capture_id = provider_capture_id;
}

void WebContentPage::camera_devices_changed()
{
    if (m_has_listed_cameras && is_open())
        async_video_capture_devices_changed();
}

void WebContentPage::did_request_video_capture_stop(u64 capture_id)
{
    auto capture = m_video_captures.take(capture_id);
    if (!capture.has_value())
        return;
    Application::the().camera_provider().stop_capture(capture->provider_capture_id);
    video_captures_changed();
}

void WebContentPage::stop_video_captures_without_permission()
{
    Vector<u64> revoked;
    for (auto const& [capture_id, capture] : m_video_captures) {
        if (!document_may_capture_video(capture.document_id, capture.source))
            revoked.append(capture_id);
    }
    for (auto capture_id : revoked) {
        auto capture = m_video_captures.take(capture_id);
        Application::the().camera_provider().stop_capture(capture->provider_capture_id);
        if (is_open())
            async_video_capture_ended(capture_id);
    }
    if (!revoked.is_empty())
        video_captures_changed();
}

void WebContentPage::stop_all_video_captures()
{
    if (m_video_captures.is_empty())
        return;
    for (auto const& [capture_id, capture] : exchange(m_video_captures, {}))
        Application::the().camera_provider().stop_capture(capture.provider_capture_id);
    video_captures_changed();
}

bool WebContentPage::is_filming() const
{
    return any_of(m_video_captures, [](auto const& entry) { return entry.value.source == to_underlying(VideoCaptureSource::Camera); });
}

bool WebContentPage::is_sharing_screen() const
{
    return any_of(m_video_captures, [](auto const& entry) { return entry.value.source == to_underlying(VideoCaptureSource::Screen); });
}

void WebContentPage::video_captures_changed()
{
    if (m_traversable) {
        if (auto view = m_traversable->view(); view.has_value())
            view->update_camera_capture({});
    }
}

void WebContentPage::did_request_geolocation_position(u64 request_id, Web::HTML::CrossProcessId document_id)
{
    // The UI process hands out a position only to a document it knows the user let have one.
    if (!document_may_use(document_id, Web::Permissions::PermissionName::Geolocation)) {
        async_geolocation_position_response(request_id, {}, to_underlying(Web::Geolocation::GeolocationPositionErrorCode::PermissionDenied));
        return;
    }
    if (view().on_request_geolocation_position)
        view().on_request_geolocation_position(*this, request_id, document_id);
}

bool WebContentPage::hosts_a_document_with_top_level_origin(URL::Origin const& origin) const
{
    auto hosts = false;
    for_each_navigable_with_a_hosted_active_document([&](CanonicalNavigable const& navigable) {
        auto top_level_origin = navigable.active_document().top_level_origin();
        hosts = top_level_origin.has_value() && top_level_origin->is_same_origin(origin);
        return hosts ? IterationDecision::Break : IterationDecision::Continue;
    });
    return hosts;
}

RefPtr<CanonicalDocument> WebContentPage::hosted_document_with_id(Web::HTML::CrossProcessId document_id) const
{
    RefPtr<CanonicalDocument> found;
    traversable().for_each_in_inclusive_subtree([&](CanonicalNavigable const& navigable) {
        auto document = navigable.document_with_id(document_id);
        if (!document || document->host() != this)
            return IterationDecision::Continue;
        found = move(document);
        return IterationDecision::Break;
    });
    return found;
}

// Autoplay set to "Fragen": a page whose media with sound could not start has the user asked once per site. The answer
// becomes the site's own autoplay setting, and allowing reloads the page so its media starts as the page meant to.
void WebContentPage::did_block_autoplay(Web::HTML::CrossProcessId document_id)
{
    // The banking window plays nothing by itself, and tests have no user to ask.
    if (Application::the().is_banking_profile() || Application::web_content_options().is_test_mode == IsTestMode::Yes)
        return;

    // The UI process names the site from what it knows of the document, never from what the renderer says of it.
    auto document = hosted_document_with_id(document_id);
    if (!document)
        return;
    auto origin = document->origin();
    if (origin.is_opaque())
        return;
    auto site = origin.serialize();

    auto const& autoplay = Application::settings().autoplay_settings();
    if (autoplay.policy != Web::HTML::AutoplayPolicy::Ask || autoplay.site_filters.contains(site))
        return;

    PermissionPromptRequest request {
        .name = Web::Permissions::PermissionName::Notifications,
        .top_level_origin = origin,
        .kind = PermissionPromptKind::Autoplay,
    };
    view().request_permission_prompt(request, [view = view().make_weak_ptr(), site = move(site)](Web::Permissions::PromptOutcome outcome) {
        switch (outcome) {
        case Web::Permissions::PromptOutcome::AllowAlways:
        case Web::Permissions::PromptOutcome::AllowOnce:
            Application::settings().add_autoplay_site_filter(site, Web::HTML::AutoplayPolicy::AllowAudioAndVideo);
            if (auto* strong_view = view.ptr())
                strong_view->reload();
            break;
        case Web::Permissions::PromptOutcome::Block:
            // NB: Media without sound still plays, as it did while the question was open.
            Application::settings().add_autoplay_site_filter(site, Web::HTML::AutoplayPolicy::BlockAudio);
            break;
        default:
            // Leaving the prompt decides nothing; the site's next page asks again.
            break;
        }
    });
}

// https://privacycg.github.io/storage-access/#determine-the-storage-access-policy
// NB: The cookie jar keeps the grants, keyed by the pair of sites, and the UI process decides from what it knows of the
//     requesting document, never from what the renderer says of it. A query only reports a grant; a request asks the
//     user when there is none, holding the page to the user activation the UI process delivered itself.
void WebContentPage::did_request_storage_access(u64 request_id, Web::HTML::CrossProcessId document_id, bool may_prompt)
{
    auto answer = [&](Web::Permissions::EffectiveState state) { async_permission_request_completed(request_id, state); };
    auto deny = [&] { answer(Web::Permissions::EffectiveState::Denied); };

    // The banking window keeps no cookies of an embedded site at all, so it has none to grant.
    if (Application::the().is_banking_profile()) {
        deny();
        return;
    }

    auto document = hosted_document_with_id(document_id);
    if (!document || document->is_top_level()) {
        deny();
        return;
    }
    auto top_level_origin = document->top_level_origin();
    auto const& origin = document->origin();
    if (!top_level_origin.has_value() || top_level_origin->is_opaque() || origin.is_opaque()) {
        deny();
        return;
    }

    auto is_trustworthy = [](URL::Origin const& candidate) {
        return Web::SecureContexts::is_origin_potentially_trustworthy(candidate) == Web::SecureContexts::Trustworthiness::PotentiallyTrustworthy;
    };
    if (!is_trustworthy(*top_level_origin) || !is_trustworthy(origin) || !document->is_allowed_to_use(Web::PermissionsPolicy::PolicyControlledFeature::StorageAccess)) {
        deny();
        return;
    }

    auto top_level_site = URL::Site::serialize_for_partitioning(*top_level_origin);
    auto embedded_site = URL::Site::serialize_for_partitioning(origin);
    if (!top_level_site.has_value() || !embedded_site.has_value()) {
        deny();
        return;
    }
    // A document of the top-level site needs no grant; one nested in a frame of another site gets none, as its cookies
    // then are the top-level site's partition anyway.
    if (*top_level_site == *embedded_site) {
        answer(Web::Permissions::EffectiveState::Granted);
        return;
    }

    auto& cookie_jar = *view().session().cookie_jar;
    auto top_level_site_string = top_level_site->to_utf8();
    auto embedded_site_string = embedded_site->to_utf8();
    if (cookie_jar.has_storage_access(top_level_site_string, embedded_site_string)) {
        answer(Web::Permissions::EffectiveState::Granted);
        return;
    }
    if (!may_prompt) {
        answer(Web::Permissions::EffectiveState::Prompt);
        return;
    }

    // A site the user turned away in this tab is not asked about again there.
    if (m_storage_access_denials.contains_slow(Array { top_level_site_string, embedded_site_string })) {
        deny();
        return;
    }
    if (!consume_transient_user_activation()) {
        deny();
        return;
    }

    PermissionPromptRequest request {
        .name = Web::Permissions::PermissionName::StorageAccess,
        .top_level_origin = *top_level_origin,
        .embedded_origin = origin,
    };
    view().request_permission_prompt(move(request), [page = NonnullRefPtr(*this), request_id, document_id, top_level_site = move(top_level_site_string), embedded_site = move(embedded_site_string)](Web::Permissions::PromptOutcome outcome) {
        if (!page->is_open())
            return;

        auto state = Web::Permissions::EffectiveState::Prompt;
        auto& cookie_jar = *page->view().session().cookie_jar;
        switch (outcome) {
        case Web::Permissions::PromptOutcome::AllowAlways:
        case Web::Permissions::PromptOutcome::AllowOnce: {
            // A private window's grants end with it, as its cookies do; "allow once" ends with the browsing session.
            auto lasts = outcome == Web::Permissions::PromptOutcome::AllowAlways && page->view().session().is_private() == IsPrivate::No
                ? CookieJar::StorageAccessGrantLasts::Yes
                : CookieJar::StorageAccessGrantLasts::No;
            cookie_jar.grant_storage_access(top_level_site, embedded_site, lasts);
            state = Web::Permissions::EffectiveState::Granted;
            break;
        }
        case Web::Permissions::PromptOutcome::Block:
            page->m_storage_access_denials.append({ top_level_site, embedded_site });
            state = Web::Permissions::EffectiveState::Denied;
            break;
        default:
            break;
        }

        if (!page->hosted_document_with_id(document_id))
            return;
        page->async_permission_request_completed(request_id, state);
    });
}

void WebContentPage::did_request_permission(u64 request_id, Web::HTML::CrossProcessId document_id, Utf16String name)
{
    if (name == u"storage-access"sv || name == u"storage-access-query"sv) {
        did_request_storage_access(request_id, document_id, name == u"storage-access"sv);
        return;
    }

    auto permission_name = permission_name_from(name);
    if (!permission_name.has_value()) {
        client().did_misbehave("did_request_permission"sv, "unknown permission name"sv);
        return;
    }

    auto deny = [&] { async_permission_request_completed(request_id, Web::Permissions::EffectiveState::Denied); };

    // The banking window gives no site the camera, the microphone, the location or notifications, and does not ask.
    if (Application::the().is_banking_profile()) {
        deny();
        return;
    }

    view().did_request_permission({}, *permission_name);

    // The UI process decides from what it knows of the requesting document, never from what the renderer says of it.
    auto document = hosted_document_with_id(document_id);
    if (!document) {
        deny();
        return;
    }
    auto top_level_origin = document->top_level_origin();
    if (!top_level_origin.has_value()) {
        deny();
        return;
    }

    if (auto feature = policy_controlled_feature_for(*permission_name); feature.has_value()) {
        auto policy = Web::PermissionsPolicy::check_permissions_policy(document->permissions_policy(), *feature, document->origin(), document->origin());
        if (policy != Web::PermissionsPolicy::FeatureValue::Enabled) {
            deny();
            return;
        }
    }
    if (!permission_reaches_document(*permission_name, *document, *top_level_origin)) {
        deny();
        return;
    }

    // A file: page has an opaque origin, and it's the only one that gets to ask. Its answer lasts as long as the page.
    auto is_file = top_level_origin->is_opaque() && view().url().scheme() == "file"sv;
    if (!is_file) {
        auto is_trustworthy = [](URL::Origin const& origin) {
            return Web::SecureContexts::is_origin_potentially_trustworthy(origin) == Web::SecureContexts::Trustworthiness::PotentiallyTrustworthy;
        };
        if (!is_trustworthy(*top_level_origin) || !is_trustworthy(document->origin())) {
            deny();
            return;
        }
    }

    auto& manager = *view().session().permission_manager;
    if (!is_file) {
        if (auto state = manager.effective_state(*permission_name, *top_level_origin); state != Web::Permissions::EffectiveState::Prompt) {
            async_permission_request_completed(request_id, state);
            return;
        }
    } else if (manager.global_default(*permission_name) == Web::Permissions::EffectiveState::Denied) {
        // The global default binds a file: page too; its own grant only matters while sites may ask.
        deny();
        return;
    }

    // A page asks for notifications only from a gesture, and the UI process holds it to the activation it delivered
    // itself, consuming it as the renderer does: a renderer that skipped its own check gets no prompt.
    if (*permission_name == Web::Permissions::PermissionName::Notifications && !consume_transient_user_activation()) {
        deny();
        return;
    }

    // Allowing the site the microphone the system keeps from the browser would get it nothing, so the user is told why
    // instead of being asked. Nothing is decided for the site, which may ask again once the system relents.
    if (*permission_name == Web::Permissions::PermissionName::Microphone && view().microphone_authorization() == MicrophoneAuthorization::Denied) {
        view().show_microphone_denied_notice();
        async_permission_request_completed(request_id, Web::Permissions::EffectiveState::Prompt);
        return;
    }

    auto generation_when_asked = manager.decision_generation(*permission_name, *top_level_origin);
    // When the system hasn't yet let the browser use the feature either, the prompt says the system will ask next.
    auto show_os_hint = [&] {
        switch (*permission_name) {
        case Web::Permissions::PermissionName::Geolocation:
            return Application::the().geolocation_authorization() == Core::GeolocationAuthorization::NotDetermined;
        case Web::Permissions::PermissionName::Notifications:
            return NotificationManager::the().backend().os_authorization_is_undetermined();
        case Web::Permissions::PermissionName::Microphone:
            return view().microphone_authorization() == MicrophoneAuthorization::NotDetermined;
        case Web::Permissions::PermissionName::Camera:
        case Web::Permissions::PermissionName::StorageAccess:
            return false;
        }
        VERIFY_NOT_REACHED();
    }();
    PermissionPromptRequest request { *permission_name, *top_level_origin, is_file, show_os_hint };

    view().request_permission_prompt(move(request), [page = NonnullRefPtr(*this), request_id, document_id, permission_name = *permission_name, top_level_origin = *top_level_origin, is_file, generation_when_asked](Web::Permissions::PromptOutcome outcome) {
        if (!page->is_open())
            return;

        auto state = Web::Permissions::EffectiveState::Prompt;
        if (is_file) {
            if (outcome == Web::Permissions::PromptOutcome::AllowAlways || outcome == Web::Permissions::PromptOutcome::AllowOnce)
                state = Web::Permissions::EffectiveState::Granted;
            else if (outcome == Web::Permissions::PromptOutcome::Block)
                state = Web::Permissions::EffectiveState::Denied;
            if (state == Web::Permissions::EffectiveState::Granted)
                page->m_file_permission_grants.append({ document_id, permission_name });
            if (state == Web::Permissions::EffectiveState::Granted && permission_name == Web::Permissions::PermissionName::Microphone) {
                if (auto result = page->client().grant_audio_capture_to_file(page->view().url()); result.is_error())
                    warnln("Unable to grant audio capture: {}", result.error());
            }
        } else {
            auto& manager = *page->view().session().permission_manager;

            // The answer counts only if nothing was decided for the site while the prompt was up: A decision made
            // elsewhere (in the site-info panel, e.g.) wins, and a document that's gone takes its prompt with it. And
            // requests that shared one prompt record its answer once, as the first of them records it.
            auto still_relevant = page->hosted_document_with_id(document_id) && manager.decision_generation(permission_name, top_level_origin) == generation_when_asked;

            // The camera of a private window or of a bank's site is never allowed for good: the site asks again on its
            // next visit, so a camera that once was right to share does not stay open to the site.
            if (permission_name == Web::Permissions::PermissionName::Camera && outcome == Web::Permissions::PromptOutcome::AllowAlways
                && (page->view().session().is_private() == IsPrivate::Yes || camera_grant_must_not_last(top_level_origin)))
                outcome = Web::Permissions::PromptOutcome::AllowOnce;

            if (still_relevant)
                manager.record_prompt_outcome(permission_name, top_level_origin, outcome);
            state = manager.effective_state(permission_name, top_level_origin);
        }

        // The AudioServer hears of the permission before the page does, so the page's first request finds it in place.
        auto is_microphone = permission_name == Web::Permissions::PermissionName::Microphone;
        if (is_microphone)
            page->client().update_audio_capture_permission();

        if (!is_microphone || state != Web::Permissions::EffectiveState::Granted) {
            page->async_permission_request_completed(request_id, state);
            return;
        }

        // The system may only now ask the user for the microphone. If it keeps it from the browser, the site keeps the
        // user's answer for when it relents, but this request gets nothing.
        page->view().ensure_microphone_authorization([page, request_id, document_id](bool authorized) {
            if (!page->is_open())
                return;
            // The user may have taken the permission away while the system asked.
            auto granted = authorized && page->document_may_use(document_id, Web::Permissions::PermissionName::Microphone);
            page->async_permission_request_completed(request_id, granted ? Web::Permissions::EffectiveState::Granted : Web::Permissions::EffectiveState::Prompt);
        });
    });
}

Web::Permissions::PermissionSnapshot WebContentPage::set_permission_for_testing(Web::HTML::CrossProcessId document_id, String const& name, String const& state)
{
    auto& manager = *view().session().permission_manager;
    auto permission_name = Web::Permissions::permission_name_from_string(name);
    auto document = hosted_document_with_id(document_id);
    auto top_level_origin = document ? document->top_level_origin() : Optional<URL::Origin> {};

    if (permission_name.has_value() && top_level_origin.has_value()) {
        if (state == "granted"sv)
            manager.set_decision(*permission_name, *top_level_origin, PermissionDecision::Allow);
        else if (state == "denied"sv)
            manager.set_decision(*permission_name, *top_level_origin, PermissionDecision::Block);
        else if (state == "prompt"sv)
            manager.set_decision(*permission_name, *top_level_origin, {});
        if (*permission_name == Web::Permissions::PermissionName::Microphone)
            client().update_audio_capture_permission();
        client().add_permission_origin(*top_level_origin);
    }
    return manager.snapshot_for(client().permission_origins());
}

void WebContentPage::set_next_permission_prompt_outcome_for_testing(String const& name, String const& outcome, bool held)
{
    auto permission_name = Web::Permissions::permission_name_from_string(name);
    if (!permission_name.has_value())
        return;

    Optional<Web::Permissions::PromptOutcome> prompt_outcome;
    if (outcome == "allow"sv)
        prompt_outcome = Web::Permissions::PromptOutcome::AllowAlways;
    else if (outcome == "allow-once"sv)
        prompt_outcome = Web::Permissions::PromptOutcome::AllowOnce;
    else if (outcome == "block"sv)
        prompt_outcome = Web::Permissions::PromptOutcome::Block;
    else if (outcome == "dismiss"sv)
        prompt_outcome = Web::Permissions::PromptOutcome::Dismissed;
    else if (outcome == "ignore"sv)
        prompt_outcome = Web::Permissions::PromptOutcome::Ignored;
    if (prompt_outcome.has_value())
        view().set_next_permission_prompt_outcome_for_testing(*permission_name, *prompt_outcome, held);
}

static Optional<MicrophoneAuthorization> microphone_authorization_from_string(StringView string)
{
    if (string == "not-determined"sv)
        return MicrophoneAuthorization::NotDetermined;
    if (string == "authorized"sv)
        return MicrophoneAuthorization::Authorized;
    if (string == "denied"sv)
        return MicrophoneAuthorization::Denied;
    return {};
}

void WebContentPage::set_system_microphone_authorization_for_testing(String const& authorization, String const& answer, bool held)
{
    auto current = microphone_authorization_from_string(authorization);
    auto answered = microphone_authorization_from_string(answer);
    if (current.has_value() && answered.has_value())
        view().set_microphone_authorization_for_testing(*current, *answered, held);
}

void WebContentPage::release_system_microphone_answer_for_testing()
{
    view().release_system_microphone_answer_for_testing();
}

String WebContentPage::microphone_state_for_testing() const
{
    JsonObject state;
    state.set("noticesShown"sv, view().microphone_denied_notices_shown_for_testing());
    state.set("systemRequests"sv, view().system_microphone_requests_for_testing());
    state.set("captureDecisions"sv, client().audio_capture_decision_count());
    state.set("captureRefusals"sv, client().audio_capture_refusal_count());
    state.set("dismissals"sv, view().session().permission_manager->dismissals_for_testing(Web::Permissions::PermissionName::Microphone, view().permission_origin()));
    return state.serialized();
}

void WebContentPage::release_held_permission_prompt_for_testing(u32 waiters)
{
    view().release_held_permission_prompt_for_testing(waiters);
}

Web::Permissions::PermissionSnapshot WebContentPage::advance_permission_clock_for_testing(u64 milliseconds)
{
    auto& manager = *view().session().permission_manager;
    manager.age_origin_for_testing(view().url().origin(), AK::Duration::from_milliseconds(static_cast<i64>(milliseconds)));
    return manager.snapshot_for(client().permission_origins());
}

void WebContentPage::did_request_show_notification(u64 notification_id, Web::HTML::CrossProcessId document_id, Web::NotificationsAPI::NotificationData data, Optional<Gfx::ShareableBitmap> icon)
{
    // The UI process shows a notification only for a document it knows the user let notify, read from its own store
    // as the notification arrives: A decision made while the page was still fetching the icon counts, and a renderer
    // that skipped its own check gets nothing.
    auto document = hosted_document_with_id(document_id);
    if (!document || !document_may_use(document_id, Web::Permissions::PermissionName::Notifications)) {
        async_notification_show_failed(notification_id);
        return;
    }

    RefPtr<Gfx::Bitmap const> icon_bitmap;
    if (icon.has_value() && icon->is_valid())
        icon_bitmap = icon->bitmap();
    NotificationManager::the().show(*this, notification_id, *document->top_level_origin(), move(data), move(icon_bitmap));
}

void WebContentPage::did_request_extension_call(u64 request_id, Web::HTML::CrossProcessId navigable_id, String extension_id, String method, String payload)
{
    auto answer = [page = NonnullRefPtr { *this }, request_id](Optional<String> result, String error) {
        page->async_extension_call_result(request_id, move(result), move(error));
    };
    // NB: A process speaks for an extension only from a page of the extension itself, or from a frame the extension's
    //     content scripts run in; one that asks for another extension's data is misbehaving. Private windows run none.
    auto navigable = hosted_navigable(navigable_id);
    if (client().is_private() == IsPrivate::Yes || Application::the().is_banking_profile() || !navigable.has_value()) {
        answer({}, "Die Erweiterung läuft auf dieser Seite nicht"_string);
        return;
    }
    auto& store = Application::extension_store();
    auto& host = Application::extension_host();
    auto const& url = navigable->active_document_url();
    auto extension = store.find(extension_id);
    bool is_extension_page = extension.has_value() && extension->enabled && ExtensionStore::id_of(url) == extension_id;
    if (!is_extension_page && !store.runs_content_scripts_on(extension_id, url) && !host.injected_scripts_into(extension_id, *this)) {
        answer({}, "Die Erweiterung läuft auf dieser Seite nicht"_string);
        return;
    }
    auto argument = JsonValue::from_string(payload);
    if (argument.is_error() || payload.bytes().size() > 64 * MiB) {
        answer({}, "Ungültige Daten"_string);
        return;
    }
    ExtensionHost::Caller caller {
        .page = *this,
        .navigable_id = navigable_id,
        .document_url = url,
        .is_extension_page = is_extension_page,
        .is_top_level = navigable->is_top_level_traversable(),
        .tab_id = has_traversable() ? host.tab_id_for(traversable().view()) : Optional<u64> {},
    };
    host.handle_call(extension_id, caller, method, argument.value(), move(answer));
}

void WebContentPage::did_dispatch_extension_event(u64 dispatch_id, u32 receivers)
{
    Application::extension_host().did_dispatch_event(*this, dispatch_id, receivers);
}

void WebContentPage::did_run_extension_scripts(u64 dispatch_id, Vector<Web::HTML::CrossProcessId> navigable_ids, Vector<Optional<String>> results)
{
    Application::extension_host().did_run_scripts(*this, dispatch_id, navigable_ids, results);
}

void WebContentPage::did_request_open_window_from_service_worker(URL::URL url)
{
    // https://w3c.github.io/ServiceWorker/#clients-openwindow: only a click the user just made on a notification of this
    // page lets its service worker open a window, and only one of the web.
    if (!NotificationManager::the().was_clicked_recently(*this) || !url.scheme().is_one_of("http"sv, "https"sv))
        return;
    Application::the().open_url_in_new_tab(url, Web::HTML::ActivateTab::Yes);
}

void WebContentPage::did_request_focus_from_service_worker()
{
    // https://w3c.github.io/ServiceWorker/#client-focus: only a click the user just made on a notification lets a
    // service worker bring a window of its origin to the front.
    if (!has_traversable() || !NotificationManager::the().was_clicked_recently_for_origin(traversable().active_document().origin()))
        return;
    Application::the().focus_page_from_notification(*this);
}

void WebContentPage::did_request_notification_click_fallback()
{
    if (!NotificationManager::the().was_clicked_recently(*this))
        return;
    // NB: A hidden host has nothing to show, so the website opens; any other page comes into focus.
    if (Application::the().is_push_host_page(*this)) {
        if (auto origin_url = URL::Parser::basic_parse(traversable().active_document().origin().serialize()); origin_url.has_value())
            Application::the().open_url_in_new_tab(*origin_url, Web::HTML::ActivateTab::Yes);
        return;
    }
    Application::the().focus_page_from_notification(*this);
}

void WebContentPage::did_request_push_message_for_testing(URL::URL scope, Optional<ByteBuffer> data)
{
    // NB: Only a browser that exposes the internals object to its pages takes this, as the push service would.
    if (Application::web_content_options().expose_internals_object != ExposeInternalsObject::Yes)
        return;
    if (!Application::deliver_push_message(scope, data))
        Application::the().deliver_push_message_through_host(scope, move(data));
}

// NB: As Web::Page::PushSubscriptionAction numbers them.
enum class PushSubscriptionAction : u8 {
    Get,
    Subscribe,
    Unsubscribe,
};

void WebContentPage::did_request_push_subscription(u64 request_id, Web::HTML::CrossProcessId document_id, u8 action, URL::URL scope, ByteBuffer application_server_key)
{
    auto answer = [page = NonnullRefPtr { *this }, request_id](String error, Optional<PushSubscriptionRecord> record = {}) {
        if (!record.has_value()) {
            page->async_push_subscription_result(request_id, move(error), {}, {}, {}, {});
            return;
        }
        page->async_push_subscription_result(request_id, {}, record->endpoint, record->keys.public_key, record->keys.auth_secret, record->application_server_key);
    };

    // The UI process answers only for a document it hosts, about the scope of its own origin: A renderer cannot read or
    // change another site's subscription.
    auto document = hosted_document_with_id(document_id);
    if (!document || action > to_underlying(PushSubscriptionAction::Unsubscribe) || !scope.origin().is_same_origin(document->origin())) {
        client().did_misbehave("did_request_push_subscription"sv, "push subscription request about a foreign scope"sv);
        answer("AbortError"_string);
        return;
    }
    // NB: As in other browsers, a private window has no push subscriptions: one would outlive the private session, and
    //     the subscriptions of the profile are none of the private page's business.
    if (view().is_private() == IsPrivate::Yes) {
        if (static_cast<PushSubscriptionAction>(action) == PushSubscriptionAction::Subscribe)
            answer("NotAllowedError"_string);
        else
            answer({});
        return;
    }
    auto& service = Application::push_service();
    switch (static_cast<PushSubscriptionAction>(action)) {
    case PushSubscriptionAction::Get:
        if (auto record = service.subscription_for(scope); record.has_value())
            answer({}, PushSubscriptionRecord { *record });
        else
            answer({});
        return;
    case PushSubscriptionAction::Unsubscribe:
        service.unsubscribe(scope);
        answer({});
        return;
    case PushSubscriptionAction::Subscribe:
        // https://w3c.github.io/push-api/#dom-pushmanager-subscribe: the user must have let the site notify.
        if (!document_may_use(document_id, Web::Permissions::PermissionName::Notifications)) {
            answer("NotAllowedError"_string);
            return;
        }
        // NB: With push messages off, the user is asked whether to switch them on; a site that may not use them is
        //     told it is not allowed to, as for a denied permission, rather than that the push service failed.
        ask_to_enable_push_messages(view(), document->origin(), [scope = move(scope), application_server_key = move(application_server_key), answer = move(answer)](bool enabled) mutable {
            if (!enabled || !Application::settings().background_networking_enabled()) {
                answer("NotAllowedError"_string);
                return;
            }
            Application::push_service().subscribe(scope, move(application_server_key), [answer = move(answer)](ErrorOr<PushSubscriptionRecord> record) {
                if (record.is_error()) {
                    answer("AbortError"_string);
                    return;
                }
                answer({}, record.release_value());
            });
        });
        return;
    }
}

void WebContentPage::did_request_close_notification(u64 notification_id)
{
    NotificationManager::the().close(*this, notification_id);
}

void WebContentPage::did_abandon_notification(u64 notification_id)
{
    NotificationManager::the().abandon(*this, notification_id);
}

void WebContentPage::did_handle_notification_click(u64 notification_id, bool into_focus)
{
    NotificationManager::the().click_handled(*this, notification_id, into_focus);
}

void WebContentPage::did_request_click_notification_for_testing(u64 notification_id)
{
    auto* recording_backend = NotificationManager::the().backend().as_recording_backend();
    if (!recording_backend)
        return;
    if (auto id = NotificationManager::the().id_for(*this, notification_id); id.has_value())
        recording_backend->click(*id);
}

void WebContentPage::did_request_click_notification_by_id_for_testing(u64 browser_notification_id)
{
    if (auto* recording_backend = NotificationManager::the().backend().as_recording_backend())
        recording_backend->click(browser_notification_id);
}

void WebContentPage::did_request_dismiss_notification_for_testing(u64 notification_id)
{
    auto* recording_backend = NotificationManager::the().backend().as_recording_backend();
    if (!recording_backend)
        return;
    if (auto id = NotificationManager::the().id_for(*this, notification_id); id.has_value())
        recording_backend->dismiss(*id);
}

void WebContentPage::did_request_hold_next_notification_show_for_testing()
{
    if (auto* recording_backend = NotificationManager::the().backend().as_recording_backend())
        recording_backend->hold_next_show_of(id());
}

void WebContentPage::did_request_fail_held_notification_show_for_testing()
{
    if (auto* recording_backend = NotificationManager::the().backend().as_recording_backend())
        recording_backend->fail_held_shows_of(id());
}

void WebContentPage::did_cancel_geolocation_position_request(u64 request_id)
{
    if (view().on_cancel_geolocation_position_request)
        view().on_cancel_geolocation_position_request(*this, request_id);
}

void WebContentPage::did_start_geolocation_position_watch(u64 request_id, Web::HTML::CrossProcessId document_id)
{
    if (!document_may_use(document_id, Web::Permissions::PermissionName::Geolocation)) {
        async_geolocation_position_response(request_id, {}, to_underlying(Web::Geolocation::GeolocationPositionErrorCode::PermissionDenied));
        return;
    }
    if (view().on_start_geolocation_position_watch)
        view().on_start_geolocation_position_watch(*this, request_id, document_id);
}

void WebContentPage::did_stop_geolocation_position_watch(u64 request_id)
{
    if (view().on_stop_geolocation_position_watch)
        view().on_stop_geolocation_position_watch(*this, request_id);
}

void WebContentPage::did_request_file_picker(Web::HTML::FileFilter accepted_file_types, Web::HTML::AllowMultipleFiles allow_multiple_files)
{
    view().did_request_file_picker({}, *this, accepted_file_types, allow_multiple_files);
}

void WebContentPage::did_finish_handling_input_event(u64 event_id, Web::EventResult event_result)
{
    relay_finished_input_event(*this, event_id, event_result);
}

void WebContentPage::relay_finished_input_event(WebContentPage const& reporting_page, u64 event_id, Web::EventResult event_result)
{
    if (displays_tab()) {
        view().did_finish_handling_input_event({}, reporting_page, event_id, event_result);
        return;
    }

    // The view displaying the tab handed the event down; it hears the result.
    if (auto display_page = traversable().display_page(); display_page) {
        if (display_page->is_open() && display_page.ptr() != this)
            display_page->relay_finished_input_event(reporting_page, event_id, event_result);
    }
}

void WebContentPage::did_update_input_method_state(Optional<Web::DevicePixelRect> caret_rect, bool is_enabled, i32 cursor_position, i32 anchor_position, Utf16String text_before_cursor, Utf16String text_after_cursor)
{

    // The page hosting the tab's focused navigable describes its text input, in the viewport of its local root.
    auto& traversable = view().traversable();
    auto host = traversable.focused_navigable_host();
    if (host != *this)
        return;
    if (caret_rect.has_value())
        caret_rect->translate_by(traversable.focused_navigable_host_offset());
    view().set_input_method_state({}, { is_enabled, cursor_position, anchor_position, move(text_before_cursor), move(text_after_cursor), caret_rect });
}

void WebContentPage::did_change_theme_color(Gfx::Color color)
{
    if (displays_tab()) {
        if (view().on_theme_color_change)
            view().on_theme_color_change(color);
    }
}

void WebContentPage::did_change_background_color(Gfx::Color color)
{
    if (displays_tab())
        view().did_change_background_color({}, color);
}

// NB: The system clipboard belongs to the user, so a page reaches it only right after the user's own input to it, as
//     with a copy or paste shortcut, a click on a page control, or the browser's Paste command.
void WebContentPage::did_insert_clipboard_item(Web::Clipboard::SystemClipboardItem item, String, Optional<Web::HTML::CrossProcessId> writing_document_id)
{
    if (!has_transient_user_activation())
        return;

    // A page writes only text, HTML and PNG data. Any other format can carry more, like a list of file URLs that the
    // next paste opens for the page. The internals object stands in for other applications, so tests write any format.
    if (!WebContentClient::renderers_may_synthesize_input_for_testing()) {
        item.system_clipboard_representations.remove_all_matching([](Web::Clipboard::SystemClipboardRepresentation const& representation) {
            return !representation.data.has<ByteString>() || !representation.name.is_one_of("text/plain"sv, "text/html"sv, "image/png"sv);
        });
        if (item.system_clipboard_representations.is_empty())
            return;
    }

    if (writing_document_id.has_value()) {
        if (auto document = hosted_document_with_id(*writing_document_id))
            view().did_insert_clipboard_item_written_by(document->origin(), item);
    }
    view().insert_clipboard_item(move(item));
}

void WebContentPage::set_audibility(Audio::Audibility audibility)
{
    if (m_audibility == audibility)
        return;
    m_audibility = audibility;
    update_system_sleep_inhibitor();
    if (m_traversable) {
        if (auto view = m_traversable->view(); view.has_value())
            view->update_audibility({});
    }
}

// The AudioServer judges audibility from what the page actually plays, so the page's own process has no say in it.
void WebContentPage::update_system_sleep_inhibitor()
{
    if (m_audibility == Audio::Audibility::Inaudible || Application::browser_options().headless_mode.has_value()) {
        m_system_sleep_inhibitor = nullptr;
        return;
    }
    if (m_system_sleep_inhibitor)
        return;

    // The reason names the tab's site rather than the page's, which may be an isolated iframe.
    ByteString reason = "Ton wird abgespielt"sv;
    if (m_traversable) {
        if (auto view = m_traversable->view(); view.has_value())
            reason = sleep_inhibition_reason("Ton wird abgespielt"sv, view->url(), view->is_private());
    }
    m_system_sleep_inhibitor = SharedSystemSleepInhibitor::for_reason(reason);
}

void WebContentPage::set_capturing_audio(bool capturing)
{
    if (m_capturing_audio == capturing)
        return;
    m_capturing_audio = capturing;
    if (m_traversable) {
        if (auto view = m_traversable->view(); view.has_value())
            view->update_microphone_capture({});
    }
}

void WebContentPage::did_change_media_session_state(Optional<Web::MediaSession::MediaSessionState> state)
{
    if (!m_is_open || !m_traversable)
        return;
    auto view = m_traversable->view();
    if (!view.has_value())
        return;
    Application::the().media_session_coordinator().update({ view->view_id(), m_id, view->is_private() == IsPrivate::Yes }, move(state), view->title().to_utf8());
}

void WebContentPage::did_change_screen_wake_lock_state(Web::ScreenWakeLockState wake_lock_state)
{
    if (displays_tab())
        view().did_change_screen_wake_lock_state({}, wake_lock_state);
}

void WebContentPage::did_start_using_gamepads()
{
    GamepadManager::the().page_did_start_using_gamepads(*this);
}

void WebContentPage::did_update_session_history_entry_navigation_api_state(Web::HTML::CrossProcessId navigable_id, Web::HTML::SessionHistoryEntryIdentity entry_identity, Web::HTML::StorageSerializationRecord navigation_api_state)
{
    auto navigable = hosted_navigable(navigable_id);
    if (!navigable.has_value())
        return;
    navigable->top_level_traversable().update_session_history_entry_navigation_api_state(*navigable, entry_identity, move(navigation_api_state));
}

void WebContentPage::did_update_session_history_entry_document_state_navigable_target_name(Web::HTML::CrossProcessId navigable_id, Web::HTML::SessionHistoryEntryIdentity entry_identity, Utf16String navigable_target_name)
{
    auto navigable = hosted_navigable(navigable_id);
    if (!navigable.has_value())
        return;
    navigable->top_level_traversable().update_session_history_entry_document_state_navigable_target_name(*navigable, entry_identity, move(navigable_target_name));
}

void WebContentPage::did_set_session_history_entry_document_state_reload_pending(Web::HTML::CrossProcessId navigable_id, Utf16String navigation_api_key, bool reload_pending)
{
    auto navigable = hosted_navigable(navigable_id);
    if (!navigable.has_value())
        return;
    navigable->top_level_traversable().set_session_history_entry_document_state_reload_pending(*navigable, navigation_api_key, reload_pending);
}

void WebContentPage::did_change_focused_navigable(Web::HTML::CrossProcessId navigable_id)
{
    // A page moves focus to a navigable it hosts.
    auto navigable = hosted_navigable(navigable_id);
    if (!navigable.has_value())
        return;
    navigable->top_level_traversable().set_focused_navigable(*navigable, *this);
}

void WebContentPage::did_request_key_event_for_testing(Web::KeyEvent event)
{
    // NB: The event enters the tab's input path as the user's own, reaching the focused navigable in whatever process
    //     hosts it and granting user activation, so only automation may ask for one.
    if (!WebContentClient::renderers_may_synthesize_input_for_testing()) {
        client().did_misbehave("did_request_key_event_for_testing"sv, "not a test"sv);
        return;
    }
    // Only the compositor sets these, on its way to WebContent.
    event.async_scroll_performed_default_action = false;
    event.user_input_scroll_count_with_nothing_to_scroll = {};
    view().enqueue_input_event(move(event));
}

void WebContentPage::request_history_operation(Web::HTML::CrossProcessId operation_id, Web::HistoryOperationParameters parameters)
{
    if (!may_request_history_operation(*this, parameters)) {
        dbgln("WebContentPage: Refused a history operation for a navigable that is not the page's");
        if (parameters.has<Web::NavigationAPITraverseHistoryOperationParameters>())
            async_reject_navigation_api_traversal(operation_id);
        async_complete_history_operation(operation_id, {}, traversable().session_history().size());
        return;
    }
    traversable().enqueue_history_operation(operation_id, move(parameters), *this);
}

void WebContentPage::revoke_history_operation(Web::HTML::CrossProcessId operation_id)
{
    traversable().revoke_history_operation(*this, operation_id);
}

void WebContentPage::beforeunload_check_result(Web::HTML::CrossProcessId operation_id, Web::HTML::CheckIfUnloadingIsCanceledResult result, Web::HTML::UnloadPromptShown unload_prompt_shown)
{
    traversable().did_receive_beforeunload_check_result(*this, operation_id, result, unload_prompt_shown);
}

void WebContentPage::changing_navigable_history_job_reached_population(Web::HTML::CrossProcessId operation_id, Web::HTML::CrossProcessId navigable_id, Web::HTML::NavigationSourceSnapshot active_document_source_snapshot_params)
{
    traversable().did_receive_changing_navigable_history_job_reached_population(*this, operation_id, navigable_id, move(active_document_source_snapshot_params));
}

void WebContentPage::changing_navigable_history_job_ready(Web::HTML::CrossProcessId operation_id, Web::HTML::CrossProcessId navigable_id, Web::HTML::ChangingNavigableHistoryStepJobDisposition disposition, bool update_only)
{
    traversable().did_receive_changing_navigable_history_job_ready(*this, operation_id, navigable_id, disposition, update_only);
}

void WebContentPage::descendant_unload_task_complete(Web::HTML::CrossProcessId unload_id, Web::HTML::CrossProcessId navigable_id)
{
    traversable().did_receive_descendant_unload_task_complete(*this, unload_id, navigable_id);
}

void WebContentPage::request_navigable_document_abort(Web::HTML::CrossProcessId navigable_id)
{
    auto navigable = traversable().find(navigable_id);
    if (!navigable.has_value() || !holds_container_of(*navigable, "request_navigable_document_abort"sv))
        return;
    auto endpoint = endpoint_hosting_navigable_represented_by(navigable_id);
    if (!endpoint)
        return;
    endpoint->async_abort_navigable_document(navigable_id);
}

// https://html.spec.whatwg.org/multipage/browsers.html#is-a-registrable-domain-suffix-of-or-is-equal-to
static bool is_registrable_domain_suffix_of_or_is_equal_to(StringView host_suffix, URL::Host const& original_host)
{
    auto host = original_host.serialize();
    if (host_suffix == host.bytes_as_string_view())
        return true;

    // An address has no other domain than itself.
    if (!original_host.is_domain() || host_suffix.is_empty())
        return false;
    if (!host.bytes_as_string_view().ends_with(host_suffix) || host.bytes()[host.bytes().size() - host_suffix.length() - 1] != '.')
        return false;

    // A public suffix, such as com or co.uk, is no site's own.
    return !URL::PublicSuffixData::is_matching_public_suffix(host_suffix, URL::PublicSuffixData::IncludeStarRule::Yes);
}

// The top-level document this page hosts, if the page shows one of its own: a page asking for anything of a site must
// be the process that the browser itself put that site's document in.
Optional<CanonicalDocument&> WebContentPage::hosted_top_level_document() const
{
    if (!has_traversable())
        return {};
    auto& document = traversable().active_document();
    if (document.host().ptr() != this)
        return {};
    return document;
}

// https://w3c.github.io/webauthn/#sctn-appid-extension
// https://fidoalliance.org/specs/fido-v2.0-id-20180227/fido-appid-and-facets-v2.0-id-20180227.html#determining-if-a-caller-s-facetid-is-authorized-for-an-appid
// NB: The AppID must be of the caller's own site. Google's sign-in names the one of its security keys on gstatic.com,
//     which browsers allow its own sites, as the facet list there does.
static bool is_allowed_appid(StringView appid, URL::Origin const& origin)
{
    auto url = URL::Parser::basic_parse(appid);
    if (!url.has_value() || url->scheme() != "https"sv || !url->host().has_value() || origin.is_opaque())
        return false;
    auto caller_domain = origin.host().registrable_domain();
    if (!caller_domain.has_value())
        return false;
    if (url->host()->registrable_domain() == caller_domain)
        return true;
    return appid == "https://www.gstatic.com/securitykey/origins.json"sv && caller_domain == "google.com"sv;
}

// https://w3c.github.io/webauthn/#sctn-op-make-cred
// https://w3c.github.io/webauthn/#sctn-op-get-assertion
// NB: The browser's own authenticator, which asks the user through the view before it creates or uses a passkey. The
//     page only names the relying party and sends the challenge: the origin is the one of the document the browser put
//     in this page, and the client data that the passkey signs for is written here.
void WebContentPage::request_webauthn_ceremony(u64 request_id, bool is_create, String rp_id, String rp_name, ByteBuffer user_id, String user_name, String user_display_name, ByteBuffer challenge, u8 user_verification, Vector<ByteBuffer> credential_ids, Optional<String> appid, bool wants_security_key, bool conditional)
{
    auto fail = [this, request_id](StringView error) {
        async_did_complete_webauthn_ceremony(request_id, MUST(String::from_utf8(error)), {}, {}, {}, {}, {}, {}, {}, 0);
    };

    if (!displays_tab() || !view().on_request_passkey_prompt) {
        fail("NotAllowedError"sv);
        return;
    }

    auto document = hosted_top_level_document();
    if (!document.has_value() || Web::SecureContexts::is_origin_potentially_trustworthy(document->origin()) != Web::SecureContexts::Trustworthiness::PotentiallyTrustworthy) {
        dbgln("WebContentPage: refused a passkey ceremony of a page without a secure top-level document of its own");
        fail("NotAllowedError"sv);
        return;
    }
    auto const& origin = document->origin();
    if (rp_id.is_empty())
        rp_id = origin.host().serialize();
    if (!is_registrable_domain_suffix_of_or_is_equal_to(rp_id, origin.host())) {
        dbgln("WebContentPage: refused a passkey ceremony for {} from {}", rp_id, origin.serialize());
        fail("SecurityError"sv);
        return;
    }
    if (challenge.size() > 4096 || user_id.size() > 64 || user_verification > 2) {
        fail("NotAllowedError"sv);
        return;
    }

    // https://w3c.github.io/webauthn/#dictionary-client-data
    JsonObject client_data;
    client_data.set("type"sv, is_create ? "webauthn.create"sv : "webauthn.get"sv);
    client_data.set("challenge"sv, MUST(encode_base64url(challenge, AK::OmitPadding::Yes)));
    client_data.set("origin"sv, origin.serialize());
    client_data.set("crossOrigin"sv, false);
    auto serialized_client_data = client_data.serialized();
    auto client_data_json = MUST(ByteBuffer::copy(serialized_client_data.bytes()));

    // A site aborts its waiting conditional request before it asks in a prompt of its own, and so any other ceremony of
    // the page ends it.
    if (m_conditional_passkey_request.has_value() && m_conditional_passkey_request->request_id != request_id)
        abort_conditional_passkey_request();

    // https://w3c.github.io/webauthn/#sctn-conditional-mediation
    // The request waits, without a prompt, until the user picks one of the site's passkeys in the autofill of a field.
    if (conditional && !is_create) {
        if (appid.has_value() && !is_allowed_appid(*appid, origin)) {
            fail("SecurityError"sv);
            return;
        }
        m_conditional_passkey_request = ConditionalPasskeyRequest {
            .request_id = request_id,
            .rp_id = move(rp_id),
            .challenge = move(challenge),
            .client_data_json = move(client_data_json),
            .user_verification = user_verification,
            .credential_ids = move(credential_ids),
            .appid = move(appid),
            .document_id = document->id(),
        };
        return;
    }

    // A site that asks for a security key, or a private window, which keeps no passkey of its own, registers the
    // credential on a key the user plugs in. Nothing of it stays in the profile.
    if (is_create && SecurityKey::is_available() && (wants_security_key || view().is_private() == IsPrivate::Yes)) {
        register_security_key(request_id, move(rp_id), move(rp_name), move(user_id), move(user_name), move(user_display_name), move(client_data_json), user_verification, move(credential_ids), document->id());
        return;
    }

    // The banking window uses passkeys only behind a master password.
    if (Application::the().is_banking_profile() && !Application::master_password().is_set()) {
        fail("NotAllowedError"sv);
        return;
    }

    auto& store = Application::passkey_store();
    PasskeyPromptRequest prompt;
    prompt.is_create = is_create;
    prompt.rp_id = rp_id;
    prompt.origin = origin.serialize();
    prompt.user_verification = user_verification;

    if (is_create) {
        // A private window keeps nothing for good, and a passkey would outlive it. The banking window keeps passkeys
        // only behind a master password.
        if (view().is_private() == IsPrivate::Yes || (Application::the().is_banking_profile() && !Application::master_password().is_set())) {
            fail("NotAllowedError"sv);
            return;
        }
        // 3. If credential IDs of excludeCredentialDescriptorList are known to the authenticator for rpId, the site has
        //    a passkey here already.
        if (!credential_ids.is_empty() && !store.passkeys_for(rp_id, credential_ids).is_empty()) {
            fail("InvalidStateError"sv);
            return;
        }
        prompt.user_name = user_name;
        prompt.user_display_name = user_display_name;
        prompt.offers_security_key = SecurityKey::is_available();
    } else {
        auto passkeys = store.passkeys_for(rp_id, credential_ids);
        if (passkeys.is_empty()) {
            // A passkey the browser does not keep itself may be on a security key the user plugs in, such as a YubiKey.
            if (SecurityKey::is_available()) {
                if (appid.has_value() && !is_allowed_appid(*appid, origin)) {
                    fail("SecurityError"sv);
                    return;
                }
                ask_security_key(request_id, move(rp_id), move(appid), move(client_data_json), user_verification, move(credential_ids), document->id());
                return;
            }
            fail("NotAllowedError"sv);
            return;
        }
        Vector<ByteBuffer> offered;
        for (auto const* passkey : passkeys) {
            prompt.accounts.append(passkey->user_display_name.is_empty() || passkey->user_display_name == passkey->user_name
                    ? passkey->user_name
                    : MUST(String::formatted("{} ({})", passkey->user_display_name, passkey->user_name)));
            offered.append(passkey->credential_id);
        }
        credential_ids = move(offered);
    }

    NonnullRefPtr page = *this;
    if (Application::the().secrets_are_locked()) {
        with_unlocked_secrets([page, request_id, is_create, rp_id = move(rp_id), rp_name = move(rp_name), user_id = move(user_id), user_name = move(user_name), user_display_name = move(user_display_name), challenge = move(challenge), user_verification, credential_ids = move(credential_ids), appid = move(appid), wants_security_key](bool unlocked) mutable {
            if (page->take_aborted_webauthn_ceremony(request_id))
                return;
            if (!unlocked) {
                page->async_did_complete_webauthn_ceremony(request_id, "NotAllowedError"_string, {}, {}, {}, {}, {}, {}, {}, 0);
                return;
            }
            page->request_webauthn_ceremony(request_id, is_create, move(rp_id), move(rp_name), move(user_id), move(user_name), move(user_display_name), move(challenge), user_verification, move(credential_ids), move(appid), wants_security_key, false);
        });
        return;
    }

    // The answer counts only for the document it was asked for: a page that navigated meanwhile gets nothing.
    auto document_id = document->id();
    m_passkey_prompt_request_id = request_id;
    view().on_request_passkey_prompt(prompt, [page, request_id, is_create, rp_id, rp_name, user_id = move(user_id), user_name, user_display_name, client_data_json = move(client_data_json), user_verification, credential_ids = move(credential_ids), document_id](Optional<u32> choice, bool user_verified) mutable {
        if (page->m_passkey_prompt_request_id == request_id)
            page->m_passkey_prompt_request_id.clear();
        // The page aborted the ceremony while the prompt was open: nothing is made or used, and no answer is sent.
        if (page->take_aborted_webauthn_ceremony(request_id))
            return;
        auto refuse = [&] {
            page->async_did_complete_webauthn_ceremony(request_id, "NotAllowedError"_string, {}, {}, {}, {}, {}, {}, {}, 0);
        };
        if (!choice.has_value() || (!is_create && *choice >= credential_ids.size())) {
            refuse();
            return;
        }
        // The user chose to put the passkey on a security key.
        if (is_create && *choice == 1) {
            page->register_security_key(request_id, move(rp_id), move(rp_name), move(user_id), move(user_name), move(user_display_name), move(client_data_json), user_verification, move(credential_ids), document_id);
            return;
        }
        auto document = page->hosted_top_level_document();
        if (!document.has_value() || document->id() != document_id) {
            dbgln("WebContentPage: dropped a passkey answer for a document the page no longer shows");
            refuse();
            return;
        }
        // https://w3c.github.io/webauthn/#enumdef-userverificationrequirement: required means the system must have
        // checked who the user is.
        if (user_verification == 2 && !user_verified) {
            refuse();
            return;
        }
        auto verified = user_verified ? PasskeyStore::UserVerified::Yes : PasskeyStore::UserVerified::No;
        auto client_data_hash = ::Crypto::Hash::digest(::Crypto::Hash::HashKind::SHA256, client_data_json.bytes());

        auto& store = Application::passkey_store();
        if (is_create) {
            auto registration = store.make_credential(rp_id, move(user_id), user_name, user_display_name, client_data_hash.bytes(), verified);
            if (registration.is_error()) {
                refuse();
                return;
            }
            page->async_did_complete_webauthn_ceremony(request_id, {}, registration.value().credential_id, client_data_json, registration.value().authenticator_data, registration.value().attestation_object, registration.value().public_key_spki, {}, {}, 0);
            return;
        }

        auto record_use = page->view().is_private() == IsPrivate::Yes ? PasskeyStore::RecordUse::No : PasskeyStore::RecordUse::Yes;
        auto assertion = store.get_assertion(credential_ids[*choice], rp_id, client_data_hash.bytes(), verified, record_use);
        if (assertion.is_error()) {
            refuse();
            return;
        }
        page->async_did_complete_webauthn_ceremony(request_id, {}, assertion.value().credential_id, client_data_json, assertion.value().authenticator_data, {}, {}, assertion.value().signature, assertion.value().user_handle, 0);
    });
}

// While the key waits for the user, a notice says to plug it in and touch it, and lets the user stop the request.
RefPtr<SecurityKey::Cancellation> WebContentPage::show_security_key_prompt(String const& site)
{
    if (!SecurityKey::needs_browser_prompt() || !displays_tab() || !view().on_request_password_prompt)
        return {};
    auto cancellation = SecurityKey::Cancellation::create();
    PasswordPromptRequest prompt;
    prompt.kind = PasswordPromptKind::TouchSecurityKey;
    prompt.site = site;
    view().on_request_password_prompt(prompt, [cancellation](PasswordPromptAnswer) {
        cancellation->cancel();
    });
    return cancellation;
}

void WebContentPage::dismiss_security_key_prompt()
{
    if (is_open() && view().on_dismiss_security_key_prompt)
        view().on_dismiss_security_key_prompt();
}

void WebContentPage::register_security_key(u64 request_id, String rp_id, String rp_name, ByteBuffer user_id, String user_name, String user_display_name, ByteBuffer client_data_json, u8 user_verification, Vector<ByteBuffer> excluded_credential_ids, Web::HTML::CrossProcessId document_id, Optional<String> pin)
{
    if (take_aborted_webauthn_ceremony(request_id))
        return;
    SecurityKey::CredentialRequest request {
        .rp_id = rp_id,
        .rp_name = rp_name,
        .user_id = user_id,
        .user_name = user_name,
        .user_display_name = user_display_name,
        .client_data_json = client_data_json,
        .client_data_hash = MUST(ByteBuffer::copy(::Crypto::Hash::digest(::Crypto::Hash::HashKind::SHA256, client_data_json.bytes()).bytes())),
        .excluded_credential_ids = excluded_credential_ids,
        .user_verification_required = user_verification == 2 || pin.has_value(),
        .user_verification_preferred = user_verification == 1,
        .pin = pin,
        .cancellation = show_security_key_prompt(rp_id),
    };
    m_security_key_ceremony = SecurityKeyCeremony { request_id, request.cancellation };

    NonnullRefPtr page = *this;
    SecurityKey::make_credential(move(request), [page, request_id, rp_id = move(rp_id), rp_name = move(rp_name), user_id = move(user_id), user_name = move(user_name), user_display_name = move(user_display_name), client_data_json = move(client_data_json), user_verification, excluded_credential_ids = move(excluded_credential_ids), document_id](SecurityKey::CredentialResult result) mutable {
        page->dismiss_security_key_prompt();
        if (page->m_security_key_ceremony.has_value() && page->m_security_key_ceremony->request_id == request_id)
            page->m_security_key_ceremony.clear();
        if (page->take_aborted_webauthn_ceremony(request_id))
            return;
        auto complete_with_error = [&](StringView error) {
            page->async_did_complete_webauthn_ceremony(request_id, MUST(String::from_utf8(error)), {}, {}, {}, {}, {}, {}, {}, 0);
        };
        // The answer counts only for the document it was asked for.
        auto document = page->hosted_top_level_document();
        if (!page->is_open() || !document.has_value() || document->id() != document_id) {
            complete_with_error("NotAllowedError"sv);
            return;
        }
        if (auto const* error = result.get_pointer<SecurityKey::Error>()) {
            if (*error == SecurityKey::Error::AlreadyRegistered) {
                complete_with_error("InvalidStateError"sv);
                return;
            }
            if ((*error == SecurityKey::Error::PinRequired || *error == SecurityKey::Error::PinInvalid) && page->displays_tab() && page->view().on_request_password_prompt) {
                PasswordPromptRequest prompt;
                prompt.kind = PasswordPromptKind::SecurityKeyPin;
                prompt.site = rp_id;
                prompt.retry = *error == SecurityKey::Error::PinInvalid;
                page->view().on_request_password_prompt(prompt, [page, request_id, rp_id, rp_name, user_id, user_name, user_display_name, client_data_json, user_verification, excluded_credential_ids, document_id](PasswordPromptAnswer answer) mutable {
                    if (!answer.choice.has_value() || answer.text.is_empty()) {
                        page->async_did_complete_webauthn_ceremony(request_id, "NotAllowedError"_string, {}, {}, {}, {}, {}, {}, {}, 0);
                        return;
                    }
                    page->register_security_key(request_id, move(rp_id), move(rp_name), move(user_id), move(user_name), move(user_display_name), move(client_data_json), user_verification, move(excluded_credential_ids), document_id, move(answer.text));
                });
                return;
            }
            dbgln("WebContentPage: the security key registered no credential ({})", to_underlying(*error));
            complete_with_error("NotAllowedError"sv);
            return;
        }
        auto& credential = result.get<SecurityKey::Credential>();
        auto attestation_object = PasskeyStore::none_attestation_object(credential.authenticator_data);
        auto public_key = PasskeyStore::subject_public_key_info(credential.public_key_x, credential.public_key_y);
        // NB: As Web::Page::WebAuthnCeremonyFlags has it: 1 for a cross-platform authenticator.
        page->async_did_complete_webauthn_ceremony(request_id, {}, move(credential.credential_id), move(client_data_json), move(credential.authenticator_data), move(attestation_object), move(public_key), {}, {}, 1);
    });
}

void WebContentPage::ask_security_key(u64 request_id, String rp_id, Optional<String> appid, ByteBuffer client_data_json, u8 user_verification, Vector<ByteBuffer> credential_ids, Web::HTML::CrossProcessId document_id, Optional<String> pin, bool pin_retry)
{
    if (take_aborted_webauthn_ceremony(request_id))
        return;
    SecurityKey::AssertionRequest request {
        .rp_id = rp_id,
        .appid = appid,
        .client_data_json = client_data_json,
        .client_data_hash = MUST(ByteBuffer::copy(::Crypto::Hash::digest(::Crypto::Hash::HashKind::SHA256, client_data_json.bytes()).bytes())),
        .credential_ids = credential_ids,
        .user_verification_required = user_verification == 2 || pin.has_value(),
        .user_verification_preferred = user_verification == 1,
        .pin = pin,
        .cancellation = show_security_key_prompt(rp_id),
    };
    (void)pin_retry;
    m_security_key_ceremony = SecurityKeyCeremony { request_id, request.cancellation };

    NonnullRefPtr page = *this;
    SecurityKey::get_assertion(move(request), [page, request_id, rp_id = move(rp_id), appid = move(appid), client_data_json = move(client_data_json), user_verification, credential_ids = move(credential_ids), document_id](SecurityKey::AssertionResult result) mutable {
        page->dismiss_security_key_prompt();
        if (page->m_security_key_ceremony.has_value() && page->m_security_key_ceremony->request_id == request_id)
            page->m_security_key_ceremony.clear();
        if (page->take_aborted_webauthn_ceremony(request_id))
            return;
        auto refuse = [&] {
            page->async_did_complete_webauthn_ceremony(request_id, "NotAllowedError"_string, {}, {}, {}, {}, {}, {}, {}, 0);
        };
        // The answer counts only for the document it was asked for.
        auto document = page->hosted_top_level_document();
        if (!page->is_open() || !document.has_value() || document->id() != document_id) {
            refuse();
            return;
        }
        if (auto const* error = result.get_pointer<SecurityKey::Error>()) {
            // A key with a PIN asks for it when the site wants the user verified.
            if ((*error == SecurityKey::Error::PinRequired || *error == SecurityKey::Error::PinInvalid) && page->displays_tab() && page->view().on_request_password_prompt) {
                PasswordPromptRequest prompt;
                prompt.kind = PasswordPromptKind::SecurityKeyPin;
                prompt.site = rp_id;
                prompt.retry = *error == SecurityKey::Error::PinInvalid;
                page->view().on_request_password_prompt(prompt, [page, request_id, rp_id, appid, client_data_json, user_verification, credential_ids, document_id](PasswordPromptAnswer answer) mutable {
                    if (!answer.choice.has_value() || answer.text.is_empty()) {
                        page->async_did_complete_webauthn_ceremony(request_id, "NotAllowedError"_string, {}, {}, {}, {}, {}, {}, {}, 0);
                        return;
                    }
                    page->ask_security_key(request_id, move(rp_id), move(appid), move(client_data_json), user_verification, move(credential_ids), document_id, move(answer.text), true);
                });
                return;
            }
            dbgln("WebContentPage: the security key gave no assertion ({})", to_underlying(*error));
            refuse();
            return;
        }
        auto& assertion = result.get<SecurityKey::Assertion>();
        // NB: As Web::Page::WebAuthnCeremonyFlags has them: 1 for a cross-platform authenticator, 2 for the AppID used.
        u8 flags = 1;
        if (assertion.appid_used)
            flags |= 2;
        page->async_did_complete_webauthn_ceremony(request_id, {}, move(assertion.credential_id), move(client_data_json), move(assertion.authenticator_data), {}, {}, move(assertion.signature), move(assertion.user_handle), flags);
    });
}

// NB: The origin must be the one of the top-level document that the browser itself put in this page. A frame of another
//     site runs in a process of its own, which is not this top-level document's host, so it can neither save nor
//     receive the passwords of the site the tab shows, whatever origin it names.
bool WebContentPage::is_origin_of_displayed_site(StringView origin) const
{
    auto document = hosted_top_level_document();
    if (!document.has_value() || document->origin().is_opaque())
        return false;
    return document->origin().serialize() == origin;
}

void WebContentPage::with_unlocked_secrets(Function<void(bool unlocked)> on_done, bool retry)
{
    auto& application = Application::the();
    if (!application.secrets_are_locked()) {
        application.note_secrets_used();
        on_done(true);
        return;
    }
    if (!displays_tab() || !view().on_request_password_prompt) {
        on_done(false);
        return;
    }

    PasswordPromptRequest request;
    request.kind = PasswordPromptKind::Unlock;
    request.retry = retry;
    NonnullRefPtr page = *this;
    view().on_request_password_prompt(request, [page, on_done = move(on_done)](PasswordPromptAnswer answer) mutable {
        // The second choice asks the system to confirm the user instead of the master password.
        if (answer.choice == 1u) {
            Application::the().unlock_secrets_with_system([page, on_done = move(on_done)](bool unlocked) mutable {
                if (unlocked)
                    on_done(true);
                else if (page->is_open())
                    page->with_unlocked_secrets(move(on_done), true);
                else
                    on_done(false);
            });
            return;
        }
        if (!answer.choice.has_value() || answer.text.is_empty()) {
            on_done(false);
            return;
        }
        auto unlocked = Application::the().unlock_secrets(answer.text);
        if (unlocked.is_error()) {
            warnln("Unable to unlock the passwords: {}", unlocked.error());
            on_done(false);
            return;
        }
        if (!unlocked.value()) {
            if (page->is_open())
                page->with_unlocked_secrets(move(on_done), true);
            else
                on_done(false);
            return;
        }
        on_done(true);
    });
}

// Whether the browser may keep a password for the site: never in a private window, in the banking window only behind a
// master password, and not for a site the user never wants it to save for.
bool WebContentPage::may_save_passwords_for(StringView origin) const
{
    if (view().is_private() == IsPrivate::Yes)
        return false;
    if (Application::the().is_banking_profile() && !Application::master_password().is_set())
        return false;
    return !Application::password_store().is_never_saved(origin);
}

void WebContentPage::did_submit_login_form(String origin, String username, String password)
{
    if (!displays_tab() || !view().on_request_password_prompt)
        return;
    if (password.is_empty() || !is_origin_of_displayed_site(origin) || !may_save_passwords_for(origin))
        return;

    // The password the browser suggested for the site is saved without asking, as Brave and Chrome do, and the user is
    // told so: it is the browser's own, and nobody remembers it otherwise.
    if (m_accepted_suggested_password.has_value() && m_accepted_suggested_password->origin == origin && m_accepted_suggested_password->password == password) {
        m_accepted_suggested_password.clear();
        save_suggested_password(move(origin), move(username), move(password));
        return;
    }

    auto& store = Application::password_store();
    // NB: The store knows the names of its accounts while it is locked, so a new account is offered at once, as in Brave,
    //     and the passwords unlock only once the user saves it. A known account must be unlocked first, to tell whether
    //     its password changed at all.
    auto is_known_account = any_of(store.logins_for(origin), [&](auto const* login) { return login->username == username; });
    if (Application::the().secrets_are_locked() && !is_known_account) {
        offer_to_save_password(false, move(origin), move(username), move(password));
        return;
    }

    NonnullRefPtr page = *this;
    with_unlocked_secrets([page, origin = move(origin), username = move(username), password = move(password)](bool unlocked) mutable {
        if (!unlocked || !page->is_open() || !page->displays_tab())
            return;
        auto& store = Application::password_store();
        // NB: The last step of a sign-in in steps asks for the password alone, its account was asked for before. A
        //     password saved for the site already is that account's, not one of a new account without a name.
        if (username.is_empty()) {
            for (auto const* login : store.logins_for(origin)) {
                if (auto saved = store.password(login->id); !saved.is_error() && saved.value() == password)
                    return;
            }
        }
        auto result = store.would_save(origin, username, password);
        if (result.is_error() || result.value() == PasswordStore::SaveResult::Unchanged)
            return;
        page->offer_to_save_password(result.value() == PasswordStore::SaveResult::Updated, move(origin), move(username), move(password));
    });
}

// Asks at the address bar whether to save or update the sign-in, with the account's name and the password shown for the
// user to correct, as Brave does. The passwords unlock only when the user saves.
void WebContentPage::offer_to_save_password(bool is_update, String origin, String username, String password)
{
    PasswordPromptRequest request;
    request.kind = is_update ? PasswordPromptKind::Update : PasswordPromptKind::Save;
    request.site = origin;
    request.username = username;
    request.secret = password;
    NonnullRefPtr page = *this;
    view().on_request_password_prompt(request, [page, origin = move(origin), username = move(username), password = move(password)](PasswordPromptAnswer answer) mutable {
        if (answer.choice == 1u) {
            Application::password_store().set_never_saved(move(origin), true);
            return;
        }
        if (answer.choice != 0u || !page->is_open())
            return;
        // NB: The user may have corrected the account's name or the password before saving.
        if (!answer.text.is_empty())
            username = move(answer.text);
        if (!answer.secret.is_empty())
            password = move(answer.secret);
        page->with_unlocked_secrets([page, origin = move(origin), username = move(username), password = move(password)](bool unlocked) mutable {
            if (!unlocked)
                return;
            if (auto saved = Application::password_store().save(move(origin), move(username), password); saved.is_error()) {
                warnln("Unable to save the password: {}", saved.error());
                return;
            }
            if (page->is_open())
                page->offer_master_password_once();
        });
    });
}

void WebContentPage::save_suggested_password(String origin, String username, String password)
{
    NonnullRefPtr page = *this;
    with_unlocked_secrets([page, origin = move(origin), username = move(username), password = move(password)](bool unlocked) mutable {
        if (!unlocked)
            return;
        auto site = origin;
        auto account = username;
        if (auto saved = Application::password_store().save(move(origin), move(username), password); saved.is_error()) {
            warnln("Unable to save the suggested password: {}", saved.error());
            return;
        }
        if (!page->is_open() || !page->displays_tab() || !page->view().on_request_password_prompt)
            return;
        PasswordPromptRequest request;
        request.kind = PasswordPromptKind::PasswordSaved;
        request.site = move(site);
        request.username = move(account);
        page->view().on_request_password_prompt(request, [page](PasswordPromptAnswer) {
            if (page->is_open())
                page->offer_master_password_once();
        });
    });
}

// Once the first password is saved while its key lies in a file only, the browser offers a master password once.
void WebContentPage::offer_master_password_once()
{
    auto& settings = Application::settings();
    auto& store = Application::password_store();
    if (settings.master_password_offered() || Application::master_password().is_set() || store.logins().size() != 1
        || store.profile_key().protection() != ProfileKey::Protection::File)
        return;
    if (!is_open() || !displays_tab() || !view().on_request_password_prompt)
        return;
    settings.set_master_password_offered(true);
    PasswordPromptRequest request;
    request.kind = PasswordPromptKind::OfferMasterPassword;
    view().on_request_password_prompt(request, [](PasswordPromptAnswer) { });
}

// A password from 20 characters of letters, digits and symbols, drawn by the system's random source, with no characters
// that look alike, and with at least one of each kind.
static String generate_strong_password()
{
    static constexpr StringView lowercase = "abcdefghijkmnopqrstuvwxyz"sv;
    static constexpr StringView uppercase = "ABCDEFGHJKLMNPQRSTUVWXYZ"sv;
    static constexpr StringView digits = "23456789"sv;
    static constexpr StringView symbols = "-_.!?#%+"sv;
    static constexpr size_t length = 20;
    auto pick = [](StringView alphabet) {
        return alphabet[get_random_uniform(static_cast<u32>(alphabet.length()))];
    };
    StringBuilder all;
    all.append(lowercase);
    all.append(uppercase);
    all.append(digits);
    all.append(symbols);
    auto alphabet = all.to_byte_string();
    for (;;) {
        StringBuilder builder;
        for (size_t i = 0; i < length; ++i)
            builder.append(pick(alphabet));
        auto password = builder.to_byte_string();
        auto has = [&](StringView kind) { return any_of(password, [&](char c) { return kind.contains(c); }); };
        if (has(lowercase) && has(uppercase) && has(digits) && has(symbols))
            return MUST(String::from_byte_string(password));
    }
}

void WebContentPage::offer_strong_password(Web::HTML::CrossProcessId local_root_id, String origin, Gfx::IntPoint content_position)
{
    auto target = view_position(local_root_id, content_position);
    if (!target.has_value())
        return;
    PasswordPromptRequest request;
    request.kind = PasswordPromptKind::SuggestPassword;
    request.position = target->position;
    request.username = generate_strong_password();
    NonnullRefPtr page = *this;
    view().on_request_password_prompt(request, [page, origin = move(origin), password = request.username](PasswordPromptAnswer answer) mutable {
        if (answer.choice != 0u || !page->is_open())
            return;
        // NB: The page keeps the password it filled in, to save it once the form is sent with it.
        page->m_accepted_suggested_password = AcceptedSuggestedPassword { origin, password };
        page->async_fill_login(move(origin), {}, password);
    });
}

// The saved addresses are offered for a form that asks for an address. While the passwords are locked, the one choice
// unlocks them first and offers the addresses then.
void WebContentPage::did_focus_address_field(Web::HTML::CrossProcessId local_root_id, String origin, Gfx::IntPoint content_position)
{
    if (!displays_tab() || !view().on_request_password_prompt || !is_origin_of_displayed_site(origin))
        return;
    if (view().is_private() == IsPrivate::Yes && !Application::settings().offer_logins_in_private_windows())
        return;
    auto target = view_position(local_root_id, content_position);
    if (!target.has_value())
        return;

    auto& key = Application::password_store().profile_key();
    PasswordPromptRequest request;
    request.kind = PasswordPromptKind::ChooseAddress;
    request.site = origin;
    request.position = target->position;
    Vector<SavedAddress> addresses;
    bool locked = key.is_locked();
    if (locked) {
        request.accounts.append("Gespeicherte Adressen entsperren…"_string);
    } else {
        auto read = Application::address_store().read(key);
        if (read.is_error() || read.value().is_empty())
            return;
        addresses = read.release_value();
        for (auto const& address : addresses)
            request.accounts.append(address.label());
    }

    NonnullRefPtr page = *this;
    view().on_request_password_prompt(request, [page, local_root_id, content_position, origin = move(origin), addresses = move(addresses), locked](PasswordPromptAnswer answer) mutable {
        if (!answer.choice.has_value())
            return;
        if (locked) {
            page->with_unlocked_secrets([page, local_root_id, content_position, origin = move(origin)](bool unlocked) mutable {
                if (unlocked && page->is_open())
                    page->did_focus_address_field(local_root_id, move(origin), content_position);
            });
            return;
        }
        // NB: The tab may have moved on to another site in the meantime.
        if (*answer.choice >= addresses.size() || !page->is_open() || !page->displays_tab() || !page->is_origin_of_displayed_site(origin))
            return;
        Vector<String> kinds;
        Vector<String> values;
        addresses[*answer.choice].for_each_field([&](StringView kind, String const& value) {
            if (value.is_empty())
                return;
            kinds.append(MUST(String::from_utf8(kind)));
            values.append(value);
        });
        Application::the().note_secrets_used();
        page->async_fill_address(origin, kinds, values);
    });
}

void WebContentPage::did_focus_login_field(Web::HTML::CrossProcessId local_root_id, String origin, Gfx::IntPoint content_position, bool automatic, bool new_password)
{
    if (!displays_tab() || !view().on_request_password_prompt || !is_origin_of_displayed_site(origin))
        return;
    // NB: A window that keeps no password, or a site the user never saves for, gets no suggestion it could not keep.
    if (new_password) {
        if (!automatic && may_save_passwords_for(origin))
            offer_strong_password(local_root_id, move(origin), content_position);
        return;
    }
    if (Application::the().is_banking_profile() && !Application::master_password().is_set())
        return;
    if (view().is_private() == IsPrivate::Yes && !Application::settings().offer_logins_in_private_windows())
        return;
    auto logins = Application::password_store().logins_for(origin);

    // https://w3c.github.io/webauthn/#sctn-conditional-mediation
    // A page waiting for a passkey gets the site's passkeys offered beside the saved passwords, and a passkey on a
    // security key the user plugs in.
    Vector<ByteBuffer> passkey_ids;
    Vector<String> passkey_accounts;
    bool offers_security_key = false;
    if (auto const& waiting = m_conditional_passkey_request; waiting.has_value() && !automatic) {
        auto document = hosted_top_level_document();
        if (document.has_value() && document->id() == waiting->document_id && document->origin().serialize() == origin) {
            for (auto const* passkey : Application::passkey_store().passkeys_for(waiting->rp_id, waiting->credential_ids)) {
                passkey_accounts.append(MUST(String::formatted("{} · Passkey", passkey->user_name.is_empty() ? passkey->user_display_name : passkey->user_name)));
                passkey_ids.append(passkey->credential_id);
            }
            offers_security_key = SecurityKey::is_available();
        }
    }
    if (logins.is_empty() && passkey_ids.is_empty() && !offers_security_key)
        return;

    // A page that loaded with a sign-in form gets the one sign-in saved for exactly its origin, without a question. With
    // several, or while the passwords are locked, the user picks one when focusing the field. The banking window fills
    // in only behind a master password.
    if (automatic) {
        auto& application = Application::the();
        // NB: A page sent without encryption gets a password only when the user picks one, as anyone on the way could
        //     have changed the page to read it out of the field.
        auto document = hosted_top_level_document();
        auto is_secure = document.has_value() && Web::SecureContexts::is_origin_potentially_trustworthy(document->origin()) == Web::SecureContexts::Trustworthiness::PotentiallyTrustworthy;
        if (!is_secure || logins.size() != 1 || application.secrets_are_locked() || view().is_private() == IsPrivate::Yes
            || (application.is_banking_profile() && !Application::master_password().is_set()))
            return;
        auto const& login = *logins.first();
        auto password = Application::password_store().password(login.id);
        if (password.is_error())
            return;
        application.note_secrets_used();
        async_fill_login(move(origin), login.username, password.value());
        return;
    }
    auto target = view_position(local_root_id, content_position);
    if (!target.has_value())
        return;

    PasswordPromptRequest request;
    request.kind = PasswordPromptKind::Choose;
    request.site = origin;
    request.position = target->position;
    Vector<String> ids;
    for (auto const* login : logins) {
        request.accounts.append(login->username);
        ids.append(login->id);
    }
    request.accounts.extend(move(passkey_accounts));
    if (offers_security_key)
        request.accounts.append("Passkey auf einem Sicherheitsschlüssel"_string);

    NonnullRefPtr page = *this;
    view().on_request_password_prompt(request, [page, origin = move(origin), ids = move(ids), passkey_ids = move(passkey_ids), offers_security_key](PasswordPromptAnswer answer) mutable {
        if (!answer.choice.has_value())
            return;
        if (*answer.choice >= ids.size()) {
            auto index = *answer.choice - ids.size();
            if (index < passkey_ids.size())
                page->use_conditional_passkey(passkey_ids[index]);
            else if (offers_security_key && index == passkey_ids.size())
                page->use_conditional_passkey({});
            return;
        }
        auto id = ids[*answer.choice];
        page->with_unlocked_secrets([page, origin = move(origin), id = move(id)](bool unlocked) {
            // NB: The tab may have moved on to another site in the meantime.
            if (!unlocked || !page->is_open() || !page->displays_tab() || !page->is_origin_of_displayed_site(origin))
                return;
            auto& store = Application::password_store();
            auto const* login = store.find(id);
            auto password = store.password(id);
            if (!login || password.is_error())
                return;
            page->async_fill_login(origin, login->username, password.value());
            // NB: A private window leaves no trace in the profile, not even when a sign-in was used last.
            if (page->view().is_private() == IsPrivate::No)
                store.did_use(id);
        });
    });
}

// https://w3c.github.io/webauthn/#sctn-createCredential step 22 and #sctn-getAssertion step 20
// The page aborted a ceremony with its AbortSignal: a waiting conditional request ends, an open prompt closes, and a
// security key stops waiting for the user's touch. Whatever the user does afterwards makes and uses no passkey.
void WebContentPage::abort_webauthn_ceremony(u64 request_id)
{
    if (m_conditional_passkey_request.has_value() && m_conditional_passkey_request->request_id == request_id) {
        m_conditional_passkey_request.clear();
        return;
    }
    if (m_passkey_prompt_request_id == request_id) {
        m_passkey_prompt_request_id.clear();
        m_aborted_webauthn_ceremonies.set(request_id);
        if (is_open() && view().on_dismiss_passkey_prompt)
            view().on_dismiss_passkey_prompt();
        return;
    }
    if (m_security_key_ceremony.has_value() && m_security_key_ceremony->request_id == request_id) {
        m_aborted_webauthn_ceremonies.set(request_id);
        if (m_security_key_ceremony->cancellation)
            m_security_key_ceremony->cancellation->cancel();
        dismiss_security_key_prompt();
        return;
    }
    // NB: A ceremony between two steps, such as one that waits for the master password or for a security key's PIN,
    //     ends at its next step. WebContent asks only for a ceremony it has no answer for yet, so the mark is taken
    //     again, but for an answer that crossed the abort on its way.
    m_aborted_webauthn_ceremonies.set(request_id);
}

void WebContentPage::abort_conditional_passkey_request()
{
    auto request = m_conditional_passkey_request.release_value();
    async_did_complete_webauthn_ceremony(request.request_id, "AbortError"_string, {}, {}, {}, {}, {}, {}, {}, 0);
}

// The user picked a passkey in the autofill of a field: the waiting request goes on as one for this passkey, which the
// browser's prompt then confirms, or for one on a security key.
void WebContentPage::use_conditional_passkey(Optional<ByteBuffer> credential_id)
{
    if (!m_conditional_passkey_request.has_value() || !is_open())
        return;
    auto request = m_conditional_passkey_request.release_value();
    auto document = hosted_top_level_document();
    if (!document.has_value() || document->id() != request.document_id) {
        async_did_complete_webauthn_ceremony(request.request_id, "AbortError"_string, {}, {}, {}, {}, {}, {}, {}, 0);
        return;
    }
    if (!credential_id.has_value()) {
        ask_security_key(request.request_id, move(request.rp_id), move(request.appid), move(request.client_data_json), request.user_verification, move(request.credential_ids), request.document_id);
        return;
    }
    Vector<ByteBuffer> chosen;
    chosen.append(credential_id.release_value());
    request_webauthn_ceremony(request.request_id, false, move(request.rp_id), {}, {}, {}, {}, move(request.challenge), request.user_verification, move(chosen), move(request.appid), false, false);
}

void WebContentPage::did_keep_document_for_back_forward(Web::HTML::CrossProcessId document_id)
{
    auto document = hosted_document_with_id(document_id);
    // NB: A private window keeps nothing it does not need, and a document of a page not displaying a tab has no
    //     history of its own here.
    if (!document || !document->is_top_level() || !displays_tab() || view().is_private() == IsPrivate::Yes) {
        async_drop_document_from_back_forward_cache(document_id);
        return;
    }
    document->set_kept_for_back_forward(true);
    // NB: The browser lets go of such documents once memory runs short, which it checks only while it has a reason to.
    TabDiscarder::did_keep_a_page_for_back_forward();
}

void WebContentPage::did_evict_document_from_back_forward_cache(Web::HTML::CrossProcessId document_id)
{
    if (!has_traversable())
        return;
    auto entries = traversable().session_history().get_session_history_entries(traversable());
    if (!entries.has_value())
        return;
    for (auto const& entry : *entries) {
        auto& document = entry->document_state->document;
        if (document && document->id() == document_id && document != &traversable().active_document()) {
            document->set_kept_for_back_forward(false);
            document = nullptr;
        }
    }
}

bool WebContentPage::keeps_documents_for_back_forward() const
{
    if (!m_is_open || !has_traversable())
        return false;
    auto entries = traversable().session_history().get_session_history_entries(traversable());
    if (!entries.has_value())
        return false;
    return any_of(*entries, [&](auto const& entry) {
        auto const& document = entry->document_state->document;
        return document && document->is_kept_for_back_forward() && document != &traversable().active_document();
    });
}

size_t WebContentPage::drop_back_forward_cache()
{
    if (!has_traversable())
        return 0;
    auto entries = traversable().session_history().get_session_history_entries(traversable());
    if (!entries.has_value())
        return 0;
    size_t dropped = 0;
    for (auto const& entry : *entries) {
        auto& document = entry->document_state->document;
        if (!document || !document->is_kept_for_back_forward() || document == &traversable().active_document())
            continue;
        async_drop_document_from_back_forward_cache(document->id());
        document->set_kept_for_back_forward(false);
        document = nullptr;
        ++dropped;
    }
    return dropped;
}

void WebContentPage::request_navigable_document_unfullscreen(Web::HTML::CrossProcessId navigable_id)
{
    auto endpoint = endpoint_hosting_navigable_represented_by(navigable_id);
    if (!endpoint)
        return;
    endpoint->async_unfullscreen_navigable_document(navigable_id);
}

// The container of a navigable is in the page hosting its parent, which runs the remaining steps of the request.
// The request waits in the page hosting the requesting navigable's document until every page above has answered.
void WebContentPage::request_navigable_container_fullscreen(Web::HTML::CrossProcessId navigable_id, Web::HTML::CrossProcessId requesting_navigable_id, Web::Fullscreen::RequestType request_type)
{
    if (auto host = page_hosting_container_of(navigable_id))
        host->async_fullscreen_navigable_container(navigable_id, requesting_navigable_id, request_type);
    else
        navigable_container_fullscreen_complete(requesting_navigable_id);
}

void WebContentPage::navigable_container_fullscreen_complete(Web::HTML::CrossProcessId requesting_navigable_id)
{
    if (auto host = page_hosting_navigable(requesting_navigable_id))
        host->async_container_fullscreen_complete(requesting_navigable_id);
}

void WebContentPage::request_navigable_container_unfullscreen(Web::HTML::CrossProcessId navigable_id)
{
    if (auto host = page_hosting_container_of(navigable_id))
        host->async_unfullscreen_navigable_container(navigable_id);
    else
        navigable_container_unfullscreen_complete(navigable_id);
}

void WebContentPage::navigable_container_unfullscreen_complete(Web::HTML::CrossProcessId navigable_id)
{
    if (auto host = page_hosting_navigable(navigable_id))
        host->async_container_unfullscreen_complete(navigable_id);
}

// The document of the tab's top-level traversable runs the steps, wherever a close request reached fullscreen.
void WebContentPage::request_fully_exit_fullscreen()
{
    view().exit_fullscreen();
}

RefPtr<WebContentPage> WebContentPage::page_hosting_container_of(Web::HTML::CrossProcessId navigable_id) const
{
    auto navigable = hosted_navigable(navigable_id);
    if (!navigable.has_value() || !navigable->parent())
        return {};
    auto host = traversable().page_hosting(*navigable->parent());
    if (!host || !host->is_open())
        return {};
    return host;
}

RefPtr<WebContentPage> WebContentPage::page_hosting_navigable(Web::HTML::CrossProcessId navigable_id) const
{
    auto navigable = traversable().find(navigable_id);
    if (!navigable.has_value())
        return {};
    auto host = traversable().page_hosting(*navigable);
    if (!host || !host->is_open())
        return {};
    return host;
}

void WebContentPage::request_child_navigable_unload(Web::HTML::CrossProcessId navigable_id)
{
    if (auto navigable = traversable().find(navigable_id); navigable.has_value() && !holds_container_of(*navigable, "request_child_navigable_unload"sv))
        return;
    traversable().did_receive_child_navigable_unload_request(*this, navigable_id);
}

void WebContentPage::changing_navigable_continuation_applied(Web::HTML::CrossProcessId operation_id, Web::HTML::CrossProcessId navigable_id, Optional<Web::HTML::HostedNavigableState> activated_navigable_state, Optional<Web::HTML::SessionHistoryEntryPersistedState> previous_entry_persisted_state)
{
    traversable().did_receive_changing_navigable_continuation_applied(*this, operation_id, navigable_id, move(activated_navigable_state), move(previous_entry_persisted_state));
}

void WebContentPage::nonchanging_navigable_history_state_updated(Web::HTML::CrossProcessId operation_id, Web::HTML::CrossProcessId navigable_id)
{
    traversable().did_receive_nonchanging_navigable_history_state_updated(*this, operation_id, navigable_id);
}

void WebContentPage::did_request_close_of_traversable(Web::HTML::CrossProcessId navigable_id, Web::HTML::CrossProcessId source_navigable_id, Web::HTML::NavigationSourceSnapshot source_snapshot)
{
    // window.close() from a document another process hosts: the process hosting the traversable's document runs the
    // rest of its steps.
    if (traversable().id() != navigable_id)
        return;

    // The process closing it must host the navigable it closes from. The request comes through the page holding the
    // traversable's tab, which is not the source's when the two are different tabs.
    Optional<CanonicalNavigable&> source;
    RefPtr<WebContentPage> source_page;
    client().for_each_page([&](WebContentPage& page) {
        source = page.hosted_navigable(source_navigable_id);
        if (!source.has_value())
            return IterationDecision::Continue;
        source_page = page;
        return IterationDecision::Break;
    });
    if (!source.has_value())
        return;

    // https://html.spec.whatwg.org/multipage/nav-history-apis.html#dom-window-close
    // 6. If all the following are true:
    //    - thisTraversable is script-closable;
    //    - the incumbent global object's browsing context is familiar with browsingContext; and
    //    - the incumbent global object's navigable is allowed by sandboxing to navigate thisTraversable, given sourceSnapshotParams,
    // NB: The requesting process found these true. The UI process checks them again with the state it holds, including
    //     the sandboxing flags of the incumbent global object's associated Document and the activation of the input it
    //     delivered to the page hosting it.
    Web::InitiatorSourceSnapshot source_snapshot_params {
        .sandboxing_flags = source_snapshot.sandboxing_flags | source->active_document().active_sandboxing_flag_set(),
        .has_transient_activation = source_snapshot.has_transient_activation && source_page->has_transient_user_activation(),
    };
    if (!traversable().is_script_closable() || !source->is_familiar_with(traversable()) || !source->allowed_by_sandboxing_to_navigate(traversable(), source_snapshot_params))
        return;

    auto endpoint = endpoint_hosting_navigable_represented_by(navigable_id);
    if (!endpoint)
        return;
    endpoint->async_close_traversable_from_script(navigable_id);
}

void WebContentPage::did_inspect_dom_tree(String dom_tree)
{
    if (displays_tab()) {
        if (view().on_received_dom_tree)
            view().on_received_dom_tree(parse_json(dom_tree, "DOM tree"sv));
    }
}

void WebContentPage::did_inspect_dom_node(DOMNodeProperties properties)
{
    if (displays_tab()) {
        if (view().on_received_dom_node_properties)
            view().on_received_dom_node_properties(move(properties));
    }
}

void WebContentPage::did_finish_editing_dom_node(Optional<Web::UniqueNodeID> node_id)
{
    if (displays_tab()) {
        if (view().on_finished_editing_dom_node)
            view().on_finished_editing_dom_node(node_id);
    }
}

void WebContentPage::did_mutate_dom(Mutation mutation)
{
    if (displays_tab()) {
        if (view().on_dom_mutation_received)
            view().on_dom_mutation_received(move(mutation));
    }
}

void WebContentPage::did_get_dom_node_html(String html)
{
    if (displays_tab()) {
        if (view().on_received_dom_node_html)
            view().on_received_dom_node_html(move(html));
    }
}

void WebContentPage::did_resolve_dom_node_url(u64 request_id, String resolved_url)
{
    if (displays_tab()) {
        auto handler = view().on_resolved_dom_node_url.take(request_id);
        if (handler.has_value())
            (*handler)(move(resolved_url));
    }
}

void WebContentPage::did_complete_js_console_input(u64 request_id, Optional<Vector<String>> matches, String match_prop)
{
    if (displays_tab()) {
        auto handler = view().on_completed_js_console_input.take(request_id);
        if (handler.has_value())
            (*handler)(DevTools::DevToolsDelegate::ConsoleInputCompletion { move(matches), move(match_prop) });
    }
}

void WebContentPage::did_receive_network_response_headers(u64 request_id, u32 status_code, Optional<String> reason_phrase, Vector<HTTP::Header> response_headers, Requests::CacheState cache_state)
{
    if (network_log()) {
        StringBuilder cache_headers;
        for (auto const& header : response_headers) {
            if (header.name.is_one_of_ignoring_ascii_case("cache-control"sv, "age"sv, "expires"sv, "etag"sv, "date"sv))
                cache_headers.appendff(" {}: {};", header.name, header.value);
        }
        auto cache = cache_state == Requests::CacheState::Local ? "disk-cache"sv : cache_state == Requests::CacheState::Validated ? "revalidated"sv : "network"sv;
        write_network_log("headers page={} id={} status={} from={}{}", m_id, request_id, status_code, cache, cache_headers.string_view());
    }
    if (displays_tab()) {
        if (view().on_network_response_headers_received)
            view().on_network_response_headers_received(request_id, status_code, reason_phrase, response_headers, cache_state);
    }
}

void WebContentPage::did_update_indexed_database(String update)
{
    if (displays_tab())
        view().notify_indexed_database_changed(parse_json(update, "IndexedDB update"sv));
}

// NB: The page gets the system clipboard data for its paste action once, while it handles the paste shortcut the view
//     delivered to it. The browser's Paste command hands the data over itself.
void WebContentPage::did_request_clipboard_entries_for_paste(u64 request_id)
{
    Vector<Web::Clipboard::SystemClipboardItem> items;
    if (!may_synthesize_input(*this) && !view().take_paste_shortcut_handled_by({}, *this)) {
        async_retrieved_clipboard_entries(request_id, items);
        return;
    }
    view().read_clipboard_item([page = NonnullRefPtr { *this }, request_id](Web::Clipboard::SystemClipboardItem item) {
        if (!page->is_open())
            return;
        Vector<Web::Clipboard::SystemClipboardItem> items;
        if (!item.system_clipboard_representations.is_empty())
            items.append(move(item));
        page->async_retrieved_clipboard_entries(request_id, items);
    });
}

// NB: Outside a paste, a page reads only data that its own origin wrote to the clipboard, which tells it nothing new.
void WebContentPage::did_request_clipboard_entries(u64 request_id, Web::HTML::CrossProcessId reading_document_id)
{
    Vector<Web::Clipboard::SystemClipboardItem> items;
    auto document = hosted_document_with_id(reading_document_id);
    if (!document || !has_transient_user_activation()) {
        async_retrieved_clipboard_entries(request_id, items);
        return;
    }
    view().read_clipboard_item([page = NonnullRefPtr { *this }, request_id, origin = document->origin()](Web::Clipboard::SystemClipboardItem item) {
        if (!page->is_open())
            return;
        Vector<Web::Clipboard::SystemClipboardItem> items;
        if (auto view = page->traversable().view(); view.has_value() && view->is_clipboard_data_written_by(item, origin))
            items.append(move(item));
        page->async_retrieved_clipboard_entries(request_id, items);
    });
}

void WebContentPage::did_request_paste_from_clipboard_for_testing()
{
    // NB: This stands in for the browser's Paste command, which hands the page the system clipboard data.
    if (!WebContentClient::renderers_may_synthesize_input_for_testing()) {
        client().did_misbehave("did_request_paste_from_clipboard_for_testing"sv, "not a test"sv);
        return;
    }
    view().paste_from_clipboard(Web::Clipboard::PasteMode::AllMimeTypes);
}

void WebContentPage::did_request_spell_check(u64 request_id, Utf16String text)
{
    view().did_request_spell_check({}, *this, request_id, move(text));
}

void WebContentPage::did_request_writing_suggestion(u64 request_id, Utf16String text, u32 caret_offset)
{
    view().did_request_writing_suggestion({}, *this, request_id, move(text), caret_offset);
}

void WebContentPage::did_get_translation_language_sample(u64 request_id, Web::TranslationLanguageSample sample)
{
    view().page_translation().did_get_language_sample({}, request_id, move(sample));
}

void WebContentPage::did_request_translation(Web::TranslationUnit unit)
{
    view().page_translation().did_request_translation({}, *this, move(unit));
}

void WebContentPage::did_request_set_system_focus(bool has_system_focus)
{
    if (!may_change_window(*this, "did_request_set_system_focus"sv))
        return;
    traversable().set_has_system_focus(has_system_focus, *this);
}

void WebContentPage::did_request_set_system_visibility_state(Web::HTML::VisibilityState visibility_state)
{
    if (!may_change_window(*this, "did_request_set_system_visibility_state"sv))
        return;
    view().set_system_visibility_state(visibility_state);
}

// https://html.spec.whatwg.org/multipage/browsing-the-web.html#navigate
// NB: initiatorOriginSnapshot is sourceDocument's origin. The process names sourceDocument's relevant settings object as
//     the fetch client, an environment that a process hosts, and the UI process takes the origin from it. Without a
//     sourceDocument, the process gives a new opaque origin, which no document may hold yet.
// The origin of the environment a navigation names as its fetch client, from the process asking, which hosts it.
static Optional<URL::Origin> initiator_origin_snapshot(URL::Origin const& given_origin, Web::HTML::NavigationSourceSnapshot const& source_snapshot_params, WebContentClient& hosting_client)
{
    if (!source_snapshot_params.fetch_client.has_value()) {
        if (!given_origin.is_opaque() || CanonicalTraversable::is_origin_held_by_a_document(given_origin))
            return {};
        return given_origin;
    }
    auto source_settings = hosting_client.hosted_environment(source_snapshot_params.fetch_client->id);
    if (!source_settings.has_value())
        return {};
    return source_settings->origin();
}

void WebContentPage::did_request_navigation_start(Web::HTML::CrossProcessId navigable_id, Web::NavigationTarget target, URL::URL url, Utf16String navigation_id, Optional<Web::HTML::NavigationStartRequest> start_request)
{
    CanonicalNavigable* target_navigable = &traversable();
    if (target == Web::NavigationTarget::IFrame) {
        auto child_frame = traversable().top_level_traversable().find(navigable_id);
        target_navigable = child_frame.has_value() ? &*child_frame : nullptr;
    }

    // https://html.spec.whatwg.org/multipage/browsing-the-web.html#navigate
    // 18. If navigable's ongoing navigation is "traversal", then:
    //     2. Return.
    // NB: The page ran this step against the ongoing navigation it knew of, which the traversal queue can have set to
    //     "traversal" since.
    auto navigation_is_blocked_by_history_traversal = target_navigable
        && target_navigable->ongoing_navigation().has<CanonicalNavigable::Traversal>();
    Optional<URL::Origin> initiator_origin;
    if (start_request.has_value())
        initiator_origin = initiator_origin_snapshot(start_request->initiator_origin, start_request->source_snapshot_params, client());
    if (!target_navigable
        || target_navigable->id() != navigable_id
        || !traversable().hosts(*target_navigable, *this)
        || (start_request.has_value() && start_request->navigable_id != navigable_id)
        || (start_request.has_value() && !initiator_origin.has_value())
        || navigation_is_blocked_by_history_traversal) {
        async_cancel_navigation_params_creation(navigable_id, navigation_id);
        return;
    }
    // NB: Population takes the start request's URL, so it must be the URL this check and the admission record name.
    if (start_request.has_value() && start_request->url != url) {
        client().did_misbehave("did_request_navigation_start"sv, "start request names another URL"sv);
        return;
    }
    if (start_request.has_value() && url.scheme() == "file"sv && !may_navigate_to_a_local_file(client())) {
        async_cancel_navigation_params_creation(navigable_id, navigation_id);
        return;
    }
    if (start_request.has_value()
        && ((url.scheme() == "about"sv && !may_web_content_navigate_to_an_about_url(url, client()))
            || (url.scheme() == "data"sv && target_navigable->is_top_level_traversable() && !client().hosted_web_ui().has_value() && !may_web_content_open_a_data_url_in_a_tab(url)))) {
        async_cancel_navigation_params_creation(navigable_id, navigation_id);
        refuse_navigation_from_web_content(*target_navigable, url, navigation_id);
        return;
    }
    // A link the user follows out of an installed web app's scope opens in the browser, and the app stays on its page.
    // NB: The renderer itself does not know its app's scope, so the UI process tells the two apart here.
    if (start_request.has_value() && target_navigable->is_top_level_traversable() && url.scheme().is_one_of("http"sv, "https"sv)
        && start_request->user_involvement == Web::HTML::UserNavigationInvolvement::Activation && displays_tab()) {
        if (auto const& scope = view().web_app_scope(); scope.has_value()
            && (!url.origin().is_same_origin(scope->origin()) || !url.serialize_path().starts_with(scope->serialize_path()))) {
            async_cancel_navigation_params_creation(navigable_id, navigation_id);
            Application::the().open_url_outside_web_app(url);
            return;
        }
    }
    if (start_request.has_value())
        start_request->initiator_origin = initiator_origin.release_value();

    if (!start_request.has_value()) {
        if (url.scheme() != "javascript"sv) {
            client().did_misbehave("did_request_navigation_start"sv, "navigation without a start request is not to a javascript: URL"sv);
            return;
        }
        target_navigable->begin_evaluating_javascript_url(url, navigation_id, *this);
        return;
    }

    auto retry = prepare_navigation_to_retry(*start_request);
    target_navigable->set_ongoing_navigation(CanonicalNavigation::Start {
        .url = move(url),
        .navigation_id = navigation_id,
        .retry = move(retry),
        .sequence_number = target_navigable->top_level_traversable().next_sequence_number(),
        .state = CanonicalNavigation::CheckingIfUnloadingIsCanceled { start_request.release_value() },
        .page = this,
        .local_file_access = client().local_file_access(),
    });
    begin_navigation_unload_check(*target_navigable, navigation_id);
}

// Navigate, step 23.1: checking if unloading is canceled for navigable's active document's inclusive descendant
// navigables. The pages hosting the documents this page, the population worker, does not run their checks first; this
// page's own, with the navigation's bookkeeping, comes last, told whether a prompt was shown.
void WebContentPage::begin_navigation_unload_check(CanonicalNavigable& target_navigable, Utf16String const& navigation_id)
{
    Vector<Web::HTML::CrossProcessId> inclusive_descendants;
    target_navigable.for_each_in_inclusive_subtree([&](CanonicalNavigable const& navigable) {
        inclusive_descendants.append(navigable.id());
        return IterationDecision::Continue;
    });
    (void)target_navigable.top_level_traversable().check_if_unloading_is_canceled(move(inclusive_descendants), {}, {}, *this, Web::HTML::UnloadPromptShown::No,
        [page = NonnullRefPtr<WebContentPage>(*this), navigable_id = target_navigable.id(), navigation_id](Web::HTML::CheckIfUnloadingIsCanceledResult result, Web::HTML::UnloadPromptShown unload_prompt_shown) {
            if (result != Web::HTML::CheckIfUnloadingIsCanceledResult::Continue) {
                // The navigation parked for its population is not coming; the recorded load ends as a failed one.
                page->async_cancel_navigation_params_creation(navigable_id, navigation_id);
                if (page->is_open())
                    page->did_fail_navigation_population(navigable_id, navigation_id);
                return;
            }
            page->async_run_navigation_unload_check(navigable_id, navigation_id, unload_prompt_shown);
        });
}

void WebContentPage::did_complete_navigation_unload_check(Web::HTML::CrossProcessId navigable_id, Utf16String navigation_id)
{
    auto navigable = population_worker_navigable(navigable_id);
    if (!navigable.has_value())
        return;

    auto ongoing_navigation = navigable->navigation_with_id(navigation_id);
    auto* checking = ongoing_navigation ? ongoing_navigation->state.get_pointer<CanonicalNavigation::CheckingIfUnloadingIsCanceled>() : nullptr;
    if (!checking || ongoing_navigation->worker() != this)
        return;

    // The banking window waits for the online checks before it fetches a page: the answer belongs to this navigation,
    // which goes on only once it came, and is stopped by the warning if the page is listed. Without an answer the risk is
    // not settled, so the window shows a warning that offers to check again, and opens the page only if the user asks.
    auto& application = Application::the();
    if (navigable->is_top_level_traversable() && displays_tab() && application.is_banking_profile() && application.online_check_enabled()
        && !m_navigations_checked_online.remove(navigation_id)) {
        auto url = checking->start_request.url;
        NonnullRefPtr page = *this;
        auto found = make_ref_counted<RefCountedFlag>();
        // NB: The warning stands in for the navigation, which ends here, so nothing waits for it any longer.
        auto warn = [page, url, navigable_id, navigation_id](SafeBrowsingMatch match) {
            if (!page->is_open() || !page->displays_tab())
                return;
            page->async_cancel_navigation_params_creation(navigable_id, navigation_id);
            page->did_fail_navigation_population(navigable_id, navigation_id);
            page->view().show_safe_browsing_warning(url, match);
        };
        application.check_url_online(
            url,
            [found, warn](SafeBrowsingMatch match) {
                found->value = true;
                warn(match);
            },
            [page, url, navigable_id, navigation_id, found, warn](bool answered) {
                if (found->value)
                    return;
                if (!answered && url.scheme().is_one_of("http"sv, "https"sv) && !Application::the().is_unverified_allowed(url)) {
                    dbgln("WebContentPage: no online check answered for a page of the banking window; asking the user");
                    warn(SafeBrowsingMatch { SafeBrowsingThreat::Unverified, {}, true });
                    return;
                }
                page->m_navigations_checked_online.set(navigation_id);
                page->did_complete_navigation_unload_check(navigable_id, navigation_id);
            });
        return;
    }

    auto population_request = Web::HTML::create_navigation_population_request(
        move(checking->start_request),
        Application::the().allocate_ui_process_cross_process_id());
    population_request.target_snapshot_params.sandboxing_flags |= navigable->snapshot_target_snapshot_params().sandboxing_flags;

    // A page listed as phishing or malware is not fetched: the tab shows a warning in its place.
    if (navigable->is_top_level_traversable() && displays_tab() && Application::the().safe_browsing_enabled()) {
        auto const& url = population_request.history_entry.url;
        if (auto match = Application::safe_browsing().check(url); match.has_value()) {
            async_cancel_navigation_params_creation(navigable_id, navigation_id);
            did_fail_navigation_population(navigable_id, navigation_id);
            view().show_safe_browsing_warning(url, *match);
            return;
        }
    }

    // NB: The online checks run beside the load, which they stop with the warning if the page is listed. The banking
    //     window asked before the load instead.
    if (navigable->is_top_level_traversable() && displays_tab() && Application::the().online_check_enabled() && !Application::the().is_banking_profile()) {
        auto url = population_request.history_entry.url;
        // The answer belongs to this navigation: it stops the page the navigation committed, or the navigation while it
        // still loads, but no other navigation the tab started meanwhile.
        Application::the().check_url_online(url, [page = NonnullRefPtr<WebContentPage>(*this), url, navigation_id](SafeBrowsingMatch match) {
            if (!page->displays_tab())
                return;
            auto& view = page->view();
            auto pending = view.traversable().uncommitted_navigation();
            if (pending ? pending->navigation_id == navigation_id : view.url() == url)
                view.show_safe_browsing_warning(url, match);
        });
    }

    ongoing_navigation->history_entry = MUST(CanonicalSessionHistoryEntry::create_from_descriptor(Web::HTML::create_session_history_entry_descriptor(population_request.history_entry, 0)));
    // NB: The UI process admitted the navigation, so it reads a file: URL's file itself, with the navigation's local
    //     file access.
    ongoing_navigation->state = CanonicalNavigation::CreatingNavigationParams { NavigationLoader::create(move(population_request), ongoing_navigation->local_file_access) };
    async_create_navigation_params(ongoing_navigation->loader()->request());

    // Requesting navigation params starts the fetch, so a view's top-level population begins its recorded
    // load here.
    if (navigable->is_top_level_traversable()) {
        if (displays_tab())
            begin_top_level_load(ongoing_navigation->loader()->request().history_entry.url);
    }
}

// NB: The renderer asks before it follows a redirect of a top-level page, so the listed page is not even fetched.
WebContentPage::NavigationRedirectCheck WebContentPage::check_navigation_redirect(URL::URL const& url)
{
    auto& application = Application::the();
    if (!displays_tab() || !application.safe_browsing_enabled())
        return {};
    auto match = Application::safe_browsing().check(url);
    if (!match.has_value()) {
        // The banking window asks online services about every address a redirect leads to before it fetches it, as
        // it does for the address the navigation started with.
        return { .stop = false, .check_online = application.is_banking_profile() && application.online_check_enabled() };
    }
    // NB: The warning replaces the navigation once this answer is on its way.
    Core::deferred_invoke([page = NonnullRefPtr { *this }, url, match = *match] {
        if (page->is_open() && page->displays_tab())
            page->view().show_safe_browsing_warning(url, match);
    });
    return { .stop = true, .check_online = false };
}

void WebContentPage::did_request_online_navigation_redirect_check(u64 check_id, URL::URL url)
{
    auto& application = Application::the();
    // NB: Only the banking window waits for these answers; a renderer asking for others gets the redirect followed.
    if (!displays_tab() || !application.is_banking_profile() || !application.online_check_enabled()) {
        client().async_answer_online_navigation_redirect_check(routed_page_id(), check_id, false);
        return;
    }
    NonnullRefPtr page = *this;
    auto found = make_ref_counted<RefCountedFlag>();
    application.check_url_online(
        url,
        [page, url, found](SafeBrowsingMatch match) {
            found->value = true;
            if (page->is_open() && page->displays_tab())
                page->view().show_safe_browsing_warning(url, match);
        },
        [page, url, check_id, found](bool answered) {
            if (!answered && !found->value && url.scheme().is_one_of("http"sv, "https"sv) && !Application::the().is_unverified_allowed(url)) {
                dbgln("WebContentPage: no online check answered for a redirect of the banking window; asking the user");
                found->value = true;
                if (page->is_open() && page->displays_tab())
                    page->view().show_safe_browsing_warning(url, SafeBrowsingMatch { SafeBrowsingThreat::Unverified, {}, true });
            }
            if (page->is_open())
                page->client().async_answer_online_navigation_redirect_check(page->routed_page_id(), check_id, found->value);
        });
}

void WebContentPage::did_finish_navigation_params_creation(Web::HTML::CrossProcessId navigable_id, Utf16String navigation_id, Optional<Web::HTML::NavigationPopulationResult> result)
{
    if (result.has_value() && NavigationLoader::response_body_belongs_to_another_process(*result, client())) {
        client().did_misbehave("did_finish_navigation_params_creation"sv, "response body fetched by another process"sv);
        return;
    }

    auto navigable = population_worker_navigable(navigable_id);
    if (!navigable.has_value()) {
        if (result.has_value())
            NavigationLoader::discard(client(), *result);
        return;
    }

    auto ongoing_navigation = navigable->navigation_with_id(navigation_id);
    auto* creating = ongoing_navigation ? ongoing_navigation->state.get_pointer<CanonicalNavigation::CreatingNavigationParams>() : nullptr;
    if (!creating || ongoing_navigation->worker() != this) {
        if (result.has_value())
            NavigationLoader::discard(client(), *result);
        return;
    }

    if (!result.has_value()) {
        navigable->did_cancel_navigation(navigation_id);
        return;
    }

    // NB: A page that the lists let through may redirect to one they list. Each address the navigation reached is
    //     checked before the page's content is loaded, and a listed one gets the warning in place of the page.
    if (navigable->is_top_level_traversable() && displays_tab() && Application::the().safe_browsing_enabled()) {
        Vector<URL::URL> reached_urls;
        if (result->redirected_url.has_value())
            reached_urls.append(*result->redirected_url);
        if (auto const* navigation_params = result->navigation_params.get_pointer<Web::HTML::NavigationParamsDescriptor>())
            reached_urls.extend(navigation_params->response.url_list);
        for (auto const& url : reached_urls) {
            auto match = Application::safe_browsing().check(url);
            if (!match.has_value())
                continue;
            NavigationLoader::discard(client(), *result);
            did_fail_navigation_population(navigable_id, navigation_id);
            view().show_safe_browsing_warning(url, *match);
            return;
        }
    }

    // NB: Where a redirect led to another host, the online checks ask about that one too, beside the load, as for the
    //     address the navigation started with. The banking window asked before each redirect was followed.
    if (navigable->is_top_level_traversable() && displays_tab() && Application::the().online_check_enabled() && !Application::the().is_banking_profile()
        && result->redirected_url.has_value() && (!ongoing_navigation->history_entry || result->redirected_url->host() != ongoing_navigation->history_entry->url.host())) {
        auto url = *result->redirected_url;
        Application::the().check_url_online(url, [page = NonnullRefPtr<WebContentPage>(*this), url, navigation_id](SafeBrowsingMatch match) {
            if (!page->displays_tab())
                return;
            auto& view = page->view();
            auto pending = view.traversable().uncommitted_navigation();
            if (pending ? pending->navigation_id == navigation_id : view.url() == url)
                view.show_safe_browsing_warning(url, match);
        });
    }

    // Steps 1-4 have produced final navigation params. Keep the pending entry in
    // sync with redirects before choosing the process that will run step 5.
    auto loader = move(creating->loader);
    ongoing_navigation->state = CanonicalNavigation::AcquiringResponseBody { move(loader) };
    NonnullRefPtr acquiring_loader = *ongoing_navigation->loader();
    acquiring_loader->refuse_made_up_local_file_urls(client(), *result);
    acquiring_loader->did_finish_navigation_params_creation(result.release_value());
    if (ongoing_navigation->history_entry->update_from_descriptor(Web::HTML::create_session_history_entry_descriptor(acquiring_loader->request().history_entry, 0)).is_error()) {
        auto rejected_result = acquiring_loader->take_result();
        NavigationLoader::discard(client(), rejected_result);
        navigable->did_cancel_navigation(navigation_id);
        client().did_misbehave("did_finish_navigation_params_creation"sv, "replacement document state forms a cycle"sv);
        return;
    }
    ongoing_navigation->url = ongoing_navigation->history_entry->url;

    acquiring_loader->acquire_response_body(client(), *navigable, [page = NonnullRefPtr<WebContentPage>(*this), navigable_id, navigation_id = move(navigation_id)](bool succeeded) {
        // The page may have closed while the body was fetched; its navigation then has nothing left to finish.
        if (!page->is_open())
            return;
        if (succeeded && page->continue_navigation_population_in_selected_process(navigable_id, navigation_id))
            return;
        if (auto navigable = page->population_worker_navigable(navigable_id); navigable.has_value())
            navigable->did_cancel_navigation(navigation_id);
    });
}

void WebContentPage::did_finish_history_navigation_params_creation(Web::HTML::CrossProcessId operation_id, Web::HTML::CrossProcessId navigable_id, Web::HTML::NavigationPopulationResult result)
{
    if (NavigationLoader::response_body_belongs_to_another_process(result, client())) {
        client().did_misbehave("did_finish_history_navigation_params_creation"sv, "response body fetched by another process"sv);
        return;
    }

    auto& host = this->traversable();
    host.top_level_traversable().did_finish_history_navigation_params_creation(*this, operation_id, navigable_id, move(result));
}

void WebContentPage::did_fail_navigation_population(Web::HTML::CrossProcessId navigable_id, Utf16String navigation_id)
{
    auto navigable = population_worker_navigable(navigable_id);
    if (!navigable.has_value())
        return;

    // The failure must name the admitted transaction, and must come from a process that owns part of its
    // outcome: the population worker (unload check, javascript: evaluation) or the population host.
    auto ongoing_navigation = navigable->navigation_with_id(navigation_id);
    if (!ongoing_navigation
        || ongoing_navigation->is_finalizing()
        || (ongoing_navigation->worker() != this && ongoing_navigation->host() != this)) {
        return;
    }

    // Only a failed population handoff owns the loader's response body.
    if (ongoing_navigation->state.has<CanonicalNavigation::Populating>() && ongoing_navigation->host() == this)
        ongoing_navigation->loader()->reclaim_response_body_after_failed_handoff();

    m_history_recorded_url_for_current_load.clear();
    navigable->did_cancel_navigation(move(navigation_id));
}

void WebContentPage::did_change_hosted_navigable_state(Web::HTML::CrossProcessId navigable_id, Web::HTML::HostedNavigableState state)
{
    // Only the process hosting a navigable's active document speaks for its state.
    auto navigable = hosted_navigable(navigable_id);
    if (!navigable.has_value())
        return;

    // A page standing in for a document the navigable lost, as the page displaying the tab after its process crashed
    // does, does not speak for that document.
    if (!hosts_active_document_of(*navigable))
        return;

    navigable->update_hosted_state(move(state));
}

void WebContentPage::did_set_opener_browsing_context(Web::HTML::CrossProcessId navigable_id, Optional<Web::HTML::CrossProcessId> opener_navigable_id)
{
    // Only the process hosting a navigable's active document speaks for its browsing context.
    auto navigable = hosted_navigable(navigable_id);
    if (!navigable.has_value() || !hosts_active_document_of(*navigable))
        return;
    navigable->did_set_opener_browsing_context(opener_navigable_id);
}

void WebContentPage::did_change_navigable_container_state(Web::HTML::CrossProcessId navigable_id, Web::HTML::ReplicatedContainerState state)
{
    auto navigable = traversable().find(navigable_id);
    if (!navigable.has_value() || !holds_container_of(*navigable, "did_change_navigable_container_state"sv))
        return;
    navigable->update_container_state(move(state));
}

void WebContentPage::did_update_frame_stats_displayed(Web::HTML::CrossProcessId frame_id, bool displayed)
{
    if (!Core::StatsLog::the())
        return;
    auto child_frame = traversable().find(frame_id);
    if (!child_frame.has_value() || !holds_container_of(*child_frame, "did_update_frame_stats_displayed"sv))
        return;
    child_frame->set_stats_displayed(displayed);
}

void WebContentPage::did_update_child_frame_viewport(Web::HTML::CrossProcessId frame_id, Web::DevicePixelRect viewport_rect, Web::DevicePixelRect viewport_intersection, double device_pixel_ratio)
{
    auto child_frame = traversable().find(frame_id);
    if (!child_frame.has_value() || !holds_container_of(*child_frame, "did_update_child_frame_viewport"sv))
        return;
    child_frame->set_viewport(viewport_rect, viewport_intersection, device_pixel_ratio);
}

// The page found the pointer over a child frame another process hosts, and hands the event down to that process. The
// view displaying the tab waits for the event until the process it went to finishes it.
void WebContentPage::did_forward_mouse_event_to_child_frame(Web::HTML::CrossProcessId frame_id, Web::MouseEvent event)
{
    auto child_frame = traversable().find(frame_id);
    if (!child_frame.has_value() || !holds_container_of(*child_frame, "did_forward_mouse_event_to_child_frame"sv) || !child_frame->has_remote_host()) {
        did_finish_handling_input_event(event.id, Web::EventResult::Dropped);
        return;
    }

    auto& host = child_frame->remote_host();
    view().did_forward_input_event({}, *this, event.id, host);
    host.async_mouse_event_in_hosted_root(frame_id, move(event));
}

// The page found a pinch over a child frame another process hosts, whose document gets the pinch's ctrl+wheel event.
void WebContentPage::did_forward_pinch_event_to_child_frame(Web::HTML::CrossProcessId frame_id, Web::PinchEvent event)
{
    auto child_frame = traversable().find(frame_id);
    if (!child_frame.has_value() || !holds_container_of(*child_frame, "did_forward_pinch_event_to_child_frame"sv) || !child_frame->has_remote_host()) {
        did_finish_handling_input_event(event.id, Web::EventResult::Dropped);
        return;
    }

    auto& host = child_frame->remote_host();
    view().did_forward_pinch_event({}, *this, event, host);
    // NB: The frame has yet to dispatch the event, whatever the page that forwards it claims.
    event.wheel_event_was_dispatched = false;
    host.async_pinch_event_in_hosted_root(frame_id, event);
}

void WebContentPage::did_destroy_child_frame(Web::HTML::CrossProcessId frame_id)
{
    auto child_frame = traversable().find(frame_id);
    if (!child_frame.has_value() || !holds_container_of(*child_frame, "did_destroy_child_frame"sv))
        return;
    traversable().remove(*child_frame);
}

Messages::WebContentClient::DidStartDownloadWithoutRequestResponse WebContentPage::did_start_download_without_request(URL::URL url, ByteString suggested_filename, Optional<u64> total_size)
{
    auto destination = choose_download_destination_or_report_error(url, suggested_filename);
    if (!destination.has_value())
        return { Optional<u64> {} };

    auto& file_downloader = Application::the().file_downloader();
    auto download_id = file_downloader.start_download(client().is_private(), url, destination.release_value(), total_size);
    if (!is_download_in_progress(file_downloader, download_id))
        return { Optional<u64> {} };

    m_renderer_owned_downloads.set(download_id);

    file_downloader.set_cancel_callback(download_id, [page = NonnullRefPtr<WebContentPage>(*this), download_id] {
        if (!page->is_open())
            return;
        page->m_renderer_owned_downloads.remove(download_id);
        page->async_cancel_download(download_id);
    });

    Application::the().ask_where_to_save_download_if_wanted(download_id);
    return { download_id };
}

Messages::WebContentClient::DidStartDownloadResponse WebContentPage::did_start_download(Web::HTML::CrossProcessId navigable_id, Optional<Utf16String> navigation_id, URL::URL url, ByteString suggested_filename, Optional<u64> total_size, HTTP::Cookie::SameSiteContext same_site_context, int request_server_client_id, u64 request_server_request_id, ByteBuffer initial_data, JsonValue network_response)
{
    // A download taking over an in-flight population's response body ends that navigation without a document;
    // the reporting process ends its side when its population output says the download was handled. The body
    // identifiers preserve the original RequestServer transfer lease, so only the process and navigation that
    // received that response may claim it, and only while its population is in flight.
    FileDownloader::ResponseFinished on_response_finished;
    Optional<int> owner_client_id;
    if (auto navigable = traversable().top_level_traversable().find(navigable_id); navigable.has_value()) {
        auto ongoing_navigation = navigation_id.has_value() ? navigable->navigation_with_id(*navigation_id) : nullptr;
        bool names_in_flight_response_body = ongoing_navigation
            && ongoing_navigation->state.has<CanonicalNavigation::Populating>()
            && ongoing_navigation->loader()->response_body_matches(request_server_client_id, request_server_request_id);
        if (names_in_flight_response_body && ongoing_navigation->loader()->response_body_was_handed_to_another_process(client())) {
            client().did_misbehave("did_start_download"sv, "response body handed to another process"sv);
            return { Optional<u64> {} };
        }

        bool owns_navigation = ongoing_navigation
            && ((ongoing_navigation->state.has<CanonicalNavigation::CreatingNavigationParams>() && ongoing_navigation->worker() == this)
                || (ongoing_navigation->state.has<CanonicalNavigation::Populating>() && ongoing_navigation->host() == this));
        // The active host can report a response after navigation is canceled, so BiDi still needs its terminal error.
        if (!owns_navigation && !traversable().hosts(*navigable, *this))
            return { Optional<u64> {} };

        if (auto* bidi = WebDriverBiDi::the();
            bidi && network_response.is_object()) {
            on_response_finished = [weak_bidi = bidi->make_weak_ptr(),
                                       context = WebDriverBiDi::navigable_id(*navigable),
                                       metadata = network_response.as_object()](
                                       u64 decoded_size,
                                       Requests::RequestTimingInfo const* timing,
                                       Optional<StringView> error) {
                if (weak_bidi)
                    weak_bidi->download_response_finished(context, metadata, decoded_size,
                        timing, error);
            };
        }
        if (owns_navigation && names_in_flight_response_body) {
            owner_client_id = ongoing_navigation->loader()->response_body_adopter_client_id();
            navigable->did_cancel_navigation(*navigation_id);
        }
    }
    if (!owner_client_id.has_value()) {
        if (on_response_finished)
            on_response_finished(
                0, nullptr,
                "Navigation response is no longer available for download"sv);
        return { Optional<u64> {} };
    }

    auto destination = choose_download_destination_or_report_error(url, suggested_filename);
    if (!destination.has_value()) {
        if (on_response_finished)
            on_response_finished(0, nullptr,
                "Download destination was not selected"sv);
        return { Optional<u64> {} };
    }

    auto& file_downloader = Application::the().file_downloader();
    auto download_id = file_downloader.adopt_download(client().is_private(), url, destination.release_value(), total_size, same_site_context, request_server_client_id, request_server_request_id, *owner_client_id, initial_data.bytes(),
        move(on_response_finished));
    if (!is_download_in_progress(file_downloader, download_id))
        return { Optional<u64> {} };

    Application::the().ask_where_to_save_download_if_wanted(download_id);
    return { download_id };
}

void WebContentPage::did_receive_download_data(u64 download_id, ByteBuffer data)
{
    if (!m_renderer_owned_downloads.contains(download_id))
        return;

    Application::the().file_downloader().append_download_data(download_id, data.bytes());
}

void WebContentPage::did_finish_download(u64 download_id)
{
    if (!m_renderer_owned_downloads.contains(download_id))
        return;

    m_renderer_owned_downloads.remove(download_id);
    Application::the().file_downloader().finish_download(download_id);
}

void WebContentPage::did_fail_download(u64 download_id, String error)
{
    if (!m_renderer_owned_downloads.contains(download_id))
        return;

    m_renderer_owned_downloads.remove(download_id);
    Application::the().file_downloader().fail_download(download_id, move(error));
}

void WebContentPage::did_finish_loading(Web::HTML::CrossProcessId navigable_id, Web::HTML::CrossProcessId document_id)
{
    // NB: Only the page hosting the active document finishes loading it. A page standing in for a document the
    //     navigable lost, as the page displaying the tab after its process crashed does, finishes loading the stand-in;
    //     that must not surface in the view.
    auto navigable = traversable().find(navigable_id);
    if (!navigable.has_value() || !hosts_active_document_of(*navigable))
        return;

    if (navigable->active_document().id() != document_id)
        return;

    if (navigable->tracked_load_navigation_id() != navigable->active_document_load().navigation_id)
        return;

    // NB: The document a history operation is fetching a replacement for does not finish the operation's load.
    if (navigable->is_top_level_traversable() && traversable().has_unactivated_load())
        return;

    navigable->clear_active_document_load();
    if (!navigable->is_top_level_traversable())
        return;

    if (displays_tab()) {
        auto const& committed_url = view().url();

        // The WebUI channel goes to the process the UI process gave the WebUI's document to, never by a URL a process
        // reports. A page that loads anything else loses its channel.
        if (auto const& web_ui_host = navigable->active_document().web_ui_host(); web_ui_host.has_value() && client().hosted_web_ui() == web_ui_host) {
            if (auto web_ui = WebUI::create(client(), m_id, *web_ui_host); web_ui.is_error()) {
                warnln("Could not create WebUI for {}: {}", committed_url, web_ui.error());
                m_web_ui = nullptr;
            } else {
                m_web_ui = web_ui.release_value();
            }
        } else {
            m_web_ui = nullptr;
        }

        auto title = shows_error_page(view()) ? Optional<String> {} : history_title(view().title(), committed_url);

        dbgln_if(WEBVIEW_HISTORY_DEBUG, "[History] Load finished for page {} at '{}' with title '{}'",
            m_id,
            committed_url,
            title.has_value() ? title->bytes_as_string_view() : "<none>"sv);

        maybe_record_history_visit_for_current_load(committed_url, title, "load finish"sv);
        if (title.has_value())
            view().did_change_visited_page_title(committed_url, *title);

        view().did_finish_navigation();

        if (view().on_load_finish)
            view().on_load_finish(committed_url);

        for (auto const& [id, listener] : view().m_navigation_listeners) {
            if (listener.on_load_finish)
                listener.on_load_finish(committed_url);
        }
    }
}

void WebContentPage::did_change_title(Utf16String title)
{
    if (auto process = WebView::Application::process_manager().find_child(client().child_id()); process.has_value())
        process->set_title(title);

    if (displays_tab()) {
        if (!title.is_empty() && !shows_error_page(view())) {
            auto title_utf8 = title.to_utf8();

            maybe_record_history_visit_for_current_load(view().url(), title_utf8, "title change"sv);
            dbgln_if(WEBVIEW_HISTORY_DEBUG, "[History] Title changed for page {} at '{}' to '{}'",
                m_id,
                view().url(),
                title_utf8);

            view().did_change_visited_page_title(view().url(), title_utf8);
        }

        if (title.is_empty())
            title = Utf16String::from_utf8(view().url().serialize());

        view().set_title({}, title);
    }
}

void WebContentPage::did_request_context_menu(Web::HTML::CrossProcessId local_root_id, Gfx::IntPoint content_position, Web::ContextMenuForInputEventsTarget for_input_events_target, Optional<Utf16String> misspelled_word, Optional<u64> text_fragment_generation_id)
{
    if (auto target = view_position(local_root_id, content_position); target.has_value())
        target->view.did_request_page_context_menu({}, *this, target->position, for_input_events_target, move(misspelled_word), text_fragment_generation_id);
}

void WebContentPage::did_request_spelling_menu_action_for_testing(Web::SpellingMenuActionForTesting action, u32 guess_index)
{
    // NB: This activates the tab's own menu actions, so only automation may ask for it.
    if (!WebContentClient::renderers_may_synthesize_input_for_testing()) {
        client().did_misbehave("did_request_spelling_menu_action_for_testing"sv, "not a test"sv);
        return;
    }
    view().activate_spelling_menu_action_for_testing({}, *this, action, guess_index);
}

void WebContentPage::did_request_page_translation_for_testing(String target_language)
{
    // NB: This translates the tab as its menu would, so only automation may ask for it.
    if (!WebContentClient::renderers_may_synthesize_input_for_testing()) {
        client().did_misbehave("did_request_page_translation_for_testing"sv, "not a test"sv);
        return;
    }
    view().page_translation().translate_for_testing({}, move(target_language));
}

void WebContentPage::did_request_link_context_menu(Web::HTML::CrossProcessId local_root_id, Gfx::IntPoint content_position, Web::HTML::PreparedNavigationDescriptor navigation, ByteString, unsigned, Optional<u64> text_fragment_generation_id)
{
    auto verified_navigation = navigation_from_page(client(), move(navigation));
    if (!verified_navigation.has_value())
        return;
    if (auto target = view_position(local_root_id, content_position); target.has_value()) {
        auto may_open_link = may_web_content_open_in_a_tab(verified_navigation->url, client());
        target->view.did_request_link_context_menu({}, target->position, verified_navigation.release_value(), may_open_link, text_fragment_generation_id);
    }
}

void WebContentPage::did_generate_text_fragment_url(u64 request_id, Optional<URL::URL> url)
{
    view().did_generate_text_fragment_url(request_id, move(url));
}

void WebContentPage::did_request_image_context_menu(Web::HTML::CrossProcessId local_root_id, Gfx::IntPoint content_position, Web::HTML::PreparedNavigationDescriptor navigation, ByteString, unsigned, Optional<Gfx::ShareableBitmap> bitmap, Optional<Web::HTML::PreparedNavigationDescriptor> link_navigation, Optional<String> image_mime_type)
{
    auto verified_navigation = navigation_from_page(client(), move(navigation));
    if (!verified_navigation.has_value())
        return;
    // NB: A link the page may not navigate to takes only its own actions out of the menu, the image's stay.
    Optional<Web::HTML::PreparedNavigationDescriptor> verified_link_navigation;
    if (link_navigation.has_value())
        verified_link_navigation = navigation_from_page(client(), link_navigation.release_value());
    if (auto target = view_position(local_root_id, content_position); target.has_value()) {
        auto may_open_image = may_user_open_media_of_web_content_in_a_tab(verified_navigation->url, client());
        auto may_open_link = verified_link_navigation.has_value() && may_web_content_open_in_a_tab(verified_link_navigation->url, client());
        target->view.did_request_image_context_menu({}, target->position, verified_navigation.release_value(), may_open_image, move(bitmap), move(verified_link_navigation), may_open_link, move(image_mime_type));
    }
}

void WebContentPage::did_request_media_context_menu(Web::HTML::CrossProcessId local_root_id, Gfx::IntPoint content_position, ByteString, unsigned, Web::MediaContextMenu menu, Optional<Web::HTML::PreparedNavigationDescriptor> navigation)
{
    Optional<Web::HTML::PreparedNavigationDescriptor> verified_navigation;
    if (navigation.has_value()) {
        verified_navigation = navigation_from_page(client(), navigation.release_value());
        if (!verified_navigation.has_value())
            return;
        // NB: The menu offers to open the media only with a navigation to it.
        if (!may_user_open_media_of_web_content_in_a_tab(verified_navigation->url, client()))
            verified_navigation.clear();
    }
    if (auto target = view_position(local_root_id, content_position); target.has_value())
        target->view.did_request_media_context_menu({}, *this, target->position, move(menu), move(verified_navigation));
}

void WebContentPage::request_source()
{
    m_source_requested = true;
    async_get_source();
}

void WebContentPage::did_get_highlighted_source(String html)
{
    // The browser opens a tab only for the source it asked for.
    if (!exchange(m_source_requested, false))
        return;
    // NB: The source belongs to this page, so the new tab must have its privacy, whichever tab is active by now.
    ViewImplementation* related_view = nullptr;
    if (m_traversable) {
        if (auto view = m_traversable->view(); view.has_value())
            related_view = &view.value();
    }
    if (auto new_tab = Application::the().open_blank_new_tab(Web::HTML::ActivateTab::Yes, related_view); new_tab.has_value()) {
        new_tab->did_start_showing_page_source();
        new_tab->load_html(html);
    }
}

void WebContentPage::did_get_debugger_environments(u64 request_id, Optional<String> error, Vector<DebuggerEnvironment> environments)
{
    if (displays_tab()) {
        auto callback = view().m_pending_debugger_environments_requests.take(request_id);
        if (!callback.has_value()) {
            if (view().m_cancelled_debugger_environments_requests.remove(request_id))
                return;
            client().did_misbehave("did_get_debugger_environments"sv, "unexpected request ID"sv);
            return;
        }
        if (error.has_value())
            (*callback)(Error::from_string_view(error->bytes_as_string_view()));
        else
            (*callback)(move(environments));
    }
}

void WebContentPage::did_evaluate_javascript_in_debugger_frame(u64 request_id, Optional<String> error, DebuggerEvaluationResult result)
{
    if (displays_tab()) {
        auto callback = view().m_pending_debugger_evaluation_requests.take(request_id);
        if (!callback.has_value()) {
            if (view().m_cancelled_debugger_evaluation_requests.remove(request_id))
                return;
            client().did_misbehave("did_evaluate_javascript_in_debugger_frame"sv, "unexpected request ID"sv);
            return;
        }
        if (error.has_value())
            (*callback)(error.release_value());
        else
            (*callback)(move(result));
    }
}

void WebContentPage::did_get_debugger_object_properties(u64 request_id, Optional<String> error, DebuggerObjectProperties properties)
{
    if (displays_tab()) {
        auto callback = view().m_pending_debugger_object_properties_requests.take(request_id);
        if (!callback.has_value()) {
            if (view().m_cancelled_debugger_object_properties_requests.remove(request_id))
                return;
            client().did_misbehave("did_get_debugger_object_properties"sv, "unexpected request ID"sv);
            return;
        }
        if (error.has_value())
            (*callback)(error.release_value());
        else
            (*callback)(move(properties));
    }
}

void WebContentPage::did_get_debugger_source_positions(u64 request_id, Vector<DebuggerSourcePosition> positions)
{
    if (displays_tab()) {
        auto callback = view().m_pending_debugger_source_positions_requests.take(request_id);
        if (!callback.has_value()) {
            if (view().m_cancelled_debugger_source_positions_requests.remove(request_id))
                return;
            client().did_misbehave("did_get_debugger_source_positions"sv, "unexpected request ID"sv);
            return;
        }
        (*callback)(move(positions));
    }
}

// A dialog of an embedded page of another origin names that page's website, not the tab's. Which origin that is, the
// browser knows itself: the renderer only names the frame, and a frame this page does not host counts as unknown.
void WebContentPage::note_javascript_dialog_requester(Optional<Web::HTML::CrossProcessId> navigable_id)
{
    auto navigable = navigable_id.has_value() ? hosted_navigable(*navigable_id) : Optional<CanonicalNavigable&> {};
    if (!navigable.has_value() || !hosts_active_document_of(*navigable)) {
        view().set_javascript_dialog_embedded_origin(URL::Origin::create_opaque());
        return;
    }
    if (navigable->is_top_level_traversable()) {
        view().set_javascript_dialog_embedded_origin({});
        return;
    }
    auto const& origin = navigable->active_document().origin();
    auto const& top_level_origin = navigable->top_level_traversable().active_document().origin();
    if (origin.is_same_origin(top_level_origin))
        view().set_javascript_dialog_embedded_origin({});
    else
        view().set_javascript_dialog_embedded_origin(origin);
}

void WebContentPage::did_request_alert(Utf16String message, Optional<Web::HTML::CrossProcessId> navigable_id)
{
    note_javascript_dialog_requester(navigable_id);
    did_open_dialog(Web::PendingDialog::Alert, message);
    view().did_open_user_prompt({});
    if (view().on_request_alert)
        view().on_request_alert(message);
}

void WebContentPage::did_request_before_unload(String source)
{
    did_open_dialog(Web::PendingDialog::BeforeUnload, {});
    auto weak_traversable = m_traversable;
    auto origin_page_id = id();
    auto close_prompt = [weak_traversable, origin_page_id](bool accepted) {
        if (!weak_traversable)
            return;

        weak_traversable->for_each_hosting_page([&](WebContentPage& page) {
            if (page.id() != origin_page_id)
                page.async_did_open_dialog_in_another_process(Web::PendingDialog::None, Utf16View {});
            else
                page.routed_proxy()->async_before_unload_closed(origin_page_id, accepted);
        });
    };

    if (view().on_request_before_unload) {
        view().on_request_before_unload(source, move(close_prompt));
        return;
    }

    close_prompt(true);
}

void WebContentPage::did_request_confirm(Utf16String message, Optional<Web::HTML::CrossProcessId> navigable_id)
{
    note_javascript_dialog_requester(navigable_id);
    did_open_dialog(Web::PendingDialog::Confirm, message);
    view().did_open_user_prompt({});
    if (view().on_request_confirm)
        view().on_request_confirm(message);
}

void WebContentPage::did_request_prompt(Utf16String message, Utf16String default_, Optional<Web::HTML::CrossProcessId> navigable_id)
{
    note_javascript_dialog_requester(navigable_id);
    did_open_dialog(Web::PendingDialog::Prompt, message);
    view().did_open_user_prompt({});
    if (view().on_request_prompt)
        view().on_request_prompt(message, default_);
}

void WebContentPage::did_change_favicon(Gfx::ShareableBitmap favicon)
{
    if (!favicon.is_valid()) {
        dbgln("DidChangeFavicon: Received invalid favicon");
        return;
    }

    if (displays_tab()) {
        maybe_record_history_visit_for_current_load(view().url(), history_title(view().title(), view().url()), "favicon change"sv);
        view().set_favicon({}, *favicon.bitmap());
    }
}

void WebContentPage::did_request_delete_all_cookies(u64 request_id, URL::URL url)
{
    if (auto access = client().http_cookie_access_for(url); access != WebContentClient::HTTPCookieAccess::Allowed) {
        if (access == WebContentClient::HTTPCookieAccess::Refused)
            client().did_misbehave("did_request_delete_all_cookies"sv, "not running a WebDriver cookie command"sv);
        else
            async_did_delete_all_cookies(request_id);
        return;
    }

    client().session().cookie_jar->delete_all_cookies(url);
    async_did_delete_all_cookies(request_id);
}

Messages::WebContentClient::DidRequestNewWebViewResponse WebContentPage::did_request_new_web_view(Web::HTML::ActivateTab activate_tab, Web::HTML::WebViewHints hints, Web::HTML::CrossProcessId current_navigable_id, Utf16String name, bool no_opener, Optional<URL::URL> current_document_base_url)
{
    // The requesting navigable is one the requesting page hosts. A request naming one it does not is refused before the
    // chrome is asked for a view, so nothing is created for a traversable that never will be.
    auto current_navigable = hosted_navigable(current_navigable_id);
    if (!current_navigable.has_value())
        return { {}, {}, {}, {}, {}, {}, {}, Web::HTML::VisibilityState::Hidden, {} };

    Optional<CanonicalNavigable&> picture_in_picture_navigable;
    if (hints.picture_in_picture_window.has_value()) {
        picture_in_picture_navigable = hosted_navigable(hints.picture_in_picture_window->navigable_id);
        if (!picture_in_picture_navigable.has_value())
            return { {}, {}, {}, {}, {}, {}, {}, Web::HTML::VisibilityState::Hidden, {} };

        // https://w3c.github.io/picture-in-picture/#request-picture-in-picture
        // A window needs and consumes the activation of the user's input, which the renderer checks, unless the document
        // asking for it has one open. A compromised renderer skips that check, so whatever the popup setting, the UI
        // process checks the activation of input it delivered, and the window it opened for the navigable's document.
        if (!PictureInPictureManager::the().document_has_open_window(*picture_in_picture_navigable) && !consume_transient_user_activation())
            return { {}, {}, {}, {}, {}, {}, {}, Web::HTML::VisibilityState::Hidden, {} };
    } else {
        // https://html.spec.whatwg.org/multipage/document-sequences.html#the-rules-for-choosing-a-navigable
        // --> If currentNavigable's active window does not have transient activation and the user agent has been
        //     configured to not show popups
        // NB: The popup blocker runs in the renderer, which a compromised renderer skips, so the UI process checks the
        //     activation of the input it delivered to the page.
        if (Application::the().blocks_pop_ups_for(view().url(), view().session()) && !has_transient_user_activation()) {
            if (displays_tab() && view().has_traversable())
                view().did_block_pop_up({}, view().traversable().session_history().current_entry().document_state->id);
            return { {}, {}, {}, {}, {}, {}, {}, Web::HTML::VisibilityState::Hidden, {} };
        }
    }

    auto root_navigable_id = Application::the().allocate_ui_process_cross_process_id();
    auto document_id = Application::the().allocate_ui_process_cross_process_id();

    // A Picture-in-Picture window is not chosen by web content, so it skips the rules for choosing a navigable.
    auto [traversable, window_type] = picture_in_picture_navigable.has_value()
        ? CanonicalNavigable::ChosenTopLevelTraversable { CanonicalTraversable::create_a_new_top_level_traversable(root_navigable_id, {}, Web::HTML::create_initial_session_history_entry_descriptor(Application::the().allocate_ui_process_cross_process_id(), {}, {}), document_id), Web::HTML::WindowType::NewAndUnrestricted }
        : current_navigable->choose_a_new_top_level_traversable(*this, name, no_opener, move(current_document_base_url), root_navigable_id, document_id);

    auto new_page_id = Application::the().allocate_page_id();
    client().open_page_for_new_top_level_traversable(new_page_id, traversable);

    String window_handle;
    if (picture_in_picture_navigable.has_value()) {
        window_handle = PictureInPictureManager::the().open_window(*this, *picture_in_picture_navigable, traversable, hints.picture_in_picture_window->video_size);
    } else if (view().on_new_web_view) {
        window_handle = view().on_new_web_view(activate_tab, hints, traversable);
    }

    if (!traversable.view().has_value()) {
        client().discard_page_of_undisplayed_top_level_traversable(new_page_id);
        CanonicalTraversable::remove_from_user_agent_top_level_traversable_set(traversable);
        return { {}, {}, {}, {}, {}, {}, {}, Web::HTML::VisibilityState::Hidden, move(window_handle) };
    }
    traversable.represent_group_everywhere();

    auto environment_id = traversable.active_document().relevant_global_object().relevant_settings_object().id();
    Optional<u64> browsing_context_group_id = traversable.active_browsing_context().group()->id();
    return { new_page_id, root_navigable_id, traversable.active_session_history_entry()->descriptor(), move(environment_id), document_id, browsing_context_group_id, window_type, traversable.system_visibility_state(), move(window_handle) };
}

void WebContentPage::did_close_browsing_context()
{
    traversable().remove_page(*this);
    // NB: Before unregistering, so an acknowledged embedded discard closes an otherwise-unused server immediately.
    m_detached_close_pending = false;
    close();
    client().unregister_embedded_page(m_id);

    if (displays_tab()) {
        auto& view = this->view();
        view.did_close_browsing_context({});
        if (view.on_close)
            view.on_close();
    }
}

void WebContentPage::did_complete_close_preflight(u64 request_id, bool approved)
{
    if (displays_tab())
        view().did_complete_close_preflight({}, request_id, approved);
}

void WebContentPage::did_request_select_dropdown(Web::HTML::CrossProcessId local_root_id, Gfx::IntPoint content_position, i32 minimum_width, Vector<Web::HTML::SelectItem> items)
{
    if (auto target = view_position(local_root_id, content_position); target.has_value())
        target->view.did_request_select_dropdown({}, *this, target->position, minimum_width, move(items));
}

void WebContentPage::did_request_primary_paste()
{
    if (!has_transient_user_activation())
        return;
    Application::the().read_clipboard_text(Application::ClipboardType::Selection, [page = NonnullRefPtr { *this }](Utf16String text) {
        if (page->is_open())
            page->async_paste(text);
    });
}

void WebContentPage::did_update_primary_selection(String text)
{
    // The user's selection goes to where a middle click pastes from, which may be a terminal. A page selecting text by
    // itself must not put it there.
    if (!may_synthesize_input(*this) && !view().received_input_that_can_select_lately({}))
        return;
    Application::the().set_clipboard_text(move(text), Application::ClipboardType::Selection);
}

void WebContentPage::did_update_session_history_entry_scroll_restoration_mode(Web::HTML::CrossProcessId navigable_id, Web::HTML::SessionHistoryEntryIdentity entry_identity, Web::HTML::ScrollRestorationMode scroll_restoration_mode)
{
    auto navigable = hosted_navigable(navigable_id);
    if (!navigable.has_value())
        return;
    if (scroll_restoration_mode != Web::HTML::ScrollRestorationMode::Auto
        && scroll_restoration_mode != Web::HTML::ScrollRestorationMode::Manual) {
        client().did_misbehave("did_update_session_history_entry_scroll_restoration_mode"sv, "invalid scroll restoration mode"sv);
        return;
    }
    navigable->top_level_traversable().update_session_history_entry_scroll_restoration_mode(*navigable, entry_identity, scroll_restoration_mode);
}

void WebContentPage::did_request_pinch_event_for_testing(Web::HTML::CrossProcessId local_root_id, Web::PinchEvent event)
{
    // NB: As for a key event for testing, the event is dispatched as the user's own.
    if (!WebContentClient::renderers_may_synthesize_input_for_testing()) {
        client().did_misbehave("did_request_pinch_event_for_testing"sv, "not a test"sv);
        return;
    }

    // The event is relative to the viewport of the local root its page dispatches input to.
    if (auto root = view().traversable().find(local_root_id); root.has_value())
        event.position.translate_by(view().traversable().local_root_offset(*root));
    // Only the compositor sets this, on its way to WebContent.
    event.async_zoom_performed_default_action = false;
    view().enqueue_pinch_event_for_testing({}, event);
}

void WebContentPage::did_request_webdriver_mouse_event(u64 request_id, Web::HTML::CrossProcessId local_root_id, Web::MouseEvent event)
{
    // NB: As for a key event for testing, the event is dispatched as the user's own.
    if (!may_synthesize_input(*this)) {
        client().did_misbehave("did_request_webdriver_mouse_event"sv, "not driven by WebDriver or a test"sv);
        return;
    }

    // NB: The renderer dispatches the event to a local root it hosts, so naming another would aim it at a document of
    //     another page. The renderer reports the viewports of the child navigables it hosts with their parents, so
    //     only a local root's viewport bounds the event below.
    auto root = hosted_navigable(local_root_id);
    if (!root.has_value() || (!root->is_top_level_traversable() && !root->has_remote_host())) {
        client().did_misbehave("did_request_webdriver_mouse_event"sv, "not a local root hosted by the page"sv);
        return;
    }

    // NB: The event enters the tab's input path at its position in the tab, so a position outside the viewport of the
    //     local root would reach whatever the tab shows there. A legitimate one is inside, as WebDriver's actions move
    //     the pointer only within the viewport. The viewport of an isolated iframe may not be known yet.
    auto viewport_size = root->is_top_level_traversable() ? view().viewport_size() : root->viewport_rect().map([](auto const& rect) { return rect.size(); }).value_or({});
    Web::DevicePixelRect viewport { {}, viewport_size };
    if (!viewport.contains(event.position)) {
        // NB: The viewport can shrink while a button is pressed, and the page must still get the button's release, so
        //     it goes to the nearest position in the viewport.
        if (event.type != Web::MouseEvent::Type::MouseUp || viewport.is_empty()) {
            async_did_handle_webdriver_mouse_event(request_id);
            return;
        }
        auto clamped_x = clamp(event.position.x(), viewport.left(), viewport.right() - 1);
        auto clamped_y = clamp(event.position.y(), viewport.top(), viewport.bottom() - 1);
        event.screen_position.translate_by(Web::DevicePixelPoint { clamped_x, clamped_y } - event.position);
        event.position = { clamped_x, clamped_y };
    }

    // The event is relative to the viewport of the local root its page dispatches input to.
    auto offset = view().traversable().local_root_offset(*root);
    event.position.translate_by(offset);
    event.screen_position.translate_by(offset);
    // Only the compositor sets these, on its way to WebContent.
    event.async_scroll_performed_default_action = false;
    event.scrollbar_dragged_by_compositor = {};
    event.wheel_gesture_mark = {};
    auto on_handled = [page = NonnullRefPtr<WebContentPage>(*this), request_id]() {
        page->async_did_handle_webdriver_mouse_event(request_id);
    };
    view().enqueue_webdriver_mouse_event({}, move(event), move(on_handled));
}

void WebContentPage::request_unload_check(Web::HTML::CrossProcessId navigable_id, Web::HTML::CrossProcessId check_id)
{
    auto navigable = hosted_navigable(navigable_id);
    if (!navigable.has_value()) {
        async_unload_check_result(check_id, Web::HTML::CheckIfUnloadingIsCanceledResult::Continue);
        return;
    }
    Vector<Web::HTML::CrossProcessId> inclusive_descendants;
    navigable->for_each_in_inclusive_subtree([&](CanonicalNavigable const& descendant) {
        inclusive_descendants.append(descendant.id());
        return IterationDecision::Continue;
    });
    (void)navigable->top_level_traversable().check_if_unloading_is_canceled(move(inclusive_descendants), {}, {}, {}, Web::HTML::UnloadPromptShown::No,
        [page = NonnullRefPtr<WebContentPage>(*this), check_id](Web::HTML::CheckIfUnloadingIsCanceledResult result, Web::HTML::UnloadPromptShown) {
            page->async_unload_check_result(check_id, result);
        });
}

Messages::WebContentClient::StartWorkerAgentResponse WebContentPage::start_worker_agent(Web::HTML::WorkerAgentStartRequest request)
{
    // A page hosting an isolated iframe's document belongs to its tab's view as much as the view's own page does.
    auto outside_settings = hosted_environment(request.outside_settings.id);
    auto started_agent = WorkerAgentManager::the().start_worker_agent(client(), m_id, outside_settings, move(request));
    return { started_agent.agent_id, move(started_agent.thread_transport), started_agent.is_hosted_in_owner_process };
}

void WebContentPage::register_dedicated_worker(Web::HTML::WorkerAgentStartRequest request, IPC::TransportHandle worker_transport)
{
    auto outside_settings = hosted_environment(request.outside_settings.id);
    WorkerAgentManager::the().register_dedicated_worker(client(), m_id, outside_settings, move(request), move(worker_transport));
}

Messages::WebContentClient::DidRequestStorageUsageResponse WebContentPage::did_request_storage_usage(Web::HTML::EnvironmentId environment_id)
{
    auto canonical_key = canonical_storage_key(environment_id);
    if (!canonical_key.has_value())
        return 0;
    auto& session = client().session();
    auto usage = session.storage_jar->usage(*canonical_key);
    if (session.file_system_store)
        usage += session.file_system_store->usage(*canonical_key);
    return usage;
}

// NB: The storage key is the one the browser process obtains for an environment the page hosts, never one the
//     renderer names, so a renderer only ever reaches the file system of its own documents.
ByteBuffer WebContentPage::file_system_request(u64 owner, Web::HTML::EnvironmentId const& environment_id, ByteBuffer const& request)
{
    auto& session = client().session();
    auto environment = hosted_environment(environment_id);
    auto canonical_key = canonical_storage_key(environment_id);
    if (!environment.has_value() || !canonical_key.has_value() || !session.file_system_store)
        return MUST(ByteBuffer::copy(to_array<u8>({ to_underlying(FileSystemStore::Status::Unavailable) })));
    return session.file_system_store->handle_request(owner, *canonical_key, request, session.storage_jar->usage(*canonical_key));
}

void WebContentPage::did_post_broadcast_channel_message(Web::HTML::PostedBroadcastChannelMessage message)
{
    if (auto settings = hosted_environment(message.environment_id); settings.has_value())
        WorkerAgentManager::the().post_broadcast_channel_message(move(message), *settings, client(), client().is_private());
}

void WebContentPage::did_finish_test(String text)
{
    if (displays_tab() && view().on_test_finish)
        view().on_test_finish(text);
}

void WebContentPage::did_set_test_timeout(double milliseconds)
{
    if (displays_tab() && view().on_set_test_timeout)
        view().on_set_test_timeout(milliseconds);
}

void WebContentPage::did_receive_reference_test_metadata(JsonValue metadata)
{
    if (displays_tab() && view().on_reference_test_metadata)
        view().on_reference_test_metadata(metadata);
}

void WebContentPage::did_simulate_worker_request_server_connection_loss()
{
    VERIFY(Application::web_content_options().is_test_mode == IsTestMode::Yes);
    if (auto result = WorkerAgentManager::the().simulate_request_server_connection_loss_for_testing(client(), m_id); result.is_error()) {
        warnln("Unable to reconnect workers to RequestServer: {}", result.error());
        VERIFY_NOT_REACHED();
    }
}

Messages::WebContentTestClient::DidRequestUiProcessSessionHistoryForTestingResponse WebContentPage::did_request_ui_process_session_history_for_testing()
{
    if (displays_tab())
        return { view().ui_process_session_history_for_testing({}) };
    return { "{}"_string };
}

Messages::WebContentTestClient::DidRequestSiteIsolationProcessTreeForTestingResponse WebContentPage::did_request_site_isolation_process_tree_for_testing()
{
    return { dump_process_tree() };
}

Messages::WebContentTestClient::DidRequestNowPlayingStateForTestingResponse WebContentPage::did_request_now_playing_state_for_testing()
{
    if (!m_traversable)
        return Optional<Web::MediaSession::MediaSessionState> {};
    auto view = m_traversable->view();
    if (!view.has_value())
        return Optional<Web::MediaSession::MediaSessionState> {};
    return Application::the().media_session_coordinator().state_for_view(view->view_id());
}

void WebContentPage::trigger_now_playing_action_for_testing(Web::Bindings::MediaSessionAction action, Optional<double> seek_offset, Optional<double> seek_time, Optional<bool> fast_seek)
{
    if (!m_traversable)
        return;
    if (auto view = m_traversable->view(); view.has_value())
        Application::the().media_session_coordinator().handle_action_for_view(view->view_id(), action, seek_offset, seek_time, fast_seek);
}

Messages::WebContentTestClient::DidRequestTabIsPlayingAudioForTestingResponse WebContentPage::did_request_tab_is_playing_audio_for_testing()
{
    auto view = traversable().view();
    return view.has_value() && view->tab_indicator_visible(TabIndicator::PlayingAudio);
}

Messages::WebContentTestClient::DidRequestTabIsHeardPlayingAudioForTestingResponse WebContentPage::did_request_tab_is_heard_playing_audio_for_testing()
{
    auto view = traversable().view();
    return view.has_value() && view->is_playing_audio();
}

Messages::WebContentTestClient::DidRequestTabIsUsingMicrophoneForTestingResponse WebContentPage::did_request_tab_is_using_microphone_for_testing()
{
    auto view = traversable().view();
    return view.has_value() && view->tab_indicator_visible(TabIndicator::UsingMicrophone);
}

Messages::WebContentTestClient::DidRequestTabIsCapturingAudioForTestingResponse WebContentPage::did_request_tab_is_capturing_audio_for_testing()
{
    auto view = traversable().view();
    return view.has_value() && view->is_capturing_audio();
}

void WebContentPage::report_audio_capture_for_testing(Web::PageId labelled_page_id, bool capturing)
{
    client().report_audio_capture_for_testing(labelled_page_id, capturing);
}

void WebContentPage::retire_picture_in_picture_window_for_testing()
{
    PictureInPictureManager::the().close_window(*this);
}

Messages::WebContentTestClient::DidRequestTabAudibilityTransitionsForTestingResponse WebContentPage::did_request_tab_audibility_transitions_for_testing()
{
    auto view = traversable().view();
    return view.has_value() ? view->playing_audio_indicator_transitions() : Vector<bool> {};
}

void WebContentPage::did_request_close_tab_for_testing()
{
    if (displays_tab())
        view().close_tab_for_testing();
}

void WebContentPage::did_request_crash_of_remote_frame_processes_for_testing()
{
    traversable().for_each_in_subtree([](CanonicalNavigable& child_frame) {
        if (child_frame.has_remote_host())
            child_frame.remote_host().async_debug_request("crash-current-page"sv, ""sv);
        return IterationDecision::Continue;
    });
}

// The tab's Stop and Reload buttons.
void WebContentPage::did_request_stop_loading_for_testing()
{
    if (displays_tab())
        view().stop_loading();
}

void WebContentPage::did_request_reload_for_testing(bool bypass_cache)
{
    if (displays_tab())
        view().reload(bypass_cache ? BypassCache::Yes : BypassCache::No);
}

// The tab's Back and Forward buttons, which traverse the history with no source document.
void WebContentPage::did_request_traverse_history_by_delta_for_testing(i32 delta)
{
    if (displays_tab())
        view().traverse_the_history_by_delta(delta);
}

void WebContentPage::reset_state_for_testing()
{
    auto* client = routed_connection();
    if (!client || !client->test_connection())
        return;
    client->transport().flush();
    client->test_connection()->async_reset_state_for_testing(m_id);
}

void WebContentPage::did_reset_state_for_testing(Web::HTML::SessionHistoryEntryDescriptor active_entry)
{
    if (displays_tab())
        view().did_reset_state_for_testing({}, move(active_entry));
}

void WebContentPage::reset_gamepad_access_for_testing()
{
    GamepadManager::the().reset_access_for_testing(*this);
}

Messages::WebContentTestClient::DidRequestCaptureSessionHistorySnapshotForTestingResponse WebContentPage::did_request_capture_session_history_snapshot_for_testing()
{
    if (displays_tab())
        return { view().capture_session_history_snapshot_for_testing({}) };
    return { false };
}

Messages::WebContentTestClient::DidRequestRestoreSessionHistorySnapshotForTestingResponse WebContentPage::did_request_restore_session_history_snapshot_for_testing()
{
    if (displays_tab())
        return { view().restore_captured_session_history_snapshot_for_testing({}) };
    return { false };
}

Messages::WebContentTestClient::DidRequestRecordReportedSessionHistoryForTestingResponse WebContentPage::did_request_record_reported_session_history_for_testing()
{
    if (!displays_tab())
        return { false };
    view().record_reported_session_history_for_testing({});
    return { true };
}

// A document populated for a navigable is one the browser process created for it, and has not made active yet.
Messages::WebContentTestClient::DidRequestHasPopulatedDocumentForTestingResponse WebContentPage::did_request_has_populated_document_for_testing(Web::HTML::CrossProcessId navigable_id) const
{
    auto navigable = traversable().top_level_traversable().find(navigable_id);
    if (!navigable.has_value())
        return false;
    bool has_populated_document = false;
    navigable->for_each_populated_document_state([&](auto const&) {
        has_populated_document = true;
    });
    return has_populated_document;
}

Messages::WebContentTestClient::DidRequestReportedSessionHistoryForTestingResponse WebContentPage::did_request_reported_session_history_for_testing()
{
    if (displays_tab())
        return { view().reported_session_history_for_testing({}) };
    return { "{}"_string };
}

// https://w3c.github.io/FileAPI/#add-an-entry
Messages::WebContentClient::DidAddBlobUrlEntryResponse WebContentPage::did_add_blob_url_entry(Web::HTML::EnvironmentId environment_id, Utf16String url, Web::FileAPI::SerializedBlobURLEntry entry)
{
    // 3. Let entry be a new blob URL entry consisting of object and the current settings object.
    auto environment = hosted_environment(environment_id);
    if (!environment.has_value())
        return URL::BlobURLEntry::Token { 0 };
    entry.origin = environment->origin();

    // 4. Set store[url] to entry.
    // NB: A document created from the URL in another process reads local files under the root of the content that
    //     added the entry, or of its process when that has just one.
    Optional<LocalFileRoot> root_of_adder;
    if (auto document = document_with_hosted_environment(environment_id); document.has_value() && document->local_file_root().has_value())
        root_of_adder = document->local_file_root();
    else if (client().local_file_roots().size() == 1)
        root_of_adder = client().local_file_roots().first();
    return client().session().blob_url_store->add_entry(move(url), move(entry), WeakPtr<WebContentClient> { client() }, move(root_of_adder));
}

// https://w3c.github.io/FileAPI/#dfn-revokeObjectURL
void WebContentPage::did_remove_blob_url_entries(Web::HTML::EnvironmentId environment_id, Vector<Utf16String> urls)
{
    auto environment = hosted_environment(environment_id);
    if (!environment.has_value())
        return;
    client().session().blob_url_store->remove_entries(urls, environment->origin(), WeakPtr<WebContentClient> { client() });
}

Optional<bool> WebContentPage::hosted_environment_is_cross_origin_isolated(Web::HTML::EnvironmentId const& environment_id) const
{
    auto document = document_with_hosted_environment(environment_id);
    if (!document.has_value())
        return {};
    return document->relevant_global_object().agent().agent_cluster_cross_origin_isolation_mode() != Web::HTML::CrossOriginIsolationMode::None;
}

Optional<bool> WebContentPage::hosted_environment_has_cross_site_ancestor(Web::HTML::EnvironmentId const& environment_id) const
{
    auto is_of_environment = [&](CanonicalDocument const& document) {
        return document.relevant_global_object().relevant_settings_object().id() == environment_id;
    };

    Optional<bool> result;
    traversable().for_each_in_inclusive_subtree([&](CanonicalNavigable const& navigable) {
        if (traversable().hosts(navigable, *this) && is_of_environment(navigable.active_document())) {
            result = navigable.active_document_has_cross_site_ancestor();
            return IterationDecision::Break;
        }

        // NB: A document being populated has a cross-site ancestor if its navigable's parent's active document has one,
        //     or is of another site.
        navigable.for_each_populated_document_state([&](CanonicalDocumentState const& document_state) {
            auto const& document = *document_state.populated_document->document;
            if (result.has_value() || document.host() != this || !is_of_environment(document))
                return;
            auto const* parent = navigable.parent();
            result = parent && (parent->active_document_has_cross_site_ancestor() || !parent->active_document().origin().is_same_site(document.origin()));
        });
        return result.has_value() ? IterationDecision::Break : IterationDecision::Continue;
    });
    return result;
}

// Script reaches cookies through an environment the page hosts, and only those of that environment's origin. This is
// the environment's cookie partition context, or nothing if the page hosts no such environment, or if the environment's
// top-level document has an opaque origin and so is a third-party context of no site, which has no cookies.
static Optional<HTTP::Cookie::PartitionContext> cookie_partition_context_for(WebContentPage const& page, Optional<Web::HTML::EnvironmentId> const& environment_id, URL::URL const& url)
{
    if (!environment_id.has_value())
        return {};

    auto environment = page.hosted_environment(*environment_id);
    if (!environment.has_value() || !environment->may_use_cookies_of(url))
        return {};

    auto top_level_site = network_isolation_top_level_site(*environment);
    if (!top_level_site.has_value())
        return {};

    return HTTP::Cookie::PartitionContext {
        .top_level_site = top_level_site.release_value(),
        .has_cross_site_ancestor = page.hosted_environment_has_cross_site_ancestor(*environment_id).value_or(true),
    };
}

void WebContentPage::did_set_cookie(Optional<Web::HTML::EnvironmentId> environment_id, URL::URL url, HTTP::Cookie::ParsedCookie cookie, HTTP::Cookie::Source source)
{
    // NB: Only WebDriver sets cookies like HTTP does, for the top-level documents it drives.
    if (source == HTTP::Cookie::Source::Http) {
        if (auto access = client().http_cookie_access_for(url); access != WebContentClient::HTTPCookieAccess::Allowed) {
            if (access == WebContentClient::HTTPCookieAccess::Refused)
                client().did_misbehave("did_set_cookie"sv, "HTTP cookie source"sv);
            return;
        }
        client().session().cookie_jar->set_cookie(url, cookie, source, {}, HTTP::Cookie::SameSiteContext::same_site());
        return;
    }

    auto partition_context = cookie_partition_context_for(*this, environment_id, url);
    if (!partition_context.has_value())
        return;

    client().session().cookie_jar->set_cookie(url, cookie, source, partition_context, HTTP::Cookie::non_http_same_site_context(*partition_context));
}

Messages::WebContentClient::DidRequestAllCookiesCookiestoreResponse WebContentPage::did_request_all_cookies_cookiestore(Web::HTML::EnvironmentId const& environment_id, URL::URL url)
{
    auto partition_context = cookie_partition_context_for(*this, environment_id, url);
    if (!partition_context.has_value())
        return Vector<HTTP::Cookie::Cookie> {};

    return client().session().cookie_jar->get_all_cookies_cookiestore(url, partition_context, HTTP::Cookie::non_http_same_site_context(*partition_context));
}

Messages::WebContentClient::DidRequestCookieResponse WebContentPage::did_request_cookie(Optional<Web::HTML::EnvironmentId> const& environment_id, URL::URL url, HTTP::Cookie::Source source)
{
    // NB: Only WebDriver reads cookies like HTTP does, for the top-level documents it drives.
    Optional<HTTP::Cookie::PartitionContext> partition_context;
    auto same_site_context = HTTP::Cookie::SameSiteContext::same_site();
    if (source == HTTP::Cookie::Source::NonHttp) {
        partition_context = cookie_partition_context_for(*this, environment_id, url);
        if (!partition_context.has_value())
            return HTTP::Cookie::VersionedCookie {};
        same_site_context = HTTP::Cookie::non_http_same_site_context(*partition_context);
    }

    HTTP::Cookie::VersionedCookie cookie;
    cookie.cookie = client().session().cookie_jar->get_cookie(url, source, partition_context, same_site_context);
    if (source == HTTP::Cookie::Source::NonHttp)
        cookie.cookie_version = view().document_cookie_version(url);
    return cookie;
}

}
