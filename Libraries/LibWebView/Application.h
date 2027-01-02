/*
 * Copyright (c) 2024, Andrew Kaster <akaster@serenityos.org>
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/ByteBuffer.h>
#include <AK/ByteString.h>
#include <AK/Function.h>
#include <AK/HashTable.h>
#include <AK/JsonArray.h>
#include <AK/JsonValue.h>
#include <AK/LexicalPath.h>
#include <AK/NonnullRawPtr.h>
#include <AK/Optional.h>
#include <AK/Variant.h>
#include <LibCompositing/Forward.h>
#include <LibCompositing/Types.h>
#include <LibCore/AnonymousBuffer.h>
#include <LibCore/EventLoop.h>
#include <LibCore/Forward.h>
#include <LibCore/GeolocationProvider.h>
#include <LibCore/ImmutableSharedBuffer.h>
#include <LibCore/Timer.h>
#include <LibDatabase/Forward.h>
#include <LibDevTools/DevToolsDelegate.h>
#include <LibDevTools/Forward.h>
#include <LibGfx/GpuDeviceIdentity.h>
#include <LibGfx/Point.h>
#include <LibGfx/Size.h>
#include <LibIPC/Forward.h>
#include <LibMain/Main.h>
#include <LibRequests/Forward.h>
#include <LibThreading/Forward.h>
#include <LibURL/URL.h>
#include <LibWebCommon/CSS/PreferredColorScheme.h>
#include <LibWebCommon/CSS/PreferredContrast.h>
#include <LibWebCommon/CSS/PreferredMotion.h>
#include <LibWebCommon/Clipboard/SystemClipboard.h>
#include <LibWebCommon/HTML/ActivateTab.h>
#include <LibWebCommon/HTML/CrossProcessId.h>
#include <LibWebCommon/HTML/PreparedNavigationDescriptor.h>
#include <LibWebCommon/HTML/ReplicatedNavigableState.h>
#include <LibWebCommon/HTML/SessionHistoryEntryDescriptor.h>
#include <LibWebCommon/HTML/VisibilityState.h>
#include <LibWebCommon/Loader/NavigatorCompatibilityMode.h>
#include <LibWebCommon/Loader/UserAgent.h>
#include <LibWebCommon/Page/InputEvent.h>
#include <LibWebCommon/Page/PageId.h>
#include <LibWebCommon/WebDriver/Response.h>
#include <LibHTTP/ClearSiteData.h>
#include <LibWebView/BlobURLStore.h>
#include <LibWebView/BrowserProcess.h>
#include <LibWebView/BrowsingSession.h>
#include <LibWebView/DownloadHistoryStore.h>
#include <LibWebView/DownloadStore.h>
#include <LibWebView/ExternalURLHandler.h>
#include <LibWebView/FileDownloader.h>
#include <LibWebView/Forward.h>
#include <LibWebView/DownloadDirectory.h>
#include <LibWebView/LocalFileRoot.h>
#include <LibWebView/MediaSessionCoordinator.h>
#include <LibWebView/Options.h>
#include <LibWebView/PlatformFeatureDecisions.h>
#include <LibWebView/Process.h>
#include <LibWebView/ProcessManager.h>
#include <LibWebView/Profile.h>
#include <LibWebView/ProfileManager.h>
#include <LibWebView/PasskeyStore.h>
#include <LibWebView/PasswordStore.h>
#include <LibWebView/ReadingList.h>
#include <LibWebView/SafeBrowsing.h>
#include <LibWebView/Settings.h>
#include <LibWebView/StorageJar.h>
#include <LibWebView/WebDriverSessionConfig.h>
#include <RequestServer/SiteBinding.h>

#if defined(AK_OS_MACOS)
#    include <LibIPC/TransportBootstrapMach.h>
#endif

namespace Compositing {

struct KeyEvent;
struct MouseEvent;
struct PinchEvent;

}

namespace WebView {

struct ApplicationSettingsObserver;
struct ApplicationPermissionManagerObserver;

class WEBVIEW_API Application : public DevTools::DevToolsDelegate {
    AK_MAKE_NONCOPYABLE(Application);

public:
    AK_ALLOC_WITH_KMALLOC;

    virtual ~Application();

    ErrorOr<int> execute();

    static Application& the() { return *s_the; }
    static bool is_initialized() { return s_the != nullptr; }

    static Settings& settings() { return *the().m_settings; }
    static ReadingList& reading_list() { return *the().m_reading_list; }
    static PasskeyStore& passkey_store() { return *the().m_passkey_store; }
    static PasswordStore& password_store() { return *the().m_password_store; }
    static WebAppStore& web_app_store() { return *the().m_web_app_store; }
    static PushService& push_service() { return *the().m_push_service; }
    static ExtensionStore& extension_store() { return *the().m_extension_store; }
    static ExtensionHost& extension_host() { return *the().m_extension_host; }
    static bool has_extension_host() { return s_the && s_the->m_extension_host; }
    static ExtensionNetRequest& extension_net_request() { return *the().m_extension_net_request; }
    static bool has_extension_net_request() { return s_the && s_the->m_extension_net_request; }
    // The UI hears that the buttons of extensions in the toolbar changed.
    virtual void extension_toolbar_changed() { }
    // The page in an extension's popup has this size, which the popup takes, as Chrome's grows to fit its page.
    virtual void extension_popup_did_measure(u64, int, int) { }
    void extensions_changed();
    void extension_net_request_rules_changed();
    void send_extension_net_request_rules(WebContentClient&) const;
    // Hands a push message to the service worker of the scope, through a page of its origin. False if none is open.
    static bool deliver_push_message(URL::URL const& scope, Optional<ByteBuffer> data);
    static AddressStore& address_store() { return *the().m_address_store; }
    static SyncService& sync_service() { return *the().m_sync_service; }

    // The master password seals the keys of the passkeys and passwords where the user set one. Until it is entered,
    // they are locked.
    static MasterPassword& master_password() { return *the().m_master_password; }
    bool secrets_are_locked() const { return m_password_store->profile_key().is_locked() || m_passkey_store->profile_key().is_locked(); }
    ErrorOr<bool> unlock_secrets(StringView master_password);
    // Each use of the passwords or passkeys keeps them unlocked for the minutes the settings name, after which a profile
    // with a master password locks them again.
    void note_secrets_used();
    void note_blocked_request();
    void lock_secrets();
    // When the passwords lock again unless they are used, if a master password protects them and they are unlocked;
    // none while they stay unlocked until the browser closes.
    Optional<UnixDateTime> secrets_unlocked_until() const { return m_secrets_unlocked_until; }
    bool secrets_are_unlocked_by_master_password() const { return m_master_password->is_set() && !secrets_are_locked(); }
    Function<void()> on_secrets_lock_changed;
    // The system confirms the user, and the key of the master password, kept in the system keyring while the user
    // allows it, opens the passwords. The master password works as well, always.
    ErrorOr<void> set_unlock_with_system(bool);
    void unlock_secrets_with_system(Function<void(bool unlocked)>);
    ErrorOr<void> set_master_password(StringView master_password);
    ErrorOr<void> remove_master_password();

    // Protection from phishing and malware pages, with lists kept on this device.
    static SafeBrowsing& safe_browsing() { return *the().m_safe_browsing; }
    bool safe_browsing_enabled() const { return m_safe_browsing_enabled; }
    void set_safe_browsing_enabled(bool);
    Vector<String> reported_phishing_hosts() const;
    void report_phishing_host(String host);
    void forget_reported_phishing_host(StringView host);
    void start_safe_browsing_update(bool forced = false);
    Optional<UnixDateTime> safe_browsing_last_update() const;
    bool safe_browsing_update_in_progress() const { return m_safe_browsing_update_request; }

    // How the lists of the last update fared, one by one, for the settings to show while and after they load.
    struct SafeBrowsingFeedStatus {
        enum class State : u8 {
            Waiting,
            Loading,
            Updated,
            AlreadyCurrent,
            Failed,
        };
        StringView identifier;
        StringView name;
        State state { State::Waiting };
        size_t entries { 0 };
        Optional<UnixDateTime> updated_at;
        String error;
    };
    Vector<SafeBrowsingFeedStatus> const& safe_browsing_update_run() const { return m_safe_browsing_run; }

    // How the filter lists of the last update the user asked for fared, the same way.
    struct ContentBlockerListStatus {
        String identifier;
        String name;
        SafeBrowsingFeedStatus::State state { SafeBrowsingFeedStatus::State::Waiting };
        size_t rules { 0 };
        Optional<UnixDateTime> updated_at;
        String error;
    };
    Vector<ContentBlockerListStatus> const& content_blocker_update_run() const { return m_content_blocker_run; }
    // The optional check with Google Safe Browsing, which only learns 4-byte prefixes of hashes of the page's addresses.
    // It needs the user's own API key, which is kept in the system keystore where there is one.
    bool google_safe_browsing_enabled() const { return m_safe_browsing_enabled && m_google_safe_browsing_key.has_value(); }
    // Whether a key is kept, and whether it outlives this run in the system keystore. The key itself never leaves.
    bool has_google_safe_browsing_key() const { return m_google_safe_browsing_key.has_value(); }
    bool google_safe_browsing_key_kept() const { return m_google_safe_browsing_key_kept; }
    void set_google_safe_browsing_key(Optional<String>);
    // The finished callback says whether Google answered, after any match was reported.
    void check_url_with_google_safe_browsing(URL::URL const&, Function<void(SafeBrowsingMatch)> on_match, Function<void(bool answered)> on_finished = {});
    // The check of a page's host with the threat blocking of Quad9, which needs no key: only the host goes out, over
    // DNS over HTTPS, to a resolver that keeps no IP addresses. It is on unless the user turns it off.
    bool reputation_check_setting() const { return m_reputation_check_enabled; }
    bool reputation_check_enabled() const;
    void set_reputation_check_enabled(bool);
    void check_url_with_quad9(URL::URL const&, Function<void(SafeBrowsingMatch)> on_match, Function<void(bool answered)> on_finished = {});
    // Pages of the banking window the user chose to open although no online check could answer, until the browser quits.
    void allow_unverified_until_quit(String host) { m_unverified_allowed_hosts.set(move(host)); }
    bool is_unverified_allowed(URL::URL const& url) const { return url.host().has_value() && m_unverified_allowed_hosts.contains(MUST(String::from_utf8(url.serialized_host()))); }
    // Whether pages are checked online at all, with Quad9 or with Google Safe Browsing.
    bool online_check_enabled() const { return reputation_check_enabled() || google_safe_browsing_enabled(); }
    // Asks every online check there is at once. A match is reported once; the finished callback comes after all of
    // them, and says whether any answered.
    void check_url_online(URL::URL const&, Function<void(SafeBrowsingMatch)> on_match, Function<void(bool answered)> on_finished = {});
    // When the oldest list was updated, and whether the lists are still those that came with the browser.
    Optional<UnixDateTime> safe_browsing_oldest_update() const;
    bool safe_browsing_lists_from_snapshot() const { return m_safe_browsing_lists_from_snapshot; }
    // How a view with no user to ask, as in headless mode, answers passkey prompts: WebDriver tests choose an account.
    // Without a choice it declines.
    Optional<u32> passkey_prompt_answer_for_testing() const { return m_passkey_prompt_answer_for_testing; }
    void set_passkey_prompt_answer_for_testing(Optional<u32> choice) { m_passkey_prompt_answer_for_testing = choice; }
    PasswordPromptAnswer password_prompt_answer_for_testing() const { return m_password_prompt_answer_for_testing; }
    void set_password_prompt_answer_for_testing(PasswordPromptAnswer answer) { m_password_prompt_answer_for_testing = move(answer); }
    static Profile const& profile() { return *the().m_profile; }
    bool has_profile() const { return m_profile.has_value(); }
    static LocalFileGrantPolicy const& local_file_grant_policy() { return the().m_local_file_grant_policy; }
    BrowserProcess& browser_process() { return *m_browser_process; }
    bool should_exit_after_profile_coordination() const { return m_should_exit_after_profile_coordination; }
    // Whether the process exits because a browser is running for the profile, but does not take what we were asked to
    // open.
    bool browser_is_unresponsive() const { return m_browser_is_unresponsive; }

    static BrowserOptions const& browser_options() { return the().m_browser_options; }
    static RequestServerOptions const& request_server_options() { return the().m_request_server_options; }
    static WebContentOptions& web_content_options() { return the().m_web_content_options; }

    SpellChecker* spell_checker() { return m_spell_checker.ptr(); }

    // Going through history, the application can have a reason to keep what was typed to reach a page.

    void set_spell_checker(OwnPtr<SpellChecker>);

    Translator* translator() { return m_translator.ptr(); }
    void set_translator(OwnPtr<Translator>);
    MicrophoneAuthorizer& microphone_authorizer();
    CameraProvider& camera_provider();
    DefaultBrowser& default_browser();
    static FontService& font_service() { return *the().m_font_service; }
    static FontServiceHost& font_service_host() { return *the().m_font_service_host; }
    JsonValue const& site_compatibility_data() const { return m_site_compatibility_data; }
    bool blocks_pop_ups() const { return m_blocks_pop_ups; }
    // Whether a pop-up the page at the URL asks for without the user's input is blocked, by the choice for its host.
    bool blocks_pop_ups_for(URL::URL const&, BrowsingSession const&) const;
    void apply_pop_up_setting();
    ErrorOr<void> reload_site_compatibility_data();

    bool claim_cpu_profiler(ProcessType);
    void set_cpu_profiler_process(Core::Process, OwnPtr<Core::File> control_socket);

    virtual Optional<String> system_font_family() const { return {}; }
    virtual Optional<String> ui_font_family() const { return {}; }
    // The browser's own pages, such as about:settings, are part of its interface, so they follow the interface theme
    // rather than the website color scheme.
    virtual Web::CSS::PreferredColorScheme interface_color_scheme() const;

    static RequestServerManager& request_server_manager() { return *the().m_request_server_manager; }
    static ImageDecoderManager& image_decoder_manager() { return *the().m_image_decoder_manager; }
    // The UI process's own client of the session's RequestServer with no site.
    static ErrorOr<NonnullRefPtr<Requests::RequestClient>> request_server_client(IsPrivate = IsPrivate::No);
    // The control connection of the default session's RequestServer with no site.
    static Requests::RequestControlClient& request_server_control_client();

    virtual bool supports_system_menu_bar() const { return false; }
    virtual bool supports_vertical_tabs() const { return false; }
    virtual bool supports_private_browsing_windows() const { return false; }
    virtual bool supports_client_side_window_decorations() const { return false; }
    virtual bool supports_picture_in_picture() const;

    // Returns true if the platform sends momentum scroll events after a touchpad flick.
    // If it does not, the compositor makes the fling.
    virtual bool platform_reports_scroll_momentum() const { return true; }
    // Returns true if a touchpad may pull a scroller past the edges of its scroll range, from where it springs back.
    // This needs the platform to say when the fingers lift from the touchpad, or the scroller would stay stretched.
    virtual bool platform_scrolls_elastically() const { return false; }
    // Returns true if a press on a scrollbar track beside the thumb jumps to that spot, rather than paging toward it.
    virtual bool platform_scrollbar_track_press_jumps() const { return false; }
    // Tells the compositor of a change to what platform_scrollbar_track_press_jumps() returns.
    void platform_scrollbar_track_press_behavior_changed();
    // Returns true if the platform's settings ask for less motion, which pages see while the motion preference is Auto.
    virtual bool platform_prefers_reduced_motion() const { return false; }
    // Tells every page of a change to what platform_prefers_reduced_motion() returns.
    void platform_motion_preference_changed();
    // Returns true if the platform's settings ask for more contrast, which pages see while the contrast preference is Auto.
    virtual bool platform_prefers_more_contrast() const { return false; }
    // Tells every page of a change to what platform_prefers_more_contrast() returns.
    void platform_contrast_preference_changed();
    // The languages the user prefers, as the platform lists them (BCP 47 tags, most preferred first).
    virtual Vector<String> platform_preferred_languages() const { return {}; }
    // The GPU the platform presents on, which the compositor paints on too, so that it can share its frames without a copy.
    virtual Optional<Gfx::GpuDeviceIdentity> platform_presentation_gpu_device() const { return {}; }
    // The DRM format modifiers the platform can present frames in that are shared from that GPU, or empty if it does
    // not say.
    virtual Vector<u64> platform_presentation_drm_format_modifiers() const { return {}; }

    virtual OwnPtr<PictureInPictureWindow> create_picture_in_picture_window(WebContentPage& requesting_page, CanonicalTraversable&, Gfx::IntSize video_size);

    // The platform's notification support; the NotificationManager asks once, the first time a page shows one.
    virtual NonnullOwnPtr<NotificationBackend> create_notification_backend();
    // A click on a notification brought its page's tab into focus (the page's click handler didn't cancel it).
    virtual void focus_page_from_notification(WebContentPage&) { }
    // A click on a notification whose page is gone: Open the URL in a new foreground tab of that window, if it's
    // still open, or of the active window.
    virtual void open_url_in_new_tab_from_notification(URL::URL const&, [[maybe_unused]] Web::PageId originating_page, CanonicalTraversable*, IsPrivate) { }

    void appearance_changed(Badge<ApplicationSettingsObserver>);
    void tab_settings_changed(Badge<ApplicationSettingsObserver>);
    // The certificates the user trusts for good are trusted by the ordinary session's RequestServers.
    void apply_permanently_trusted_certificates();
    void languages_changed(Badge<ApplicationSettingsObserver>);

    // The spoofing choices in effect: what every page and worker reports from its navigator.
    String user_agent_string() const;
    Web::NavigatorCompatibilityMode navigator_compatibility_mode() const;

    void background_networking_settings_changed(Badge<ApplicationSettingsObserver>);

    // True unless the user has turned location off, or there's no way to find it.
    bool sites_can_ask_for_location() const;
    Core::GeolocationAuthorization geolocation_authorization();
    // The process that finds the location may only learn after the start which source it has (the Hub learns it from
    // the UI). What sites may ask, and what their pages were told, is worked out again then.
    void location_source_changed();
    void own_location_changed();

    void permission_settings_changed(Badge<ApplicationSettingsObserver>);
    void permissions_changed(Badge<ApplicationPermissionManagerObserver>, PermissionManager const&);

    bool content_blocking_enabled() const;
    bool reject_cookie_banners() const;
    bool has_content_blocking_rules() const;
    void apply_content_blocking_policy(WebContentPage&);

    // HTTPS-Only Mode, and the sites the user chose to load over HTTP until Ladybird quits.
    bool https_only_mode_enabled() const;
    StringView default_user_agent_for_settings() const;
    // Private windows load pages only over HTTPS too, as they promise to leave as little trace as they can.
    bool https_only_mode_enabled_for(IsPrivate is_private) const { return https_only_mode_enabled() || is_private == IsPrivate::Yes; }
    bool is_banking_profile() const;
    Optional<ProfileManager> profile_manager() const;
    // The settings ask the interface to open a window with another profile, and to move the folders of a deleted one
    // to the system's trash.
    virtual void open_profile(StringView) const { }
    virtual void move_profile_folders_to_trash(Vector<ByteString> const&) const { }
    // A link the user follows in the banking window to a site other than the user's banks opens in a normal window.
    virtual void open_url_outside_banking(URL::URL const&) const { }
    // Opens the URL in a window of the browser, for a link the user followed out of a web app's window.
    virtual void open_url_outside_web_app(URL::URL const&) const { }
    // Opens an installed web app in its window, and lets go of the launcher of one the user uninstalled.
    virtual void open_web_app(String const&) const { }
    virtual void did_uninstall_web_app(String const&) const { }
    Vector<String> https_only_exempt_hosts() const { return m_https_only_exempt_hosts.values(); }
    void add_https_only_exemption(String host);
    void apply_https_only_policy(WebContentPage&);
    void content_blocker_settings_changed(Badge<ApplicationSettingsObserver>);

    bool content_blocker_list_update_in_progress() const;
    void update_content_blocker_lists(Badge<SettingsUI>);
    void download_content_blocker_list_if_needed(Badge<Application, SettingsUI>, StringView identifier);
    ErrorOr<void> import_local_content_blocker_list(String name, String contents);
    void remove_content_blocker_list(Badge<SettingsUI>, StringView identifier);
    Optional<UnixDateTime> content_blocker_list_last_updated_at(StringView identifier) const;

    static BrowsingSession& default_session() { return *the().m_default_session; }

    static NonnullRefPtr<BrowsingSession> session_for_new_view(IsPrivate);

    // Whether the windows and tabs of this run are kept for the next one. A headless run, a browser that WebDriver drives,
    // and one that logs process statistics never join a browser already running on their profile, so they keep none.
    bool persists_sessions() const { return m_persists_sessions; }

    // A RequestServer client uses the cookies of the browsing session it was created for, whatever RequestServer says.
    void did_connect_request_server_client(int client_id, BrowsingSession&, RequestServer::SiteBinding);
    void did_disconnect_request_server_client(int client_id);
    // Installs what every RequestServer asks the UI process for: cookies, and where to put the HSTS policies and
    // cookies of responses.
    void configure_request_server_control_client(Requests::RequestControlClient&);
    RefPtr<BrowsingSession> session_for_request_server_client(int client_id) const;
    Vector<int> request_server_client_ids_for_testing(BrowsingSession const&) const;

    // NB: Null once that session has ended, so a closed private tab is not offered back afterwards.

    static ProcessManager& process_manager() { return *the().m_process_manager; }
#if defined(AK_OS_WINDOWS)
    static IPC::HandleBrokerServer& handle_broker_server() { return *the().m_handle_broker_server; }
#endif

#if defined(AK_OS_MACOS)
    static IPC::TransportBootstrapMachServer& transport_bootstrap_server() { return the().m_transport_bootstrap_server; }
    void set_browser_process_transport_handler(Function<void(NonnullOwnPtr<IPC::Transport>)> handler);
#endif

    ErrorOr<Core::GeolocationProvider::RequestId, Core::GeolocationError> request_geolocation_position(Core::GeolocationProvider::SuccessCallback on_success, Core::GeolocationProvider::ErrorCallback on_error);
    void cancel_geolocation_position_request(Core::GeolocationProvider::RequestId);
    ErrorOr<Core::GeolocationProvider::WatchId, Core::GeolocationError> start_watching_geolocation_position(Core::GeolocationProvider::SuccessCallback on_success, Core::GeolocationProvider::ErrorCallback on_error);
    void stop_watching_geolocation_position(Core::GeolocationProvider::WatchId);

    TabProcesses tab_processes() const;
    bool tabs_may_share_processes() const;
    ErrorOr<NonnullRefPtr<WebContentPage>> open_page_for_new_tab(IsPrivate);
    // A hidden page whose only document is an empty one of the origin, which runs the origin's service worker for a push
    // message while no page of the website is open.
    ErrorOr<NonnullRefPtr<WebContentPage>> open_page_for_push_host(URL::Origin const&);
    bool is_push_host_page(WebContentPage const&) const;
    void deliver_push_message_through_host(URL::URL const& scope, Optional<ByteBuffer> data);
    struct ChildFrameWebContentProcess {
        NonnullRefPtr<WebContentClient> client;
        Web::PageId page_id { 0 };
    };
    // For what may share a process with no page. It ends once nothing keeps it.
    ErrorOr<NonnullRefPtr<WebContentClient>> launch_web_content_process_without_page(BrowsingSession&);
    // A process that is already up, to host the next document of an existing tab. Null if there is none, and the caller
    // launches one. The caller discards the process's initial page once the process hosts a page of the tab.
    RefPtr<WebContentClient> take_spare_web_content_process_for_navigation(IsPrivate);
    ErrorOr<ChildFrameWebContentProcess> launch_child_frame_web_content_process(IsPrivate, Vector<Web::HTML::RemoteNavigableDescriptor> remote_navigables, Web::HTML::CrossProcessId root_navigable_id, Web::HTML::SessionHistoryEntryDescriptor initial_history_entry, Web::HTML::VisibilityState system_visibility_state);

    MediaSessionCoordinator& media_session_coordinator() { return m_media_session_coordinator; }
    virtual OwnPtr<MediaSessionPlatformBackend> create_media_session_platform_backend();
    void set_media_session_platform_backend(OwnPtr<MediaSessionPlatformBackend>);

    Web::PageId allocate_page_id();
    Web::HTML::CrossProcessIdAllocator allocate_cross_process_id_allocator();
    Web::HTML::CrossProcessId allocate_ui_process_cross_process_id();

    // A private download that is still running when the user closes the last private window finishes, and goes from
    // the list then; one the user starts the private session anew for is canceled.
    enum class RunningPrivateDownloads : u8 {
        Cancel,
        Finish,
    };
    void reset_private_browsing_session(RunningPrivateDownloads = RunningPrivateDownloads::Cancel);

    virtual void notify_webdriver_window_created(String const& handle);
    // Runs a command of a WebDriver test on the browser's own interface (see the browser-ui-command extension).
    virtual void run_browser_ui_test_command(String const& window_handle, JsonValue payload, Function<void(Web::WebDriver::Response)> on_complete);
    void notify_webdriver_window_closed(String const& handle);
    void webdriver_browser_connection_died(Badge<WebDriverBrowserConnection>);
    void push_webdriver_session_config(ViewImplementation&);
    void push_webdriver_session_config(WebContentPage&);
    void update_webdriver_session_config(Badge<WebDriverBrowserConnection>, Function<void(WebDriverSessionConfig&)> update);
    Optional<u64> webdriver_page_load_timeout() const;
    void complete_webdriver_content_command(u64 command_id, Web::WebDriver::Response);
    bool is_driven_by_webdriver() const { return m_browser_options.webdriver_browser_endpoint.has_value(); }

    Web::CompositorContextId allocate_compositor_context_id();
    ErrorOr<void> connect_web_content_to_compositor(WebContentClient&);
    // Hands the Compositor its end of a video presentation channel for the renderer. False if the renderer has no
    // Compositor connection to pair it with.
    bool connect_video_presentation_to_compositor(WebContentClient&, IPC::TransportHandle compositor_end);
    ErrorOr<IPC::TransportHandle> connect_new_compositor_canvas_client();
    // Counts the Compositor processes that were launched, so that a client can tell which one it is connected to.
    u64 compositor_generation() const { return m_compositor_generation; }
    void register_compositor_context(WebContentClient&, Web::CompositorContextId, Optional<Web::PageId> page_id);
    ErrorOr<void> try_register_compositor_context(WebContentClient&, Web::CompositorContextId, Optional<Web::PageId> page_id);
    void update_compositor_viewport(Web::CompositorContextId, Gfx::IntSize viewport_size, double device_pixel_ratio, Compositing::WindowResizingInProgress = Compositing::WindowResizingInProgress::No);
    void update_compositor_ui_overlays(Web::CompositorContextId, Compositing::UIOverlays const&);
    void update_compositor_high_dynamic_range_surfaces();
    void update_compositor_display_metadata(Web::CompositorContextId, Optional<u64> display_id, double refresh_rate);
    void update_compositor_context_visibility(Web::CompositorContextId, Web::HTML::VisibilityState);
    void update_compositor_context_presents_from_cpu_memory(Web::CompositorContextId, bool);
    void update_compositor_context_scales_frames_to_fit(Web::CompositorContextId, bool);

    struct RemoteLayer {
        u64 id { 0 };
        Compositing::RemoteLayerHostHandle host_handle;
    };
    // None where the Compositor offers no remote layers, or is gone.
    Optional<RemoteLayer> create_remote_layer();
    void destroy_remote_layer(u64 remote_layer_id);
    void show_context_in_remote_layer(u64 remote_layer_id, Optional<Web::CompositorContextId>);
    void set_remote_layer_fit(u64 remote_layer_id, Optional<Gfx::IntSize> fit_within);
    void begin_synchronized_resize(u64 remote_layer_id, u64 token);
    void await_synchronized_resize_frame(u64 remote_layer_id, u64 token, Gfx::IntSize);
    void commit_synchronized_resize(u64 remote_layer_id, u64 token);
    void take_frame_snapshot(Web::CompositorContextId, Function<void(Optional<Gfx::ShareableBitmap>)>);
    bool handle_and_dispatch_key_event_in_compositor(Web::CompositorContextId, Web::KeyEvent const&, bool allow_keyboard_scroll);
    bool handle_and_dispatch_pinch_event_in_compositor(Web::CompositorContextId, Web::PinchEvent const&);
    bool handle_and_dispatch_mouse_event_in_compositor(Web::CompositorContextId, Web::MouseEvent const&);
    void notify_compositor_presented_bitmap_ready_to_paint(Web::CompositorContextId, i32 bitmap_id);

    Function<void()> on_compositor_process_death;

    virtual Optional<ViewImplementation&> active_web_view() const { return {}; }
    virtual Optional<ViewImplementation&> activate_tab_with_url(URL::URL const&, URL::ExcludeFragment) const { return {}; }

    virtual Optional<ViewImplementation&> open_blank_new_tab(Web::HTML::ActivateTab, ViewImplementation const* = nullptr) const { return {}; }
    virtual void open_url_in_new_tab(URL::URL const&, Web::HTML::ActivateTab, ViewImplementation const* source_view = nullptr) const;
    virtual void activate_or_open_tab_with_url(URL::URL const&) const;
    virtual void open_urls_in_new_tabs(ReadonlySpan<URL::URL>) const;
    virtual void open_url_in_new_window(URL::URL const&, IsPrivate) { }
    virtual void open_navigation_in_new_tab(Web::HTML::PreparedNavigationDescriptor, Web::HTML::ActivateTab, ViewImplementation const* source_view = nullptr) const;
    virtual void open_navigation_in_new_window(Web::HTML::PreparedNavigationDescriptor, IsPrivate) { }

    virtual void resolve_external_url_handler(URL::URL const&, ExternalURLHandlerCallback callback) const { callback(nullptr); }

    ChildIdentity add_child_process(Process&&);

    // FIXME: Should these methods be part of Application, instead of deferring to ProcessManager?
#if defined(AK_OS_MACH)
    void set_process_task_name_port(pid_t, Core::MachPort&&);
#endif
    Optional<Process&> find_process(pid_t);

    virtual bool should_capture_web_content_output() const { return false; }

    virtual ErrorOr<LexicalPath> default_path_for_downloaded_file(ByteString const& file) const;
    NonnullRefPtr<Core::Promise<LexicalPath>> path_for_downloaded_file(ByteString const& file) const;

    // The folder downloads go to: the one the user chose, while it is usable, or else the system's downloads folder.
    ByteString download_directory() const;
    // Whether the user chose a folder that is gone or no longer usable, so that downloads go to the system's folder.
    bool chosen_download_directory_is_unavailable() const;
    // Checks the folder the user picked in the browser's folder dialog and keeps it, or says in German what is wrong.
    ErrorOr<void> set_download_directory(StringView directory);
    void reset_download_directory();
    // Asks where a download that has just started goes, if the user wants to be asked: until then it runs on beside
    // the downloads folder.
    void ask_where_to_save_download_if_wanted(u64 download_id);
    // Asks the user for a folder in the browser's folder dialog, starting in the given one.
    virtual void choose_download_folder(ByteString const&, Function<void(Optional<ByteString>)> callback, String const& title = {}) const
    {
        (void)title;
        callback({});
    }

    virtual void display_download_confirmation_dialog(StringView download_name, LexicalPath const& path) const;
    virtual void display_error_dialog(StringView error_message) const;
    // Bookmarks and history taken over from another browser, which the interface keeps; the bookmarks go into a folder
    // of their own.
    virtual void import_browser_data(String folder_title, JsonArray const& bookmarks, JsonArray const& history) const;
    // The sites the user visits most, from the history the interface keeps, as pairs of address and name.
    virtual void request_most_visited_sites(Function<void(Vector<NewTabFavorite>)> callback) const { callback({}); }
    // The bookmarks, which the interface keeps, for a sync with the profile's other devices; nothing without one.
    virtual void request_bookmarks_for_sync(Function<void(Optional<BookmarksForSync>)> callback) const;
    // Replaces the bookmarks with what a sync brought, unless they changed since the given revision.
    virtual void apply_synced_bookmarks(JsonArray const&, u32, Function<void(bool applied)> callback) const { callback(false); }
    // Asks the user for the folder a sync goes into.
    virtual void choose_sync_folder(Function<void(Optional<ByteString>)> callback) const { callback({}); }
#if defined(LADYBIRD_HAS_UPDATE_CHECK)
    virtual void display_update_check_result(UpdateCheckResult const&, UpdateCheckTrigger) { }

    UpdateChecker* update_checker() { return m_update_checker.ptr(); }
#endif

    // FIXME: We should implement UI-agnostic platform APIs to interact with the system clipboard.
    enum class ClipboardType : u8 {
        Text,
        Selection,
    };
    virtual bool supports_clipboard_type(ClipboardType) const;
    virtual Utf16String clipboard_text(ClipboardType = ClipboardType::Text) const;
    virtual void set_clipboard_text(String, ClipboardType = ClipboardType::Text);

    virtual Web::Clipboard::SystemClipboardItem clipboard_item() const { return m_clipboard; }
    // The clipboard can be in another process, so reading it does not have to finish right away.
    virtual void read_clipboard_text(ClipboardType, Function<void(Utf16String)>) const;
    // The favicons the browser keeps for the given hosts, from the history it stored: no request goes out for them. A
    // host it has none for is left out.
    virtual void favicons_for_hosts(Vector<String>, Function<void(HashMap<String, ByteBuffer>)> on_complete) const { on_complete({}); }
    virtual void read_clipboard_item(Function<void(Web::Clipboard::SystemClipboardItem)>) const;
    virtual void insert_clipboard_item(Web::Clipboard::SystemClipboardItem item) { m_clipboard = move(item); }
    void insert_clipboard_entry(Web::Clipboard::SystemClipboardRepresentation);

    struct BrowsingDataSizes {
        u64 cache_size_since_requested_time { 0 };
        u64 total_cache_size { 0 };

        u64 site_data_size_since_requested_time { 0 };
        u64 total_site_data_size { 0 };
    };
    NonnullRefPtr<Core::Promise<BrowsingDataSizes>> estimate_browsing_data_size_accessed_since(UnixDateTime since);

    struct ClearBrowsingDataOptions {
        enum class Delete {
            No,
            Yes,
        };

        UnixDateTime since { UnixDateTime::earliest() };
        Delete delete_cached_files { Delete::No };
        Delete delete_history { Delete::No };
        Delete delete_download_history { Delete::No };
        Delete delete_site_data { Delete::No };
    };
    NonnullRefPtr<Core::Promise<Empty>> clear_browsing_data(ClearBrowsingDataOptions const&);

    // What each site keeps in the default session: cookies and what its origins put in local and session storage.
    struct SiteDataUsage {
        String site;
        size_t cookies { 0 };
        u64 cookie_size { 0 };
        size_t storage_areas { 0 };
        u64 storage_size { 0 };
        Optional<UnixDateTime> last_cookie_access_time {};
    };
    Vector<SiteDataUsage> site_data_usage() const;

    struct SiteDataDeletion {
        size_t deleted_cookies { 0 };
        size_t cleared_storage_areas { 0 };
    };
    // Deletes the cookies and stored data of the site in the session, and what its open documents keep in Cache Storage.
    static SiteDataDeletion delete_site_data(BrowsingSession&, StringView site);
    // https://w3c.github.io/webappsec-clear-site-data/#clear-response
    static void clear_site_data_for_response(BrowsingSession&, URL::URL const&, HTTP::ClearSiteDataTypes);

    // Deletes what the user chose to have deleted when the browser quits (see ClearOnExitSettings): on quitting, and
    // again on the next start, before any page loads, for a run that ended without quitting. The history lives with
    // the UI, which deletes it itself.
    enum class ClearOnExitMoment : u8 {
        Startup,
        Quit,
    };
    void delete_data_chosen_for_exit(ClearOnExitMoment);

    // Options every page runs with, which the user can change while browsing.
    void set_preferred_contrast(Web::CSS::PreferredContrast);
    void set_preferred_motion(Web::CSS::PreferredMotion);
    void set_user_agent_string(String);
    void set_navigator_compatibility_mode(Web::NavigatorCompatibilityMode);
    bool scripting_enabled() const { return m_scripting_enabled; }
    void set_scripting_enabled(bool);
    void set_blocks_pop_ups(bool);
    void set_shows_line_box_borders(bool);
    void set_shows_caret_hit_test_debug_overlay(bool);
    bool shows_compositor_layers() const { return m_shows_compositor_layers; }
    void set_shows_compositor_layers(bool);

    bool devtools_enabled() const { return m_devtools; }
    void dump_cookies() const;
    void crash_compositor_process();
    bool has_compositor_process() const { return m_compositor_client; }

    FileDownloader& file_downloader() { return m_file_downloader; }

    void apply_view_options(Badge<ViewImplementation>, ViewImplementation&, WebContentPage&);

    ErrorOr<void> toggle_devtools_enabled();
    ErrorOr<void> launch_devtools_client();
    void refresh_tab_list();

    Optional<Core::TimeZoneWatcher&> time_zone_watcher();

    // Called by the UI when it turns out it cannot present GPU textures shared by the Compositor
    // (e.g. importing a shared Direct3D texture failed), so the Compositor falls back to
    // CPU-shared backing stores.
    void notify_compositor_gpu_presentation_unavailable();

    // Runs the callback with the GPU that hardware decoders must output to for the Compositor to display their frames,
    // if there is one, as soon as the Compositor has reported it.
    using CompositorGpuDeviceIdentityCallback = Function<void(Optional<Gfx::GpuDeviceIdentity> const&)>;
    void when_compositor_gpu_device_identity_is_known(CompositorGpuDeviceIdentityCallback);

    // Calls back once the features are decided from this launch's probe rather than from cached facts.
    void when_platform_features_are_current(Function<void()>);
    PlatformFeatures::ProcessFeatures platform_features_for(FeatureProcess) const;
    // Whether GPU painting is in the features the Compositor was last launched with. Until the Compositor first launches,
    // it counts as enabled.
    bool compositor_gpu_painting_enabled() const { return m_compositor_gpu_painting_enabled; }
    // Every feature's decision and the facts they were made from, for people to read.
    JsonObject platform_features_report() const;
    // The same as header lines of a report that leaves the machine: the features of one process or of all of them, the
    // GPU, and every fact but the device's identity.
    ByteString describe_platform_features_for_report(Optional<FeatureProcess>) const;

protected:
    explicit Application(Optional<ByteString> ladybird_binary_path = {});

    ErrorOr<void> initialize(Main::Arguments const&);

    virtual void process_did_exit(Process&&, Optional<int> exit_status);

    virtual void create_platform_arguments(Core::ArgsParser&) { }
    virtual void create_platform_options(BrowserOptions&, RequestServerOptions&, WebContentOptions&) { }
    virtual void create_platform_actions() { }
    virtual Core::EventLoop& create_platform_event_loop();
    virtual NonnullOwnPtr<MicrophoneAuthorizer> create_microphone_authorizer();
    virtual NonnullOwnPtr<CameraProvider> create_camera_provider();
    virtual NonnullOwnPtr<DefaultBrowser> create_default_browser();

    virtual bool should_coordinate_browser_process() const { return true; }
    // The process that shows this browser to the user, if that is not this process.
    virtual Optional<pid_t> ui_process_id() const { return {}; }
    virtual bool captures_browser_crashes() const { return false; }
    virtual bool should_use_os_geolocation() const { return true; }

    // Asks the user where to save a file, starting in the given folder.
    virtual NonnullRefPtr<Core::Promise<ByteString>> ask_user_for_download_path(ByteString const& directory, ByteString const& file) const;

    virtual void update_tabs_display() const { }

    // The index of the content blocker rules, which renderers load instead of parsing the rules each time, for an
    // application that has the content blocker. Both are called on another thread.
    virtual Optional<ByteBuffer> build_content_blocker_index(ReadonlyBytes) const { return {}; }
    virtual bool content_blocker_index_is_valid(ReadonlyBytes) const { return false; }

    // The user cleared the history from this time on, so the application's records of it go too.
    virtual void did_clear_history_since(UnixDateTime) const { }

    // A run stopped by SIGINT or SIGTERM ends like a quit, rather than like a crash.
    virtual void quit_for_signal();

    virtual void on_devtools_enabled() const { }
    virtual void on_devtools_disabled() const { }
    virtual void on_compositor_gpu_painting_changed() const { }

    Main::Arguments& arguments() { return m_arguments; }

    bool has_spare_web_content_process() const { return m_spare_web_content_process; }

private:
    ErrorOr<void> create_profile(Optional<StringView> profile_name, Optional<StringView> profile_path, bool temporary_profile);
    void create_mach_port_server(ByteString const& profile_identity);
    void update_website_color_scheme();
    ErrorOr<NonnullRefPtr<WebContentClient>> create_web_content_client(BrowsingSession&, Web::PageId initial_page_id, Optional<Web::HTML::CrossProcessId> navigable_to_adopt = {}, Optional<Web::HTML::CrossProcessId> initial_document_state_id = {}, Vector<Web::HTML::RemoteNavigableDescriptor> remote_navigables = {}, Optional<Web::HTML::SessionHistoryEntryDescriptor> canonical_initial_history_entry = {}, Web::HTML::VisibilityState system_visibility_state = Web::HTML::VisibilityState::Hidden);

    ErrorOr<void> launch_services();
    void launch_spare_web_content_process();
    RefPtr<WebContentClient> take_spare_web_content_process();
    enum class CompositorLaunch {
        Now,
        WhenPlatformFeaturesAreCurrent,
    };
    CompositorLaunch prepare_platform_features();
    JsonArray platform_features_json(Optional<FeatureProcess>) const;
    void system_facts_arrived(SystemFacts const&);
    void reevaluate_platform_features();
    ErrorOr<void> launch_compositor_process();
    void bring_up_compositor_process();
#if defined(AK_OS_WINDOWS)
    bool is_window_of_compositor_process(u64 window_handle);
#endif
    void compositor_reported_gpu_device_identity(Optional<Gfx::GpuDeviceIdentity>);
    void handle_compositor_process_death();
    void recover_compositor_process();
    void relaunch_compositor_process(bool counts_as_crash);
    ErrorOr<void> launch_request_server();
    ErrorOr<void> launch_devtools_server();
    // Returns whether the combined rules changed.
    ErrorOr<bool> load_content_blocker_lists();
    void apply_content_blocker_settings();
    Optional<Core::ImmutableSharedBuffer> load_content_blocker_index(ReadonlyBytes rules_digest) const;
    void prepare_content_blocker_index(ByteBuffer rules);
    void did_build_content_blocker_index(u64 generation, Core::ImmutableSharedBuffer index);
    ByteString content_blocker_index_path() const;
    void rebuild_content_blocker_list_paths();
    static bool is_trusted_content_blocker_list(ContentBlockerList const&);
    ByteString content_blocker_list_path(StringView identifier) const;
    ErrorOr<void> save_content_blocker_list(ByteString const& path, ReadonlyBytes);
    enum class ContentBlockerListUpdateTrigger {
        Automatic,
        UserInitiated,
    };
    void start_content_blocker_list_update(ContentBlockerListUpdateTrigger, Optional<StringView> requested_identifier = {});
    void start_next_content_blocker_list_update();
    void did_receive_content_blocker_list_update_data(ReadonlyBytes);
    void stop_current_content_blocker_list_update_and_continue();
    void finish_current_content_blocker_list_update();
    ErrorOr<NonnullRawPtr<Core::GeolocationProvider>> ensure_geolocation_provider();
    void update_permission_defaults();
    void update_os_location_authorization();
    void schedule_permission_expiry();

    void initialize_page_options();

    WebDriverBrowserConnection* webdriver_browser_connection();

    virtual Vector<DevTools::TabDescription> tab_list() const override;
    virtual Vector<DevTools::CSSProperty> css_property_list() const override;
    virtual void navigate_tab(DevTools::TabDescription const&, String const&) const override;
    virtual void reload_tab(DevTools::TabDescription const&, bool) const override;
    virtual void traverse_the_history_by_delta(DevTools::TabDescription const&, int) const override;
    virtual Vector<HTTP::Cookie::Cookie> cookies(DevTools::TabDescription const&) const override;
    virtual ErrorOr<void> set_cookie(DevTools::TabDescription const&, Optional<HTTP::Cookie::Cookie>, HTTP::Cookie::Cookie) const override;
    virtual void delete_cookies(DevTools::TabDescription const&, Vector<HTTP::Cookie::Cookie>) const override;
    virtual void listen_for_host_cookie_changes(DevTools::TabDescription const&, OnHostCookieChange) const override;
    virtual void stop_listening_for_host_cookie_changes(DevTools::TabDescription const&) const override;
    virtual void inspect_storage(DevTools::TabDescription const&, Web::StorageAPI::StorageEndpointType, OnStorageItemsReceived) const override;
    virtual ErrorOr<Optional<String>> set_storage_item(DevTools::TabDescription const&, Web::StorageAPI::StorageEndpointType, String const&, String const&, String const&) const override;
    virtual ErrorOr<Optional<String>> remove_storage_item(DevTools::TabDescription const&, Web::StorageAPI::StorageEndpointType, String const&, String const&) const override;
    virtual ErrorOr<void> clear_storage(DevTools::TabDescription const&, Web::StorageAPI::StorageEndpointType, String const&) const override;
    virtual u64 add_storage_change_listener(DevTools::TabDescription const&, OnStorageChange) const override;
    virtual void remove_storage_change_listener(DevTools::TabDescription const&, u64) const override;
    virtual void inspect_indexed_database_storage(DevTools::TabDescription const&, OnIndexedDBInspectionComplete) const override;
    virtual void inspect_indexed_database_objects(DevTools::TabDescription const&, String const&, Optional<JsonArray>, JsonObject, OnIndexedDBInspectionComplete) const override;
    virtual void delete_indexed_database(DevTools::TabDescription const&, String const&, String const&, OnIndexedDBInspectionComplete) const override;
    virtual void clear_indexed_database_object_store(DevTools::TabDescription const&, String const&, String const&, OnIndexedDBInspectionComplete) const override;
    virtual void delete_indexed_database_record(DevTools::TabDescription const&, String const&, String const&, OnIndexedDBInspectionComplete) const override;
    virtual u64 add_indexed_database_change_listener(DevTools::TabDescription const&, OnIndexedDatabaseChange) const override;
    virtual void remove_indexed_database_change_listener(DevTools::TabDescription const&, u64) const override;
    virtual void inspect_tab(DevTools::TabDescription const&, OnTabInspectionComplete) const override;
    virtual void inspect_accessibility_tree(DevTools::TabDescription const&, OnAccessibilityTreeInspectionComplete) const override;
    virtual void listen_for_dom_properties(DevTools::TabDescription const&, OnDOMNodePropertiesReceived) const override;
    virtual void stop_listening_for_dom_properties(DevTools::TabDescription const&) const override;
    virtual void inspect_dom_node(DevTools::TabDescription const&, DOMNodeProperties::Type, Web::UniqueNodeID, Optional<Web::CSS::PseudoElement>, JsonObject options = {}) const override;
    virtual void clear_inspected_dom_node(DevTools::TabDescription const&) const override;
    virtual void start_node_picker(DevTools::TabDescription const&, OnNodePickerEvent) const override;
    virtual void stop_node_picker(DevTools::TabDescription const&) const override;
    virtual void clear_node_picker(DevTools::TabDescription const&) const override;
    virtual void inspect_grid_layouts(DevTools::TabDescription const&, Web::UniqueNodeID, OnGridLayoutsReceived) const override;
    virtual void inspect_current_grid(DevTools::TabDescription const&, Web::UniqueNodeID, OnCurrentGridReceived) const override;
    virtual void inspect_current_flexbox(DevTools::TabDescription const&, Web::UniqueNodeID, bool, OnCurrentFlexboxReceived) const override;
    virtual void highlight_dom_node(DevTools::TabDescription const&, Web::UniqueNodeID, Optional<Web::CSS::PseudoElement>) const override;
    virtual void clear_highlighted_dom_node(DevTools::TabDescription const&) const override;
    virtual void highlight_flexbox(DevTools::TabDescription const&, Web::UniqueNodeID, JsonValue) const override;
    virtual void clear_flexbox_highlight(DevTools::TabDescription const&, Web::UniqueNodeID) const override;
    virtual void highlight_grid(DevTools::TabDescription const&, Web::UniqueNodeID, JsonValue) const override;
    virtual void clear_grid_highlight(DevTools::TabDescription const&, Web::UniqueNodeID) const override;
    virtual void listen_for_dom_mutations(DevTools::TabDescription const&, OnDOMMutationReceived) const override;
    virtual void stop_listening_for_dom_mutations(DevTools::TabDescription const&) const override;
    virtual void get_dom_node_inner_html(DevTools::TabDescription const&, Web::UniqueNodeID, OnDOMNodeHTMLReceived) const override;
    virtual void get_dom_node_outer_html(DevTools::TabDescription const&, Web::UniqueNodeID, OnDOMNodeHTMLReceived) const override;
    virtual void set_dom_node_outer_html(DevTools::TabDescription const&, Web::UniqueNodeID, String const&, OnDOMNodeEditComplete) const override;
    virtual void set_dom_node_text(DevTools::TabDescription const&, Web::UniqueNodeID, String const&, OnDOMNodeEditComplete) const override;
    virtual void set_dom_node_tag(DevTools::TabDescription const&, Web::UniqueNodeID, Utf16FlyString const&, OnDOMNodeEditComplete) const override;
    virtual void add_dom_node_attributes(DevTools::TabDescription const&, Web::UniqueNodeID, ReadonlySpan<Attribute>, OnDOMNodeEditComplete) const override;
    virtual void replace_dom_node_attribute(DevTools::TabDescription const&, Web::UniqueNodeID, Utf16FlyString const&, ReadonlySpan<Attribute>, OnDOMNodeEditComplete) const override;
    virtual void create_child_element(DevTools::TabDescription const&, Web::UniqueNodeID, OnDOMNodeEditComplete) const override;
    virtual void insert_dom_node_before(DevTools::TabDescription const&, Web::UniqueNodeID, Web::UniqueNodeID, Optional<Web::UniqueNodeID>, OnDOMNodeEditComplete) const override;
    virtual void clone_dom_node(DevTools::TabDescription const&, Web::UniqueNodeID, OnDOMNodeEditComplete) const override;
    virtual void remove_dom_node(DevTools::TabDescription const&, Web::UniqueNodeID, OnDOMNodeEditComplete) const override;
    virtual void retrieve_style_sheets(DevTools::TabDescription const&, OnStyleSheetsReceived) const override;
    virtual void retrieve_style_sheet_source(DevTools::TabDescription const&, Web::CSS::StyleSheetIdentifier const&) const override;
    virtual void listen_for_style_sheet_sources(DevTools::TabDescription const&, OnStyleSheetSourceReceived) const override;
    virtual void stop_listening_for_style_sheet_sources(DevTools::TabDescription const&) const override;
    virtual void retrieve_sources(DevTools::TabDescription const&, OnSourcesReceived) const override;
    virtual void retrieve_source(DevTools::TabDescription const&, Web::HTML::ScriptRegistryIdentifier, OnSourceReceived) const override;
    virtual void listen_for_sources(DevTools::TabDescription const&, OnSourceAvailable) const override;
    virtual void stop_listening_for_sources(DevTools::TabDescription const&) const override;
    virtual void attach_debugger(DevTools::TabDescription const&, OnDebuggerPaused, OnDebuggerResumed) const override;
    virtual void configure_debugger(DevTools::TabDescription const&, DebuggerConfiguration) const override;
    virtual void detach_debugger(DevTools::TabDescription const&) const override;
    virtual void interrupt_debugger(DevTools::TabDescription const&) const override;
    virtual void resume_debugger(DevTools::TabDescription const&, DebuggerResumeMode) const override;
    virtual void update_debugger_blackboxing(DevTools::TabDescription const&, Utf16String, Vector<DebuggerBlackboxRange>, DebuggerBlackboxingOperation) const override;
    virtual void set_debugger_breakpoint(DevTools::TabDescription const&, DebuggerBreakpointLocation, DebuggerBreakpointOptions, OnDebuggerBreakpointOperationComplete) const override;
    virtual void remove_debugger_breakpoint(DevTools::TabDescription const&, DebuggerBreakpointLocation, OnDebuggerBreakpointOperationComplete) const override;
    virtual void retrieve_debugger_environments(DevTools::TabDescription const&, u64 frame_id, OnDebuggerEnvironmentsReceived) const override;
    virtual void evaluate_javascript_in_debugger_frame(DevTools::TabDescription const&, u64 frame_id, String const&, OnDebuggerEvaluationComplete) const override;
    virtual void retrieve_debugger_object_properties(DevTools::TabDescription const&, u64 object_id, DebuggerObjectScope, OnDebuggerObjectPropertiesReceived) const override;
    virtual void retrieve_debugger_source_positions(DevTools::TabDescription const&, Web::HTML::ScriptRegistryIdentifier, OnDebuggerSourcePositionsReceived) const override;
    virtual void complete_console_input(DevTools::TabDescription const&, String const&, OnConsoleInputCompleted) const override;
    virtual void resolve_dom_node_url(DevTools::TabDescription const&, Optional<Web::UniqueNodeID>, String const&, OnResolvedURLReceived) const override;
    virtual void evaluate_javascript(DevTools::TabDescription const&, String const&, OnScriptEvaluationComplete) const override;
    virtual void listen_for_console_messages(DevTools::TabDescription const&, OnConsoleMessage) const override;
    virtual void stop_listening_for_console_messages(DevTools::TabDescription const&) const override;
    virtual void start_sending_console_output(DevTools::TabDescription const&, bool messages, bool errors) const override;
    virtual void listen_for_network_events(DevTools::TabDescription const&, OnNetworkRequestStarted, OnNetworkResponseHeadersReceived, OnNetworkResponseBodyReceived, OnNetworkRequestFinished) const override;
    virtual void stop_listening_for_network_events(DevTools::TabDescription const&) const override;
    virtual void listen_for_navigation_events(DevTools::TabDescription const&, OnNavigationStarted, OnNavigationFinished) const override;
    virtual void stop_listening_for_navigation_events(DevTools::TabDescription const&) const override;
    virtual void listen_for_inspect_element_requests(DevTools::TabDescription const&, OnInspectElementRequest) const override;
    virtual void stop_listening_for_inspect_element_requests(DevTools::TabDescription const&) const override;
    virtual void did_connect_devtools_client(DevTools::TabDescription const&) const override;
    virtual void did_disconnect_devtools_client(DevTools::TabDescription const&) const override;
    virtual void did_close_devtools_connection() override;

    static Application* s_the;

    Optional<Profile> m_profile;
    LocalFileGrantPolicy m_local_file_grant_policy;
    DownloadDirectoryPolicy m_download_directory_policy;
    OwnPtr<Settings> m_settings;
    OwnPtr<ReadingList> m_reading_list;
    OwnPtr<MasterPassword> m_master_password;
    RefPtr<Core::Timer> m_secrets_lock_timer;
    Optional<UnixDateTime> m_secrets_unlocked_until;
    // NB: The blocked requests are counted for the new tab page in memory and written now and then, not one by one.
    u64 m_unsaved_blocked_requests { 0 };
    RefPtr<Core::Timer> m_blocked_requests_save_timer;
    Optional<ProfileRoots> m_profile_roots;
    bool m_banking_profile_for_testing { false };
    OwnPtr<PasskeyStore> m_passkey_store;
    OwnPtr<PasswordStore> m_password_store;
    OwnPtr<WebAppStore> m_web_app_store;
    OwnPtr<PushService> m_push_service;
    OwnPtr<ExtensionStore> m_extension_store;
    OwnPtr<ExtensionHost> m_extension_host;
    OwnPtr<ExtensionNetRequest> m_extension_net_request;
    OwnPtr<SyncService> m_sync_service;
    struct PushHost {
        OwnPtr<HeadlessWebView> view;
        RefPtr<Core::Timer> close_timer;
    };
    HashMap<String, PushHost> m_push_hosts;
    Optional<Core::AnonymousBuffer> m_push_host_theme;
    OwnPtr<AddressStore> m_address_store;
    Optional<u32> m_passkey_prompt_answer_for_testing;
    PasswordPromptAnswer m_password_prompt_answer_for_testing;

    void load_safe_browsing_state();
    void persist_safe_browsing_state() const;
    void update_next_safe_browsing_feed();
    void finish_safe_browsing_feed_update(bool saved);
    bool take_part_of_safe_browsing_feed();
    ByteString safe_browsing_path(StringView file) const;
    ByteString safe_browsing_index_path(StringView identifier) const;
    void save_safe_browsing_index(StringView identifier) const;
    OwnPtr<SafeBrowsing> m_safe_browsing;
    bool m_safe_browsing_enabled { true };
    HashTable<String> m_reported_phishing_hosts;
    HashMap<String, UnixDateTime> m_safe_browsing_updated_at;
    Vector<StringView> m_pending_safe_browsing_feeds;
    RefPtr<Requests::Request> m_safe_browsing_update_request;
    ByteBuffer m_safe_browsing_update_payload;
    bool m_safe_browsing_update_response_ok { false };
    Vector<SafeBrowsingFeedStatus> m_safe_browsing_run;
    String m_safe_browsing_failure;
    bool m_safe_browsing_feed_unchanged { false };
    URL::URL m_safe_browsing_update_request_url;
    Optional<URL::URL> m_safe_browsing_redirect_url;
    u8 m_safe_browsing_redirect_count { 0 };
    RefPtr<Core::Timer> m_safe_browsing_update_timer;
    RefPtr<Core::Timer> m_certificate_transparency_update_timer;
    RefPtr<Core::Timer> m_crlite_update_timer;

    struct GoogleSafeBrowsingFullHash {
        ByteBuffer hash;
        SafeBrowsingThreat threat;
    };
    struct GoogleSafeBrowsingCacheEntry {
        UnixDateTime expires_at;
        Vector<GoogleSafeBrowsingFullHash> full_hashes;
    };
    void load_google_safe_browsing_key();
    Optional<SafeBrowsingMatch> match_cached_google_safe_browsing_hashes(Vector<ByteBuffer> const& full_hashes) const;
    Optional<String> m_google_safe_browsing_key;
    bool m_google_safe_browsing_key_kept { false };
    bool m_uses_system_keystore { false };
    HashMap<u32, GoogleSafeBrowsingCacheEntry> m_google_safe_browsing_cache;
    HashMap<u64, NonnullRefPtr<Requests::Request>> m_google_safe_browsing_requests;
    u64 m_next_google_safe_browsing_request_id { 1 };
    void seed_safe_browsing_lists_from_snapshot();
    bool m_safe_browsing_lists_from_snapshot { false };
    bool m_reputation_check_enabled { true };
    struct ReputationCacheEntry {
        UnixDateTime expires_at;
        bool blocked { false };
    };
    HashMap<String, ReputationCacheEntry> m_reputation_cache;
    HashMap<u64, NonnullRefPtr<Requests::Request>> m_reputation_requests;
    u64 m_next_reputation_request_id { 1 };
    void ask_quad9(String host, String encoded_query, size_t endpoint_index, Function<void(SafeBrowsingMatch)> on_match, Function<void(bool answered)> on_finished);
    HashTable<String> m_unverified_allowed_hosts;
    bool m_safe_browsing_use_mirror { false };
    // The files of a list with a manifest that are still to come, and the contents of those before.
    Vector<URL::URL> m_safe_browsing_remaining_parts;
    ByteBuffer m_safe_browsing_finished_parts;
    bool m_safe_browsing_asks_for_next_part { false };
    OwnPtr<BrowserProcess> m_browser_process;
    bool m_should_exit_after_profile_coordination { false };
    bool m_browser_is_unresponsive { false };
    OwnPtr<ApplicationSettingsObserver> m_settings_observer;
    OwnPtr<ApplicationPermissionManagerObserver> m_permission_manager_observer;
    RefPtr<Core::Timer> m_permission_expiry_timer;

    MediaSessionCoordinator m_media_session_coordinator;

    Main::Arguments m_arguments;
    OwnPtr<Core::StatsLog> m_stats_log;
    BrowserOptions m_browser_options;
    Optional<Core::Process> m_cpu_profiler_process;
    OwnPtr<Core::File> m_cpu_profiler_control_socket;
    bool m_cpu_profiler_claimed { false };
    Vector<int> m_cpu_profiler_signal_handlers;
    Vector<int> m_session_signal_handlers;
    bool m_saves_in_background { false };
    bool m_persists_sessions { false };
    RequestServerOptions m_request_server_options;
    WebContentOptions m_web_content_options;
    RefPtr<FontService> m_font_service;
    OwnPtr<FontServiceHost> m_font_service_host;
    JsonValue m_site_compatibility_data;
    // What renderers get: the rules, or their index once it is ready.
    Optional<Core::ImmutableSharedBuffer> m_content_blocker_list_buffer;
    // Tells whether a list state changed. Empty if there are no rules.
    Optional<ByteBuffer> m_content_blocker_rules_digest;
    u64 m_content_blocker_index_generation { 0 };
    RefPtr<Threading::Thread> m_content_blocker_index_thread;
    HashTable<String> m_https_only_exempt_hosts;
    RefPtr<Core::Timer> m_content_blocker_list_update_timer;
    ByteString m_instance_data_directory;
#if defined(LADYBIRD_HAS_UPDATE_CHECK)
    OwnPtr<UpdateChecker> m_update_checker;
#endif
    struct PendingContentBlockerListUpdate {
        String identifier;
        String name;
        URL::URL url;
        ByteString path;
        ContentBlockerListUpdateTrigger trigger;
        u8 redirect_count { 0 };
    };
    Vector<ByteString> m_explicit_content_blocker_list_paths;
    // The lists of uBlock Origin, whose rules may use the scriptlets that uBlock Origin allows only for its own lists.
    HashTable<ByteString> m_trusted_content_blocker_list_paths;
    ByteString m_content_blocker_lists_directory;
    Vector<PendingContentBlockerListUpdate> m_pending_content_blocker_list_updates;
    Optional<PendingContentBlockerListUpdate> m_active_content_blocker_list_update;
    ByteBuffer m_content_blocker_list_update_payload;
    bool m_content_blocker_list_update_response_ok { false };
    RefPtr<Requests::Request> m_content_blocker_list_update_request;
    bool m_content_blocker_list_update_cancelled { false };
    bool m_content_blocker_list_update_had_success { false };
    Vector<ContentBlockerListStatus> m_content_blocker_run;
    String m_content_blocker_failure;
    Optional<SafeBrowsingFeedStatus::State> m_content_blocker_outcome;
    size_t m_content_blocker_rules { 0 };

    RefPtr<WebDriverBrowserConnection> m_webdriver_browser_connection;
    bool m_webdriver_browser_connection_failed { false };
    WebDriverSessionConfig m_webdriver_session_config;

    OwnPtr<RequestServerManager> m_request_server_manager;
    OwnPtr<ImageDecoderManager> m_image_decoder_manager;
    RefPtr<CompositorClient> m_compositor_client;
    u64 m_compositor_generation { 0 };
    RefPtr<CompositorPresentationClient> m_compositor_presentation_client;
    u64 m_compositor_presentation_id { 0 };
    // IDs are never reused, so one from before a Compositor restart names no layer of the new process.
    u64 m_next_remote_layer_id { 1 };
    bool m_reported_compositor_gpu_presentation_unavailable { false };
    // The last identity a Compositor reported, which outlives that Compositor until its replacement reports.
    Optional<Optional<Gfx::GpuDeviceIdentity>> m_compositor_gpu_device_identity;
    Vector<CompositorGpuDeviceIdentityCallback> m_callbacks_awaiting_compositor_gpu_device_identity;
    size_t m_compositor_restart_count { 0 };
    // Set when the Browser ends a Compositor to relaunch it with other features, which does not count as a crash.
    bool m_compositor_relaunch_is_planned { false };
    ByteString m_compositor_launched_features;
    bool m_compositor_gpu_painting_enabled { true };

    FeatureOverrides m_feature_overrides;
    HashMap<PlatformFeatures::Feature, String> m_feature_runtime_failures;
    // The facts the decisions were made from, which are the cached ones until the probe reports.
    SystemFacts m_system_facts;
    Optional<PlatformFeatureDecisions> m_platform_feature_decisions;
    OwnPtr<SystemProbeClient> m_system_probe;
    Vector<Function<void()>> m_callbacks_awaiting_current_platform_features;

    enum class CompositorRecoveryState {
        Idle,
        Queued,
        Recovering,
    };
    CompositorRecoveryState m_compositor_recovery_state { CompositorRecoveryState::Idle };

    RefPtr<WebContentClient> m_spare_web_content_process;
    Vector<ByteString> m_spare_web_content_process_arguments;
    RefPtr<Core::Timer> m_spare_web_content_process_timer;
    // Every WebContent client, from its launch until its process exits. A page keeps no hold on its client.
    HashTable<NonnullRefPtr<WebContentClient>> m_web_content_clients;
    bool m_has_queued_task_to_launch_spare_web_content_process { false };
    u64 m_next_page_or_compositor_context_id { 1 };
    u64 m_next_cross_process_id_namespace { 1 };
    Web::HTML::CrossProcessIdAllocator m_ui_process_cross_process_id_allocator;

    // NB: Declared before the stores, as they save what is left when they go.
    OwnPtr<ProfileSavingLock> m_profile_saving_lock;
    OwnPtr<DownloadStore> m_download_store;
    OwnPtr<DownloadHistoryStore> m_download_history_store;
    RefPtr<BrowsingSession> m_default_session;
    WeakPtr<BrowsingSession> m_private_session;
    HashMap<int, WeakPtr<BrowsingSession>> m_request_server_client_sessions;

    // The RequestServer clients of the UI process itself, which may use the cookies of any site.
    HashTable<int> m_unrestricted_request_server_clients;

    // Whether a RequestServer client may use cookies in the given context for a request for url.
    bool request_server_client_may_use_cookies_in(int client_id, URL::URL const&, Optional<HTTP::Cookie::PartitionContext> const&) const;

    OwnPtr<LocationSource> m_geolocation_provider;
    OwnPtr<SpellChecker> m_spell_checker;
    OwnPtr<Translator> m_translator;
    OwnPtr<MicrophoneAuthorizer> m_microphone_authorizer;
    OwnPtr<CameraProvider> m_camera_provider;
    OwnPtr<DefaultBrowser> m_default_browser;
    OwnPtr<Core::TimeZoneWatcher> m_time_zone_watcher;

    Core::EventLoop* m_event_loop { nullptr };
#if defined(AK_OS_WINDOWS)
    OwnPtr<IPC::HandleBrokerServer> m_handle_broker_server;
#endif
    OwnPtr<ProcessManager> m_process_manager;
    OwnPtr<TabDiscarder> m_tab_discarder;

    Web::CSS::PreferredColorScheme m_color_scheme { Web::CSS::PreferredColorScheme::Auto };
    Web::CSS::PreferredContrast m_contrast { Web::CSS::PreferredContrast::Auto };
    Web::CSS::PreferredMotion m_motion { Web::CSS::PreferredMotion::Auto };
    String m_user_agent_string;
    Web::NavigatorCompatibilityMode m_navigator_compatibility_mode { Web::default_navigator_compatibility_mode };
    bool m_scripting_enabled { true };
    bool m_blocks_pop_ups { true };
    bool m_shows_line_box_borders { false };
    bool m_shows_caret_hit_test_debug_overlay { false };
    bool m_shows_compositor_layers { false };

    Web::Clipboard::SystemClipboardItem m_clipboard;

    FileDownloader m_file_downloader;

#if defined(AK_OS_MACOS)
    OwnPtr<IPC::MachBootstrapListener> m_mach_port_server;
    IPC::TransportBootstrapMachServer m_transport_bootstrap_server;
    Function<void(NonnullOwnPtr<IPC::Transport>)> m_on_browser_process_transport;
#endif

    OwnPtr<DevTools::DevToolsServer> m_devtools;
    OwnPtr<DevTools::FirefoxClient> m_devtools_client;

    mutable HashMap<u64, u64> m_navigation_listener_ids;
};

}

#define WEB_VIEW_APPLICATION(ApplicationType)                                                                                                \
public:                                                                                                                                      \
    template<typename... ApplicationArguments>                                                                                               \
    static ErrorOr<NonnullOwnPtr<ApplicationType>> create(Main::Arguments const& arguments, ApplicationArguments&&... application_arguments) \
    {                                                                                                                                        \
        auto app = adopt_own(*new ApplicationType { forward<ApplicationArguments>(application_arguments)... });                              \
        TRY(app->initialize(arguments));                                                                                                     \
        return app;                                                                                                                          \
    }                                                                                                                                        \
                                                                                                                                             \
    static ApplicationType& the()                                                                                                            \
    {                                                                                                                                        \
        return static_cast<ApplicationType&>(WebView::Application::the());                                                                   \
    }                                                                                                                                        \
                                                                                                                                             \
private:
