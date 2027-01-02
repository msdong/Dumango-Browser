/*
 * Copyright (c) 2024, Andrew Kaster <akaster@serenityos.org>
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/Memory.h>
#include <AK/AnyOf.h>
#include <AK/Base64.h>
#include <AK/Checked.h>
#include <AK/Debug.h>
#include <AK/JsonArray.h>
#include <AK/JsonObject.h>
#include <AK/Math.h>
#include <AK/QuickSort.h>
#include <AK/ScopeGuard.h>
#include <AK/StringBuilder.h>
#include <AK/Time.h>
#include <LibCore/AnonymousBuffer.h>
#include <LibCore/ArgsParser.h>
#include <LibCore/Directory.h>
#include <LibCore/Environment.h>
#include <LibCore/File.h>
#include <LibCore/StandardPaths.h>
#include <LibCore/StatsLog.h>
#include <LibCore/System.h>
#include <LibCore/TimeZoneWatcher.h>
#include <LibCore/EventLoop.h>
#include <LibCore/Timer.h>
#include <LibCrypto/Hash/Hash.h>
#include <LibThreading/Thread.h>
#include <LibDatabase/Database.h>
#include <LibDevTools/DevToolsServer.h>
#include <LibDevTools/FirefoxClient.h>
#include <LibDevTools/StorageHelpers.h>
#include <LibFileSystem/FileSystem.h>
#include <LibGfx/SystemTheme.h>
#include <LibHTTP/Cache/CacheMode.h>
#include <LibHTTP/Cookie/IncludeCredentials.h>
#include <LibHTTP/HeaderList.h>
#include <stdlib.h>
#include <string.h>
#include <LibIPC/TransportHandle.h>
#include <LibRequests/NetworkError.h>
#include <LibRequests/Request.h>
#include <LibRequests/RequestClient.h>
#include <LibRequests/RequestControlClient.h>
#include <LibURL/InternalURLs.h>
#include <LibURL/Parser.h>
#include <LibWebCommon/CSS/PropertyList.h>
#include <LibWebCommon/Fetch/Infrastructure/HTTP/Statuses.h>
#include <LibWebCommon/Loader/ContentBlocking.h>
#include <LibWebCommon/Loader/DownloadFilename.h>
#include <LibWebCommon/Loader/UserAgent.h>
#include <LibWebCommon/Page/InputEvent.h>
#include <LibWebCommon/WebDriver/TimeoutsConfiguration.h>
#include <LibWebView/CameraProvider.h>
#include <LibWebView/AddressStore.h>
#include <LibWebView/Application.h>
#include <LibWebView/ProfileKey.h>
#include <LibWebView/ProfileSavingLock.h>
#include <LibWebView/SystemAuthentication.h>
#include <LibWebView/CRLiteUpdate.h>
#include <LibWebView/CertificateTransparency.h>
#include <LibWebView/BlobURLStore.h>
#include <LibWebView/CompositorClient.h>
#include <LibWebView/CompositorPresentationClient.h>
#include <LibWebView/CookieJar.h>
#include <LibWebView/CrashReport.h>
#include <LibWebView/CrashReportOutbox.h>
#include <LibWebView/CrashReportStore.h>
#include <LibWebView/FileSystemStore.h>
#include <LibWebView/FontService.h>
#include <LibWebView/FontSettings.h>
#include <LibWebView/FontServiceHost.h>
#include <LibWebView/HSTSStore.h>
#include <LibWebView/InstallerChoices.h>
#include <LibWebView/CanonicalBrowsingContext.h>
#include <LibWebView/CanonicalEnvironmentSettingsObject.h>
#include <LibWebView/CanonicalWindow.h>
#include <LibWebView/ExtensionHost.h>
#include <LibWebView/ExtensionNetRequest.h>
#include <LibWebView/ExtensionUpdater.h>
#include <LibWebView/Extensions.h>
#include <LibWebView/HeadlessWebView.h>
#include <LibWebView/HelperProcess.h>
#include <LibWebView/ImageDecoderManager.h>
#include <LibWebView/LocationSource.h>
#include <LibWebView/NoOpDefaultBrowser.h>
#include <LibWebView/NoOpMicrophoneAuthorizer.h>
#include <LibWebView/NoOpNotificationBackend.h>
#include <LibWebView/PageTranslation.h>
#include <LibWebView/PermissionManager.h>
#include <LibWebView/PictureInPictureManager.h>
#include <LibWebView/PictureInPictureWindow.h>
#include <LibWebView/ProcessType.h>
#include <LibWebView/RequestServerManager.h>
#include <LibWebView/SiteCompatibility.h>
#include <LibWebView/SpellChecker.h>
#include <LibWebView/StorageAreaRegistry.h>
#include <LibWebView/SyncService.h>
#include <LibWebView/SystemKeystore.h>
#include <LibWebView/SystemProbeClient.h>
#include <LibWebView/TabDiscarder.h>
#include <LibWebView/TabPerformanceMonitor.h>
#include <LibWebView/Translator.h>
#include <LibWebView/URL.h>
#include <LibWebView/UpdateCheck.h>
#include <LibWebView/UserAgent.h>
#include <LibWebView/Utilities.h>
#include <LibWebView/ViewImplementation.h>
#include <LibWebView/PushService.h>
#include <LibWebView/WebApps.h>
#include <LibWebView/WebContentClient.h>
#include <LibWebView/WebDriverBiDi.h>
#include <LibWebView/WebDriverBrowserConnection.h>
#include <LibWebView/WebUI/SettingsUI.h>
#include <LibWebView/WebUI/SupportUI.h>
#include <LibWebView/WorkerAgentManager.h>

#if !defined(AK_OS_WINDOWS)
#    include <LibWebView/TerminalWebView.h>
#endif

#if defined(AK_OS_MACOS)
#    include <LibIPC/MachBootstrapListener.h>
#    include <LibIPC/Transport.h>
#    include <LibIPC/TransportBootstrapMach.h>
#endif

#if defined(AK_OS_WINDOWS)
#    include <LibIPC/HandleBrokerServer.h>
#endif

#ifdef USE_DIRECTX
#    include <LibGfx/Direct3DContext.h>
#endif

#if !defined(AK_OS_WINDOWS)
#    include <signal.h>
#    include <sys/wait.h>
#endif

#if defined(AK_OS_WINDOWS)
#    include <AK/Windows.h>
#endif

namespace WebView {

static void recover_interrupted_secrets_change(ByteString const& data_directory);


static constexpr size_t maximum_content_blocker_list_size = 64 * MiB;
static constexpr size_t maximum_combined_content_blocker_list_size = 256 * MiB;

Application* Application::s_the = nullptr;

static constexpr double default_display_refresh_rate = 60.0;

static double sanitized_display_refresh_rate(double refresh_rate)
{
    if (refresh_rate != refresh_rate || refresh_rate <= 0 || refresh_rate >= AK::Infinity<double>)
        return default_display_refresh_rate;
    return refresh_rate;
}

struct ApplicationSettingsObserver final : public SettingsObserver {
    AK_ALLOC_WITH_KMALLOC;

    virtual void appearance_changed() override
    {
        Application::the().appearance_changed({});
    }

    virtual void font_settings_changed() override
    {
        send_font_settings_to_all_page_processes(Application::settings().font_settings());
    }

    virtual void tab_settings_changed() override
    {
        Application::the().tab_settings_changed({});
    }

    virtual void content_settings_changed() override
    {
        Application::the().apply_permanently_trusted_certificates();
        Application::the().apply_pop_up_setting();
    }

    virtual void languages_changed() override
    {
        Application::the().languages_changed({});
    }

    virtual void dns_settings_changed() override
    {
        Application::request_server_manager().dns_settings_changed();
    }

    virtual void background_networking_settings_changed() override
    {
        Application::the().background_networking_settings_changed({});
    }

    virtual void content_blocker_settings_changed() override
    {
        Application::the().content_blocker_settings_changed({});
    }

    virtual void permission_settings_changed(Web::Permissions::PermissionName) override
    {
        Application::the().permission_settings_changed({});
    }

    virtual void config_variable_changed(ConfigVariableID id) override
    {
        if (id == ConfigVariableID::MaximumDiskCacheSize)
            Application::request_server_manager().disk_cache_settings_changed();
        else if (id == ConfigVariableID::DisableHighDynamicRangeSurfaces)
            Application::the().update_compositor_high_dynamic_range_surfaces();
        else if (id == ConfigVariableID::OwnLocation)
            Application::the().own_location_changed();
        else if (id == ConfigVariableID::LockSecretsAfterMinutes && !Application::the().secrets_are_locked())
            Application::the().note_secrets_used();
#if defined(LADYBIRD_HAS_UPDATE_CHECK)
        else if (id == ConfigVariableID::UpdateCheckInterval && Application::the().update_checker())
            Application::the().update_checker()->settings_changed();
#endif
    }
};

struct ApplicationPermissionManagerObserver final : public PermissionManagerObserver {
    AK_ALLOC_WITH_KMALLOC;

    virtual void permissions_changed(PermissionManager const& manager) override
    {
        Application::the().permissions_changed({}, manager);
    }
};

Application::Application(Optional<ByteString> ladybird_binary_path)
    : m_site_compatibility_data(JsonArray {})
{
    VERIFY(!s_the);
    s_the = this;
    m_ui_process_cross_process_id_allocator = allocate_cross_process_id_allocator();

    m_media_session_coordinator.on_action = [](MediaSessionSource source, Web::Bindings::MediaSessionAction action, Optional<double> seek_offset, Optional<double> seek_time, Optional<bool> fast_seek) {
        auto view = ViewImplementation::find_view_by_id(source.view_id);
        if (!view.has_value() || !view->has_traversable())
            return;
        view->traversable().for_each_hosting_page([&](WebContentPage& page) {
            if (page.id() != source.page_id || !page.is_open())
                return;
            // A command from the platform's media controls is the user's gesture, like a click on a notification.
            page.give_user_activation();
            page.async_media_session_action(action, seek_offset, seek_time, fast_seek);
        });
    };

    platform_init(move(ladybird_binary_path));
}

void Application::set_media_session_platform_backend(OwnPtr<MediaSessionPlatformBackend> backend)
{
    m_media_session_coordinator.set_platform_backend(move(backend));
}

OwnPtr<MediaSessionPlatformBackend> Application::create_media_session_platform_backend()
{
    return {};
}

Application::~Application()
{
    // NB: This comes before the browser gives up the profile, so that no launch reads it before all is saved.
    if (m_saves_in_background)
        m_profile_saving_lock = ProfileSavingLock::try_acquire(profile().paths().data);

    if (m_content_blocker_index_thread && m_content_blocker_index_thread->needs_to_be_joined())
        (void)m_content_blocker_index_thread->join();

#if !defined(AK_OS_WINDOWS)
    // No event loop runs the handlers during teardown, so a signal from here on takes its default action again.
    for (auto handler : m_session_signal_handlers)
        Core::EventLoop::unregister_signal(handler);
    // NB: Except that the browser is ending already, and what is still to be saved must not end with the signal.
    if (m_saves_in_background) {
        (void)::signal(SIGINT, SIG_IGN);
        (void)::signal(SIGTERM, SIG_IGN);
    }
#endif

#if defined(AK_OS_MACOS)
    // Stop bootstrap callbacks before destroying the state they use.
    m_mach_port_server.clear();
#endif

    if (m_compositor_client)
        m_compositor_client->on_death = nullptr;
    if (m_compositor_presentation_client)
        m_compositor_presentation_client->on_death = nullptr;

    if (m_cpu_profiler_process.has_value()) {
#if !defined(AK_OS_WINDOWS)
        for (auto handler : m_cpu_profiler_signal_handlers)
            Core::EventLoop::unregister_signal(handler);
        auto wait_result = Core::System::waitpid(m_cpu_profiler_process->pid(), WNOHANG);
        while (wait_result.is_error() && wait_result.error().code() == EINTR)
            wait_result = Core::System::waitpid(m_cpu_profiler_process->pid(), WNOHANG);
        if (!wait_result.is_error() && wait_result.value().pid == 0) {
            if (auto result = Core::System::kill(m_cpu_profiler_process->pid(), SIGINT); result.is_error())
                warnln("Unable to stop CPU profiler: {}", result.error());
            if (auto result = m_cpu_profiler_process->wait_for_termination(); result.is_error())
                warnln("Unable to wait for CPU profiler: {}", result.error());
        } else if (wait_result.is_error() && wait_result.error().code() != ECHILD) {
            warnln("Unable to query CPU profiler: {}", wait_result.error());
        }
#endif
        m_cpu_profiler_process.clear();
        m_cpu_profiler_control_socket.clear();
    }

    m_spare_web_content_process_timer = nullptr;
    m_spare_web_content_process = nullptr;

    // NB: The background pages of extensions are views, whose end reaches members declared before the host.
    m_extension_host = nullptr;
    m_extension_net_request = nullptr;

    PictureInPictureManager::the().destroy_all_windows();

    // Connection die() handlers use the process manager, so destroy the processes while it is still reachable.
    if (m_process_manager)
        m_process_manager->remove_all_processes();
    m_process_manager = nullptr;
    m_browser_process = nullptr;

    // NB: Closing a page reaches the media session coordinator and other members declared before the clients, which
    //     would already be gone if the clients went with the members.
    m_web_content_clients.clear();

    s_the = nullptr;
}

void Application::quit_for_signal()
{
    m_event_loop->quit(0);
}

bool Application::claim_cpu_profiler(ProcessType process_type)
{
    if (m_cpu_profiler_claimed || m_browser_options.profile_tool != ProfileTool::CPU || m_browser_options.profile_helper_process != process_type)
        return false;
    m_cpu_profiler_claimed = true;
    return true;
}

void Application::set_cpu_profiler_process(Core::Process process, OwnPtr<Core::File> control_socket)
{
    VERIFY(!m_cpu_profiler_process.has_value());
    m_cpu_profiler_process = move(process);
    m_cpu_profiler_control_socket = move(control_socket);
#if !defined(AK_OS_WINDOWS)
    m_cpu_profiler_signal_handlers.append(Core::EventLoop::register_signal(SIGINT, [this](int) { m_event_loop->quit(0); }));
    m_cpu_profiler_signal_handlers.append(Core::EventLoop::register_signal(SIGTERM, [this](int) { m_event_loop->quit(0); }));
#endif
}

ErrorOr<NonnullRefPtr<Requests::RequestClient>> Application::request_server_client(IsPrivate is_private)
{
    auto instance = TRY(request_server_manager().browser_instance(session_for_new_view(is_private)));
    return instance->ui_client();
}

Requests::RequestControlClient& Application::request_server_control_client()
{
    auto instance = request_server_manager().browser_instance(default_session());
    if (instance.is_error()) {
        warnln("\033[31;1mUnable to launch RequestServer: {}\033[0m", instance.error());
        VERIFY_NOT_REACHED();
    }
    return instance.value()->control_client();
}

ErrorOr<void> Application::initialize(Main::Arguments const& arguments)
{
    TRY(handle_attached_debugger());
    if (auto result = reload_site_compatibility_data(); result.is_error())
        warnln("\033[31;1mUnable to load site compatibility data:\033[0m {}", result.error());
    m_arguments = arguments;

    Vector<ByteString> raw_urls;
    Vector<ByteString> certificates;
    Optional<HeadlessMode> headless_mode;
    Optional<int> window_width;
    Optional<int> window_height;
    Optional<double> device_pixel_ratio;
    Optional<u32> screenshot_delay;
    Optional<StringView> screenshot_path;
    bool new_window = false;
    Optional<i64> replace_browser_from_before;
    StringView stats_log_directory;
    Optional<StringView> profile_name;
    Optional<StringView> profile_path;
    bool temporary_profile = false;
    bool allow_popups = false;
    bool disable_scripting = false;
    bool disable_sql_database = false;
    Optional<u16> devtools_port;
    Vector<StringView> debug_processes;
    Optional<StringView> profile_process;
    Optional<StringView> profile_tool;
    Optional<StringView> profile_output;
    Optional<StringView> webdriver_browser_endpoint;
    Optional<StringView> user_agent_preset;
    Optional<StringView> dns_server_address;
    Optional<StringView> default_time_zone;
    Optional<StringView> proxy_autoconfig_url;
    Optional<u16> dns_server_port;
    bool use_dns_over_tls = false;
    bool enable_test_mode = false;
    bool validate_dnssec_locally = false;
    bool log_all_js_exceptions = false;
    Optional<size_t> maximum_site_request_servers;
    Optional<u64> web_content_memory_limit_in_mebibytes;
    bool disable_http_memory_cache = false;
    bool disable_http_disk_cache = false;
    bool disable_content_blocker = false;
    bool disable_sandbox = false;
    bool force_video_decoder_server = false;
    Vector<ByteString> content_blocker_list_paths;
    Optional<StringView> resource_substitution_map_path;
    bool enable_autoplay = false;
    bool expose_experimental_interfaces = false;
    bool expose_internals_object = false;
    bool force_cpu_painting = false;
    HashTable<PlatformFeatures::Feature> disabled_features;
    HashTable<PlatformFeatures::Feature> force_enabled_features;
    auto parse_feature_list = [](StringView list, HashTable<PlatformFeatures::Feature>& features) {
        for (auto id : list.split_view(',')) {
            auto feature = PlatformFeatures::feature_from_id(id);
            if (!feature.has_value()) {
                warnln("Unknown platform feature: {}", id);
                return false;
            }
            features.set(*feature);
        }
        return true;
    };
    bool force_fontconfig = false;
    bool collect_garbage_on_every_allocation = false;
    bool disable_scrollbar_painting = false;
    bool file_scheme_urls_have_tuple_origins = false;

    Core::ArgsParser args_parser;
    args_parser.set_general_help("Dumango Browser, a modern fork of the Ladybird web browser");
    args_parser.add_positional_argument(raw_urls, "URLs to open", "url", Core::ArgsParser::Required::No);

    args_parser.add_option(Core::ArgsParser::Option {
        .argument_mode = Core::ArgsParser::OptionArgumentMode::Optional,
        .help_string = "Run Dumango Browser without a browser window. Mode may be 'screenshot' (default), 'layout-tree', 'text', 'manual', or 'terminal'.",
        .long_name = "headless",
        .value_name = "mode",
        .accept_value = [&](StringView value) {
            if (headless_mode.has_value())
                return false;

            if (value.is_empty() || value.equals_ignoring_ascii_case("screenshot"sv))
                headless_mode = HeadlessMode::Screenshot;
            else if (value.equals_ignoring_ascii_case("layout-tree"sv))
                headless_mode = HeadlessMode::LayoutTree;
            else if (value.equals_ignoring_ascii_case("text"sv))
                headless_mode = HeadlessMode::Text;
            else if (value.equals_ignoring_ascii_case("manual"sv))
                headless_mode = HeadlessMode::Manual;
#if !defined(AK_OS_WINDOWS)
            else if (value.equals_ignoring_ascii_case("terminal"sv))
                headless_mode = HeadlessMode::Terminal;
#endif

            return headless_mode.has_value();
        },
    });

    args_parser.add_option(screenshot_delay, "Set the number of seconds to wait before taking a screenshot (only supported for headless screenshot mode)", "screenshot-delay", 0, "seconds");
    args_parser.add_option(screenshot_path, "Save screenshots to the given location (only supported for headless screenshot mode)", "screenshot-path", 0, "path");
    args_parser.add_option(window_width, "Set viewport width in pixels (default: 800) (currently only supported for headless mode)", "window-width", 0, "pixels");
    args_parser.add_option(window_height, "Set viewport height in pixels (default: 600) (currently only supported for headless mode)", "window-height", 0, "pixels");
    args_parser.add_option(device_pixel_ratio, "Set the device pixel ratio (default: 1) (only supported for headless terminal mode)", "device-pixel-ratio", 0, "ratio");
    args_parser.add_option(certificates, "Path to a certificate file", "certificate", 'C', "certificate");
    args_parser.add_option(Core::ArgsParser::Option {
        .argument_mode = Core::ArgsParser::OptionArgumentMode::Required,
        .help_string = "URL of a PAC file (not supported yet, requests fail)",
        .long_name = "proxy-autoconfig-url",
        .value_name = "url",
        .accept_value = [&](StringView value) {
            if (!URL::Parser::basic_parse(value).has_value())
                return false;
            proxy_autoconfig_url = value;
            return true;
        },
        .hide_mode = Core::ArgsParser::OptionHideMode::CommandLineAndMarkdown,
    });
    args_parser.add_option(new_window, "Force opening in a new window", "new-window", 'n');
#if !defined(AK_OS_WINDOWS)
    // FIXME: Offer this on Windows as well, once an unresponsive browser can be ended there.
    args_parser.add_option(replace_browser_from_before, "End a browser that is running for the profile if it is unresponsive and started before this time, and start in its place", "replace-unresponsive-browser-from-before", 0, "unix-time-in-milliseconds");
#endif
#if !defined(AK_OS_ANDROID)
    args_parser.add_option(stats_log_directory, "Directory for process statistics (JSON lines)", "stats-log-dir", 0, "path");
    args_parser.add_option(profile_name, "Select or create a named profile", "profile", 0, "name");
    args_parser.add_option(profile_path, "Use a self-contained profile at an absolute path", "profile-path", 0, "path");
    args_parser.add_option(temporary_profile, "Use a temporary profile that is removed on clean shutdown", "temporary-profile");
#endif
    args_parser.add_option(allow_popups, "Disable popup blocking by default", "allow-popups");
    args_parser.add_option(disable_scripting, "Disable scripting by default", "disable-scripting");
    args_parser.add_option(disable_sql_database, "Disable SQL database", "disable-sql-database");
    args_parser.add_option(file_scheme_urls_have_tuple_origins, "Treat file:// URLs as having tuple origins", "tuple-file-origins");
    args_parser.add_option(Core::ArgsParser::Option {
        .argument_mode = Core::ArgsParser::OptionArgumentMode::Required,
        .help_string = "Wait for a debugger to attach to the given process name (WebContent, RequestServer, etc.)",
        .long_name = "debug-process",
        .value_name = "process-name",
        .accept_value = [&](StringView value) {
            if (value.is_empty())
                return false;

            debug_processes.append(value);
            return true;
        } });
    args_parser.add_option(profile_process, "Profile the given process name (WebContent, RequestServer, etc.)", "profile-process", 0, "process-name");
    args_parser.add_option(profile_tool, "Select the profiler to use: 'callgrind' (default) or 'cpu'", "profile-tool", 0, "tool");
    args_parser.add_option(profile_output, "Write CPU profiler output to the given path", "profile-output", 0, "path");
#if defined(AK_OS_MACOS)
    args_parser.add_option(webdriver_browser_endpoint, "Mach server name for the browser's WebDriver IPC", "webdriver-browser-mach-server-name", 0, "name", Core::ArgsParser::OptionHideMode::CommandLineAndMarkdown);
#else
    args_parser.add_option(webdriver_browser_endpoint, "Path to WebDriver IPC for the browser", "webdriver-browser-path", 0, "path", Core::ArgsParser::OptionHideMode::CommandLineAndMarkdown);
#endif
    args_parser.add_option(enable_test_mode, "Enable test mode", "test-mode");
    args_parser.add_option(log_all_js_exceptions, "Log all JavaScript exceptions", "log-all-js-exceptions");
    args_parser.add_option(disable_http_memory_cache, "Disable HTTP memory cache", "disable-http-memory-cache");
    args_parser.add_option(disable_http_disk_cache, "Disable HTTP disk cache", "disable-http-disk-cache");
    args_parser.add_option(maximum_site_request_servers, "How many RequestServers a session may have for the sites it visits, 0 to share one", "max-site-request-servers", 0, "count");
    args_parser.add_option(web_content_memory_limit_in_mebibytes, "How much memory a WebContent process may use before it is ended, 0 for no limit", "web-content-memory-limit", 0, "MiB");
    args_parser.add_option(disable_content_blocker, "Disable content blocker", "disable-content-blocker");
#ifdef LADYBIRD_ALLOW_SANDBOX_DISABLE
    args_parser.add_option(disable_sandbox, "Disable helper process sandboxing", "disable-sandbox");
#endif
    args_parser.add_option(force_video_decoder_server, "Also decode video that has no hardware decoder in the VideoDecoderServer", "force-video-decoder-server");
    args_parser.add_option(Core::ArgsParser::Option {
        .argument_mode = Core::ArgsParser::OptionArgumentMode::Required,
        .help_string = "Path to a content blocker list. May be specified multiple times.",
        .long_name = "content-blocker-list",
        .value_name = "path",
        .accept_value = [&](ByteString value) {
            if (value.is_empty())
                return false;

            content_blocker_list_paths.append(move(value));
            return true;
        },
    });
    args_parser.add_option(enable_autoplay, "Enable multimedia autoplay", "enable-autoplay");
    args_parser.add_option(expose_experimental_interfaces, "Expose experimental IDL interfaces", "expose-experimental-interfaces");
    args_parser.add_option(expose_internals_object, "Expose internals object", "expose-internals-object");
    args_parser.add_option(force_cpu_painting, "Force CPU painting, the same as --disable-features=gpu_painting", "force-cpu-painting");
    args_parser.add_option(Core::ArgsParser::Option {
        .argument_mode = Core::ArgsParser::OptionArgumentMode::Required,
        .help_string = "Turn off platform features, and the features that depend on them",
        .long_name = "disable-features",
        .value_name = "feature,...",
        .accept_value = [&](StringView value) -> ErrorOr<bool> {
            return parse_feature_list(value, disabled_features);
        },
    });
    args_parser.add_option(Core::ArgsParser::Option {
        .argument_mode = Core::ArgsParser::OptionArgumentMode::Required,
        .help_string = "Turn on platform features despite the blocklist, where the system supports them",
        .long_name = "force-enable-features",
        .value_name = "feature,...",
        .accept_value = [&](StringView value) -> ErrorOr<bool> {
            return parse_feature_list(value, force_enabled_features);
        },
    });
    args_parser.add_option(force_fontconfig, "Force using fontconfig for font loading", "force-fontconfig");
    args_parser.add_option(collect_garbage_on_every_allocation, "Collect garbage after every JS heap allocation", "collect-garbage-on-every-allocation", 'g');
    args_parser.add_option(disable_scrollbar_painting, "Don't paint horizontal or vertical scrollbars on the main viewport", "disable-scrollbar-painting");
    args_parser.add_option(dns_server_address, "Set the DNS server address", "dns-server", 0, "host|address");
    args_parser.add_option(dns_server_port, "Set the DNS server port", "dns-port", 0, "port (default: 53 or 853 if --dot)");
    args_parser.add_option(use_dns_over_tls, "Use DNS over TLS", "dot");
    args_parser.add_option(validate_dnssec_locally, "Validate DNSSEC locally", "dnssec");
    args_parser.add_option(default_time_zone, "Default time zone", "default-time-zone", 0, "time-zone-id");
    args_parser.add_option(resource_substitution_map_path, "Path to JSON file mapping URLs to local files", "resource-map", 0, "path");
    args_parser.add_option(Core::ArgsParser::Option {
        .argument_mode = Core::ArgsParser::OptionArgumentMode::Optional,
        .help_string = "Enable the Firefox DevTools server, with an optional port",
        .long_name = "devtools",
        .value_name = "port",
        .accept_value = [&](StringView value) {
            if (value.is_empty())
                devtools_port = WebView::default_devtools_port;
            else
                devtools_port = value.to_number<u16>();

            return devtools_port.has_value();
        },
    });

    args_parser.add_option(Core::ArgsParser::Option {
        .argument_mode = Core::ArgsParser::OptionArgumentMode::Required,
        .help_string = "Name of the User-Agent preset to use in place of the default User-Agent",
        .long_name = "user-agent-preset",
        .value_name = "name",
        .accept_value = [&](StringView value) {
            user_agent_preset = normalize_user_agent_name(value);
            return user_agent_preset.has_value();
        },
    });

    create_platform_arguments(args_parser);
    args_parser.parse(m_arguments);

    m_stats_log = TRY(Core::StatsLog::create(stats_log_directory, "Ladybird"sv));

    if (!dns_server_port.has_value())
        dns_server_port = use_dns_over_tls ? 853 : 53;

    Vector<ProcessType> debug_process_types;
    Optional<ProcessType> profile_process_type;
    auto selected_profile_tool = ProfileTool::Callgrind;

    for (auto& process_name : debug_processes) {
        auto type = process_type_from_name(process_name);
        debug_process_types.append(type);
    }
    if (profile_process.has_value())
        profile_process_type = process_type_from_name(*profile_process);
    if (profile_tool.has_value()) {
        if (*profile_tool == "callgrind"sv)
            selected_profile_tool = ProfileTool::Callgrind;
        else if (*profile_tool == "cpu"sv)
            selected_profile_tool = ProfileTool::CPU;
        else
            return Error::from_string_literal("--profile-tool must be 'callgrind' or 'cpu'");
    }
    if (profile_tool.has_value() && !profile_process.has_value())
        return Error::from_string_literal("--profile-tool requires --profile-process");
    if (profile_output.has_value() && selected_profile_tool != ProfileTool::CPU)
        return Error::from_string_literal("--profile-output requires --profile-tool cpu");

    m_explicit_content_blocker_list_paths = move(content_blocker_list_paths);

    m_browser_options = {
        .urls = {},
        .raw_urls = move(raw_urls),
        .headless_mode = headless_mode,
        .new_window = new_window ? NewWindow::Yes : NewWindow::No,
        .allow_popups = allow_popups ? AllowPopups::Yes : AllowPopups::No,
        .disable_scripting = disable_scripting ? DisableScripting::Yes : DisableScripting::No,
        .disable_sql_database = disable_sql_database ? DisableSQLDatabase::Yes : DisableSQLDatabase::No,
        .debug_helper_processes = move(debug_process_types),
        .profile_helper_process = move(profile_process_type),
        .profile_tool = selected_profile_tool,
        .profile_output = profile_output.has_value() ? Optional<ByteString> { *profile_output } : OptionalNone {},
        .dns_settings = (dns_server_address.has_value()
                ? Optional<DNSSettings> { use_dns_over_tls
                          ? DNSSettings(DNSOverTLS(dns_server_address.release_value(), *dns_server_port, validate_dnssec_locally))
                          : DNSSettings(DNSOverUDP(dns_server_address.release_value(), *dns_server_port, validate_dnssec_locally)) }
                : OptionalNone()),
        .devtools_port = devtools_port,
        .enable_content_blocker = disable_content_blocker ? EnableContentBlocker::No : EnableContentBlocker::Yes,
        .disable_sandbox = disable_sandbox ? DisableSandbox::Yes : DisableSandbox::No,
        .force_video_decoder_server = force_video_decoder_server ? ForceVideoDecoderServer::Yes : ForceVideoDecoderServer::No,
    };

    if (web_content_memory_limit_in_mebibytes.has_value()) {
        if (*web_content_memory_limit_in_mebibytes > NumericLimits<u64>::max() / MiB)
            return Error::from_string_literal("The WebContent memory limit is too large");
        m_browser_options.web_content_memory_limit_in_bytes = *web_content_memory_limit_in_mebibytes * MiB;
    }
    if (screenshot_delay.has_value())
        m_browser_options.screenshot_delay = *screenshot_delay;
    if (screenshot_path.has_value())
        m_browser_options.screenshot_path = *screenshot_path;
    if (window_width.has_value())
        m_browser_options.window_width = *window_width;
    if (window_height.has_value())
        m_browser_options.window_height = *window_height;
    if (device_pixel_ratio.has_value())
        m_browser_options.device_pixel_ratio = *device_pixel_ratio;

#if !defined(AK_OS_WINDOWS)
    if (headless_mode == HeadlessMode::Terminal)
        TRY(TerminalWebView::take_over_terminal());
#endif

    if (webdriver_browser_endpoint.has_value())
        m_browser_options.webdriver_browser_endpoint = *webdriver_browser_endpoint;

    auto http_disk_cache_mode = HTTPDiskCacheMode::Enabled;
    if (disable_http_disk_cache)
        http_disk_cache_mode = HTTPDiskCacheMode::Disabled;

    m_request_server_options = {
        .certificates = move(certificates),
        .cache_path = {},
        .http_disk_cache_mode = http_disk_cache_mode,
        .resource_substitution_map_path = resource_substitution_map_path.has_value() ? Optional<ByteString> { *resource_substitution_map_path } : OptionalNone {},
        .proxy_configuration = HTTP::ProxyConfiguration::from_environment(),
        .maximum_site_request_servers = maximum_site_request_servers.value_or(RequestServerOptions {}.maximum_site_request_servers),
    };

    m_web_content_options = {
        .user_agent_preset = move(user_agent_preset),
        .is_test_mode = enable_test_mode ? IsTestMode::Yes : IsTestMode::No,
        .log_all_js_exceptions = log_all_js_exceptions ? LogAllJSExceptions::Yes : LogAllJSExceptions::No,
        .enable_http_memory_cache = disable_http_memory_cache ? EnableMemoryHTTPCache::No : EnableMemoryHTTPCache::Yes,
        .expose_experimental_interfaces = expose_experimental_interfaces ? ExposeExperimentalInterfaces::Yes : ExposeExperimentalInterfaces::No,
        .expose_internals_object = expose_internals_object ? ExposeInternalsObject::Yes : ExposeInternalsObject::No,
        .force_cpu_painting = force_cpu_painting ? ForceCPUPainting::Yes : ForceCPUPainting::No,
        .force_fontconfig = force_fontconfig ? ForceFontconfig::Yes : ForceFontconfig::No,
        .enable_autoplay = enable_autoplay ? EnableAutoplay::Yes : EnableAutoplay::No,
        .collect_garbage_on_every_allocation = collect_garbage_on_every_allocation ? CollectGarbageOnEveryAllocation::Yes : CollectGarbageOnEveryAllocation::No,
        .paint_viewport_scrollbars = disable_scrollbar_painting ? PaintViewportScrollbars::No : PaintViewportScrollbars::Yes,
        .file_scheme_urls_have_tuple_origins = file_scheme_urls_have_tuple_origins ? FileSchemeUrlsHaveTupleOrigins::Yes : FileSchemeUrlsHaveTupleOrigins::No,
        .default_time_zone = default_time_zone,
        .proxy_autoconfig_url = proxy_autoconfig_url.map([](auto value) { return value.to_byte_string(); }),
    };

    create_platform_options(m_browser_options, m_request_server_options, m_web_content_options);
    TRY(create_profile(profile_name, profile_path, temporary_profile));

    // Browsers launched by WebDriver are driven directly and must never join an existing browser process. A browser
    // that logs process statistics must not join one either, since that browser would not sample them.
    bool coordinate_browser_process = !headless_mode.has_value() && !webdriver_browser_endpoint.has_value() && !m_stats_log && should_coordinate_browser_process();

    // Synchronous IPC used to forward URLs to an existing browser process requires an event loop.
    if (coordinate_browser_process)
        m_event_loop = &create_platform_event_loop();

    auto profile_identity = Profile::routing_identifier(profile().paths().identity);
    create_mach_port_server(profile_identity);

    m_browser_process = make<BrowserProcess>();
    if (coordinate_browser_process) {
        auto replace_from_before = replace_browser_from_before.map([](auto milliseconds) { return UnixDateTime::from_milliseconds_since_epoch(milliseconds); });
        auto disposition = TRY(m_browser_process->connect(m_browser_options.raw_urls, m_browser_options.new_window, profile().paths().runtime, profile_identity, ui_process_id(), replace_from_before));
        if (disposition != BrowserProcess::ProcessDisposition::ContinueMainProcess) {
            m_should_exit_after_profile_coordination = true;
            m_browser_is_unresponsive = disposition == BrowserProcess::ProcessDisposition::BrowserIsUnresponsive;
            return {};
        }
    }

    // Nothing drives or inspects the banking window from outside, and its pages run only in a sandbox: a renderer that
    // cannot enter it ends instead of loading anything, and no option turns the sandbox off.
    // NB: The banking window's tests run its rules in a profile that WebDriver drives. That only makes the
    //     browser stricter; the real banking profile is never driven.
    m_banking_profile_for_testing = webdriver_browser_endpoint.has_value() && Core::Environment::get("DUMANGO_BANKING_PROFILE_FOR_TESTING"sv) == "1"sv;
    if (is_banking_profile()) {
        if (webdriver_browser_endpoint.has_value() && profile().identifier() == BANKING_PROFILE_NAME)
            return Error::from_string_literal("The banking profile cannot be driven by WebDriver");
        if (m_browser_options.disable_sandbox == DisableSandbox::Yes)
            return Error::from_string_literal("The banking profile cannot run without its sandbox");
        // Nothing of the bank's pages stays on disk as a cache.
        m_request_server_options.http_disk_cache_mode = HTTPDiskCacheMode::Disabled;
        m_browser_options.devtools_port = {};
    }

    // Reports belong to the profile they came from, whose own setting decides what happens to them.
    CrashReport::set_sandbox_is_disabled(m_browser_options.disable_sandbox);
    auto& crash_report_store = CrashReportStore::the();
    crash_report_store.set_directory(LexicalPath::join(profile().paths().data, "CrashReports"sv).string());
    if (captures_browser_crashes()) {
        if (auto result = crash_report_store.initialize_browser_crash_handler(); result.is_error())
            warnln("Could not prepare Browser crash reporting: {}", result.error());
    }

    // Test results must not depend on the languages of the machine running the tests.
    auto platform_languages = m_web_content_options.is_test_mode == IsTestMode::Yes ? Vector<String> {} : platform_preferred_languages();

    auto settings_path = LexicalPath::join(profile().paths().config, "Settings.json"sv).string();
    auto is_new_profile = !FileSystem::exists(settings_path);
    m_settings = make<Settings>(Settings::create(settings_path, move(platform_languages)));
    // A profile that starts for the first time follows what was chosen when the browser was installed.
    if (is_new_profile && m_web_content_options.is_test_mode == IsTestMode::No) {
        if (auto allowed = installer_allows_background_networking(); allowed.has_value() && !*allowed)
            m_settings->set_background_networking_enabled(false);
    }
    m_reading_list = make<ReadingList>(ReadingList::create(LexicalPath::join(profile().paths().data, "ReadingList.json"sv).string()));
    m_safe_browsing = make<SafeBrowsing>();
    load_safe_browsing_state();

    // NB: Only a browser a person uses keeps its key in the system keystore. One that is temporary, headless or driven by
    //     WebDriver, as tests and automation are, leaves nothing behind there, and has no one to unlock it.
    auto is_automated = profile().is_temporary() || m_web_content_options.is_test_mode == IsTestMode::Yes
        || m_browser_options.headless_mode.has_value() || m_browser_options.webdriver_browser_endpoint.has_value();
    auto use_system_keystore = is_automated ? PasskeyStore::UseSystemKeystore::No : PasskeyStore::UseSystemKeystore::Yes;
    m_uses_system_keystore = use_system_keystore == PasskeyStore::UseSystemKeystore::Yes;
    if (m_uses_system_keystore)
        load_google_safe_browsing_key();
    recover_interrupted_secrets_change(profile().paths().data);
    m_master_password = make<MasterPassword>(MasterPassword::load(profile().paths().data));
    if (auto passkey_store = PasskeyStore::create(profile().paths().data, use_system_keystore, *m_master_password); !passkey_store.is_error()) {
        m_passkey_store = make<PasskeyStore>(passkey_store.release_value());
    } else {
        warnln("Unable to open the passkey store: {}", passkey_store.error());
        m_passkey_store = make<PasskeyStore>(MUST(PasskeyStore::create({})));
    }
    if (auto password_store = PasswordStore::create(profile().paths().data, use_system_keystore, *m_master_password); !password_store.is_error()) {
        m_password_store = make<PasswordStore>(password_store.release_value());
    } else {
        warnln("Unable to open the password store: {}", password_store.error());
        m_password_store = make<PasswordStore>(MUST(PasswordStore::create({})));
    }
    m_address_store = make<AddressStore>(profile().paths().data);
    m_sync_service = SyncService::create(profile().is_temporary() ? ByteString {} : profile().paths().config, profile().paths().data);
    if (!is_banking_profile())
        m_sync_service->start();
    m_web_app_store = WebAppStore::create(profile().paths().config);
    m_extension_store = ExtensionStore::create(LexicalPath::join(profile().paths().data, "Extensions"sv).string());
    m_extension_store->on_change = [] { the().extensions_changed(); };
    m_extension_host = ExtensionHost::create(LexicalPath::join(profile().paths().data, "ExtensionStorage"sv).string());
    m_extension_host->on_storage_changed = [](String const& extension_id, String const& area, JsonObject const& changes) {
        JsonObject payload;
        payload.set("area"sv, area);
        payload.set("changes"sv, changes);
        auto json = payload.serialized();
        WebContentClient::for_each_client([&](WebContentClient& client) {
            client.for_each_page([&](WebContentPage& page) {
                page.async_dispatch_extension_event(extension_id, "storage.changed"_string, json, 0, {});
                return IterationDecision::Continue;
            });
            return IterationDecision::Continue;
        });
    };
    m_extension_host->on_toolbar_change = [] { the().extension_toolbar_changed(); };
    m_extension_net_request = ExtensionNetRequest::create(LexicalPath::join(profile().paths().data, "ExtensionStorage"sv).string());
    m_extension_net_request->on_rules_changed = [] { the().extension_net_request_rules_changed(); };
    m_extension_net_request->on_action_count_changed = [](String const&) { the().extension_toolbar_changed(); };
    if (!is_banking_profile())
        m_extension_net_request->extensions_did_change();
    // A browser that crashed left a report that was recovered before the settings were read.
    if (m_settings->crash_report_sending() == CrashReportSending::NeverSend)
        CrashReportOutbox::the().discard_all();

    if (m_web_content_options.is_test_mode == IsTestMode::Yes) {
        TRY(m_settings->complete_first_run());
        m_settings->set_background_networking_enabled(false);
        m_settings->set_content_blocker_enabled(true);
        // NB: Tests start without the lists that a new profile subscribes to, which they would otherwise download.
        Vector<String> built_in_lists;
        for (auto const& list : m_settings->content_blocker_lists()) {
            if (list.built_in && list.enabled)
                built_in_lists.append(list.identifier);
        }
        for (auto const& identifier : built_in_lists)
            m_settings->set_content_blocker_list_enabled(identifier, false);
    }
    // NB: A browser run by tests or automation never reaches the push service, which would subscribe for real.
    m_push_service = PushService::create(profile().paths().data, use_system_keystore, is_automated ? PushService::MayReachService::No : PushService::MayReachService::Yes);
    m_push_service->on_message = [](PushSubscriptionRecord const& subscription, Optional<ByteBuffer> data) {
        if (!deliver_push_message(subscription.scope, data))
            the().deliver_push_message_through_host(subscription.scope, move(data));
    };

    m_browser_options.urls = sanitize_urls(m_browser_options.raw_urls);
    m_request_server_options.cache_path = profile().paths().cache;
    m_web_content_options.cache_path = profile().paths().cache;

    m_content_blocker_lists_directory = LexicalPath::join(profile().paths().data, "ContentBlocking/Lists"sv).string();
    rebuild_content_blocker_list_paths();

    if (!m_settings->first_run_complete() && !m_browser_options.headless_mode.has_value()
        && !m_browser_options.webdriver_browser_endpoint.has_value()) {
        if (m_browser_options.raw_urls.is_empty())
            m_browser_options.urls = { URL::about_welcome() };
        else if (!m_browser_options.urls.contains_slow(URL::about_welcome()))
            m_browser_options.urls.prepend(URL::about_welcome());
    }

    m_font_service = FontService::create(m_browser_options.additional_font_directories);

    // Test mode implies experimental interfaces and internals object are exposed and the Skia CPU backend is used.
    if (m_web_content_options.is_test_mode == IsTestMode::Yes) {
        m_web_content_options.expose_experimental_interfaces = ExposeExperimentalInterfaces::Yes;
        m_web_content_options.expose_internals_object = ExposeInternalsObject::Yes;
        m_web_content_options.force_cpu_painting = ForceCPUPainting::Yes;
    }

    m_feature_overrides.disabled = move(disabled_features);
    m_feature_overrides.force_enabled = move(force_enabled_features);
    if (m_web_content_options.force_cpu_painting == ForceCPUPainting::Yes)
        m_feature_overrides.disabled.set(PlatformFeatures::Feature::GpuPainting);
    // Test results must not depend on the machine's GPU.
    if (m_web_content_options.is_test_mode == IsTestMode::Yes)
        m_feature_overrides.force_enabled.clear();

    if (m_web_content_options.file_scheme_urls_have_tuple_origins == FileSchemeUrlsHaveTupleOrigins::Yes)
        URL::set_file_scheme_urls_have_tuple_origins();

    // NB: The index of the content blocker lists is built on a thread that hands it back through the event loop, so the
    //     loop must exist before the lists are loaded. Browsers started headless or by WebDriver have none yet here.
    if (!m_event_loop)
        m_event_loop = &create_platform_event_loop();

    if (auto result = load_content_blocker_lists(); result.is_error()) {
        warnln("\033[31;1mUnable to load all content blocker lists:\033[0m {}", result.error());
        warnln("    Configured lists: {}", m_browser_options.content_blocker_list_paths);
    }
    // NB: The background pages of extensions start as the browser has started, each in a hidden page of its own.
    Core::deferred_invoke([] {
        if (has_extension_host() && !the().m_extension_store->extensions().is_empty())
            the().m_extension_host->start_background_pages();
        if (has_extension_host() && !the().is_banking_profile())
            ExtensionUpdater::the().start();
    });
    if (captures_browser_crashes())
        CrashReportOutbox::the().start_removing_expired_reports();

    // NB: The host's thread makes an event loop, which would install the default event loop manager if the platform
    //     one were not installed yet.
    m_font_service_host = FontServiceHost::create(*m_font_service);
    if (m_stats_log)
        m_stats_log->start_sampling();
    TRY(launch_services());

    // NB: The lists of the protection from phishing are checked for news twice a day, as their pages change quickly.
    m_safe_browsing_update_timer = Core::Timer::create_repeating(AK::Duration::from_seconds(60 * 60), [this] {
        start_safe_browsing_update();
    });
    m_safe_browsing_update_timer->start();
    start_safe_browsing_update();

    // The Certificate Transparency log list comes from Google once a day; a list that got too old checks nothing until
    // a new one arrives, and the settings say so.
    if (has_profile() && m_web_content_options.is_test_mode == IsTestMode::No) {
        // NB: Like every connection the browser makes on its own, it waits while the user turned those off.
        auto update_log_list = [] {
            if (settings().background_networking_enabled())
                CertificateTransparency::update(profile().paths().data, CertificateTransparency::Force::No, [](auto) { });
        };
        m_certificate_transparency_update_timer = Core::Timer::create_repeating(AK::Duration::from_seconds(6 * 60 * 60), [update_log_list] { update_log_list(); });
        m_certificate_transparency_update_timer->start();
        update_log_list();

        // Mozilla's CRLite revocation filters change several times a day; network processes started afterwards use them.
        auto update_revocation_filters = [] {
            if (settings().background_networking_enabled())
                CRLiteUpdate::update(profile().paths().data);
        };
        m_crlite_update_timer = Core::Timer::create_repeating(AK::Duration::from_seconds(60 * 60), [update_revocation_filters] { update_revocation_filters(); });
        m_crlite_update_timer->start();
        update_revocation_filters();
    }

    if (m_browser_options.enable_content_blocker == EnableContentBlocker::Yes) {
        m_content_blocker_list_update_timer = Core::Timer::create_repeating(AK::Duration::from_seconds(24 * 60 * 60), [this] {
            start_content_blocker_list_update(ContentBlockerListUpdateTrigger::Automatic);
        });
        m_content_blocker_list_update_timer->start();
        start_content_blocker_list_update(ContentBlockerListUpdateTrigger::Automatic);
    }

#if defined(LADYBIRD_HAS_UPDATE_CHECK)
    // Every profile of this installation shares when it last checked for updates. A temporary profile only checks when
    // the user asks it to.
    if (!m_browser_options.headless_mode.has_value() && !m_browser_options.webdriver_browser_endpoint.has_value()) {
        m_update_checker = make<UpdateChecker>(LexicalPath::join(m_instance_data_directory, "UpdateCheck.json"sv).string());
        m_update_checker->on_result = [this](UpdateCheckResult const& result, UpdateCheckTrigger trigger) {
            display_update_check_result(result, trigger);
        };
        if (!profile().is_temporary())
            m_update_checker->start();
    }
#endif

    initialize_page_options();

    return {};
}

ErrorOr<void> Application::create_profile([[maybe_unused]] Optional<StringView> profile_name, [[maybe_unused]] Optional<StringView> profile_path, [[maybe_unused]] bool temporary_profile)
{
#if !defined(AK_OS_ANDROID)
    ProfileSelection profile_selection { .temporary = temporary_profile };

    if (profile_name.has_value())
        profile_selection.name = profile_name->to_byte_string();
    if (profile_path.has_value())
        profile_selection.path = profile_path->to_byte_string();

    if (m_web_content_options.is_test_mode == IsTestMode::Yes) {
        if (profile_name.has_value() || profile_path.has_value())
            return Error::from_string_literal("Test mode cannot be combined with a persistent profile selector");
        profile_selection.temporary = true;
    }
#endif

    ProfileRoots profile_roots {
        .config = Core::StandardPaths::config_directory(),
        .data = Core::StandardPaths::user_data_directory(),
        .cache = Core::StandardPaths::cache_directory(),
        .runtime = TRY(Core::StandardPaths::runtime_directory()),
        .temporary = Core::StandardPaths::tempfile_directory(),
    };
#if defined(AK_OS_WINDOWS)
    // These StandardPaths values already contain "Ladybird" on Windows. Use their parents as the platform roots for profile layouts.
    profile_roots.data = LexicalPath { profile_roots.data }.parent().string();
    profile_roots.cache = LexicalPath { profile_roots.cache }.parent().string();
#endif

    m_instance_data_directory = LexicalPath::join(profile_roots.data, "Ladybird"sv).string();
    m_profile_roots = profile_roots;

#if defined(AK_OS_ANDROID)
    m_profile = TRY(Profile::create_legacy(profile_roots));
#else
    m_profile = TRY(Profile::create(profile_selection, profile_roots));
#endif

    auto const& paths = m_profile->paths();
    auto root_for_tests = m_web_content_options.is_test_mode == IsTestMode::Yes ? m_browser_options.local_file_root_for_tests : Optional<ByteString> {};
    m_local_file_grant_policy = LocalFileGrantPolicy {
        Core::StandardPaths::home_directory(),
        { paths.config, paths.data, paths.cache, paths.runtime, paths.identity, m_instance_data_directory },
        move(root_for_tests),
    };
    m_download_directory_policy = DownloadDirectoryPolicy::for_current_user({ paths.config, paths.data, paths.cache, paths.runtime, paths.identity, m_instance_data_directory });

    return {};
}

void Application::create_mach_port_server([[maybe_unused]] ByteString const& profile_identity)
{
#if defined(AK_OS_MACOS)
    auto mach_process_name = ByteString::formatted("Ladybird-{}", profile_identity);
    m_mach_port_server = make<IPC::MachBootstrapListener>(mach_server_name_for_process(mach_process_name, Core::System::getpid()));
    set_mach_server_name(m_mach_port_server->server_port_name());

    m_mach_port_server->on_bootstrap_request = [this](IPC::MachBootstrapListener::BootstrapRequest request) {
        auto result = m_transport_bootstrap_server.handle_bootstrap_request(request.pid, move(request.reply_port));
        if (result.is_error()) {
            dbgln("Unable to bootstrap helper process {}: {}", request.pid, result.error());
            return;
        }
        result.release_value().visit(
            [this, pid = request.pid, task_name_port = move(request.task_name_port)](IPC::TransportBootstrapMachServer::ChildTransportHandled) mutable {
                // The child sends its task name port before Process::spawn() returns, so it cannot be added to the process
                // manager yet. Install the port once control returns to the browser event loop.
                VERIFY(m_event_loop);
                m_event_loop->deferred_invoke([this, pid, task_name_port = move(task_name_port)]() mutable {
                    set_process_task_name_port(pid, move(task_name_port));
                });
            },
            [this](IPC::TransportBootstrapMachServer::OnDemandTransport& transport) {
                if (!m_on_browser_process_transport)
                    return;

                VERIFY(m_event_loop);
                m_event_loop->deferred_invoke([this, transport = move(transport.ports)]() mutable {
                    if (!m_on_browser_process_transport)
                        return;
                    m_on_browser_process_transport(make<IPC::Transport>(move(transport.receive_right), move(transport.send_right)));
                });
            });
    };
#endif
}

ByteString Application::content_blocker_list_path(StringView identifier) const
{
    return LexicalPath::join(m_content_blocker_lists_directory, ByteString::formatted("{}.txt", identifier)).string();
}

Optional<UnixDateTime> Application::content_blocker_list_last_updated_at(StringView identifier) const
{
    if (auto file_status = Core::File::stat(content_blocker_list_path(identifier)); !file_status.is_error())
        return UnixDateTime::from_seconds_since_epoch(file_status.value().st_mtime);
    return {};
}

void Application::rebuild_content_blocker_list_paths()
{
    m_browser_options.content_blocker_list_paths = m_explicit_content_blocker_list_paths;

    m_trusted_content_blocker_list_paths.clear();

    for (auto const& list : m_settings->content_blocker_lists()) {
        auto path = content_blocker_list_path(list.identifier);
        if (!list.enabled || !FileSystem::is_regular_file(path))
            continue;
        if (is_trusted_content_blocker_list(list))
            m_trusted_content_blocker_list_paths.set(path);
        m_browser_options.content_blocker_list_paths.append(move(path));
    }
}

// Only the built-in lists of uBlock Origin, from its own site, are trusted, as they are in uBlock Origin itself.
bool Application::is_trusted_content_blocker_list(ContentBlockerList const& list)
{
    if (!list.built_in || !list.identifier.starts_with_bytes("uBlock"sv) || !list.url.has_value())
        return false;
    auto const& url = *list.url;
    return url.scheme() == "https"sv && url.serialized_host() == "ublockorigin.github.io"sv && url.path_segment_count() >= 1
        && url.path_segment_at_index(0) == "uAssets"sv;
}

static constexpr auto trusted_content_blocker_rules_begin = "!#dumango-trusted-begin\n"sv;
static constexpr auto trusted_content_blocker_rules_end = "!#dumango-trusted-end\n"sv;

// Lines that would mark rules as trusted are made into plain comments, wherever a list has them from.
static void neutralize_trusted_content_blocker_markers(Bytes bytes)
{
    static constexpr auto marker = "!#dumango"sv;
    for (size_t offset = 0; offset + marker.length() <= bytes.size(); ++offset) {
        if (offset != 0 && bytes[offset - 1] != '\n' && bytes[offset - 1] != '\r')
            continue;
        if (StringView { bytes.slice(offset, marker.length()) } == marker)
            bytes[offset + 1] = '-';
    }
}

ErrorOr<bool> Application::load_content_blocker_lists()
{
    auto custom_filters = m_settings->custom_content_blocker_filters();
    if (m_browser_options.content_blocker_list_paths.is_empty() && custom_filters.is_empty()) {
        if (m_content_blocker_rules_digest.has_value() && m_content_blocker_rules_digest->is_empty())
            return false;
        m_content_blocker_list_buffer = TRY(Core::ImmutableSharedBuffer::create_copy({}));
        m_content_blocker_rules_digest = ByteBuffer {};
        ++m_content_blocker_index_generation;
        return true;
    }

    Checked<size_t> total_size = 0;
    for (auto const& path : m_browser_options.content_blocker_list_paths) {
        auto file = TRY(Core::File::open(path, Core::File::OpenMode::Read));
        total_size += TRY(file->size());
        total_size += 1;
        if (m_trusted_content_blocker_list_paths.contains(path)) {
            total_size += trusted_content_blocker_rules_begin.length();
            total_size += trusted_content_blocker_rules_end.length();
        }
    }
    total_size += custom_filters.bytes().size();
    total_size += 1;

    if (total_size.has_overflow() || total_size.value() > maximum_combined_content_blocker_list_size)
        return Error::from_string_literal("Content blocker lists are too large");

    auto rules = TRY(ByteBuffer::create_uninitialized(total_size.value()));
    auto bytes = rules.bytes();
    size_t offset = 0;

    auto append = [&](StringView text) {
        text.bytes().copy_to(bytes.slice(offset));
        offset += text.length();
    };
    for (auto const& path : m_browser_options.content_blocker_list_paths) {
        auto file = TRY(Core::File::open(path, Core::File::OpenMode::Read));
        auto file_size = TRY(file->size());
        bool trusted = m_trusted_content_blocker_list_paths.contains(path);
        if (trusted)
            append(trusted_content_blocker_rules_begin);
        auto contents = bytes.slice(offset, file_size);
        TRY(file->read_until_filled(contents));
        neutralize_trusted_content_blocker_markers(contents);
        offset += file_size;
        bytes[offset++] = '\n';
        if (trusted)
            append(trusted_content_blocker_rules_end);
    }
    custom_filters.bytes().copy_to(bytes.slice(offset));
    neutralize_trusted_content_blocker_markers(bytes.slice(offset, custom_filters.bytes().size()));
    offset += custom_filters.bytes().size();
    bytes[offset++] = '\n';
    VERIFY(offset == bytes.size());

    auto digest = Crypto::Hash::digest(Crypto::Hash::HashKind::SHA256, rules.bytes());
    if (m_content_blocker_rules_digest.has_value() && m_content_blocker_rules_digest->bytes() == digest.bytes())
        return false;

    auto digest_copy = TRY(ByteBuffer::copy(digest.bytes()));
    if (auto index = load_content_blocker_index(digest_copy); index.has_value()) {
        ++m_content_blocker_index_generation;
        m_content_blocker_list_buffer = index.release_value();
        m_content_blocker_rules_digest = move(digest_copy);
        return true;
    }

    m_content_blocker_list_buffer = TRY(Core::ImmutableSharedBuffer::create_copy(rules.bytes()));
    m_content_blocker_rules_digest = move(digest_copy);
    prepare_content_blocker_index(move(rules));
    return true;
}

// The index sits beside the lists, keyed by a digest of the rules it was built from.
ByteString Application::content_blocker_index_path() const
{
    return LexicalPath::join(LexicalPath { m_content_blocker_lists_directory }.dirname(), "Index.bin"sv).string();
}

static constexpr size_t content_blocker_index_digest_size = 32;

// OPTIMIZATION: Each renderer would parse the rules into an engine of its own, which takes about 75 ms for the default
//               lists. The index holds that engine, so a renderer loads it in a few milliseconds. An index from the last
//               run is used at once when the rules are the same; otherwise renderers get the rules until a new index is
//               built on another thread, and the index is kept for the next run.
//               All renderers read the same copy of the index, about 8 MB for the default lists.
Optional<Core::ImmutableSharedBuffer> Application::load_content_blocker_index(ReadonlyBytes rules_digest) const
{
    auto file = Core::File::open(content_blocker_index_path(), Core::File::OpenMode::Read);
    if (file.is_error())
        return {};
    auto contents = file.value()->read_until_eof();
    if (contents.is_error() || contents.value().size() <= content_blocker_index_digest_size)
        return {};
    auto stored = contents.value().bytes();
    auto index = stored.slice(content_blocker_index_digest_size);
    if (stored.trim(content_blocker_index_digest_size) != rules_digest || !content_blocker_index_is_valid(index))
        return {};
    auto buffer = Core::ImmutableSharedBuffer::create_copy(index);
    if (buffer.is_error())
        return {};
    return buffer.release_value();
}

void Application::prepare_content_blocker_index(ByteBuffer rules)
{
    auto generation = ++m_content_blocker_index_generation;

    if (m_content_blocker_index_thread && m_content_blocker_index_thread->needs_to_be_joined())
        (void)m_content_blocker_index_thread->join();

    auto event_loop = Core::EventLoop::current_weak();
    m_content_blocker_index_thread = Threading::Thread::construct("Content blocker index"sv, [this, generation, event_loop, rules = move(rules), digest = ByteBuffer::copy(m_content_blocker_rules_digest->bytes())]() mutable {
        auto index = build_content_blocker_index(rules.bytes());
        if (!index.has_value() || digest.is_error())
            return 0;

        // NB: The new file replaces the old one whole, so a renderer never loads half of one.
        auto path = content_blocker_index_path();
        auto temporary_path = ByteString::formatted("{}.new", path);
        if (auto file = Core::File::open(temporary_path, Core::File::OpenMode::Write | Core::File::OpenMode::Truncate); !file.is_error()) {
            auto written = file.value()->write_until_depleted(digest.value().bytes());
            if (!written.is_error())
                written = file.value()->write_until_depleted(index->bytes());
            file.value()->close();
            if (written.is_error() || FileSystem::move_file(path, temporary_path, FileSystem::PreserveMode::Nothing).is_error())
                (void)FileSystem::remove(temporary_path, FileSystem::RecursionMode::Disallowed);
        }

        auto buffer = Core::ImmutableSharedBuffer::create_copy(index->bytes());
        if (buffer.is_error())
            return 0;
        if (auto loop = event_loop->take(); loop.is_alive()) {
            loop->deferred_invoke([this, generation, buffer = buffer.release_value()]() mutable {
                did_build_content_blocker_index(generation, move(buffer));
            });
        }
        return 0;
    });
    m_content_blocker_index_thread->start();
}

// Renderers that have the rules keep the engine they built from them, which is the same; new renderers get the index.
void Application::did_build_content_blocker_index(u64 generation, Core::ImmutableSharedBuffer index)
{
    if (generation != m_content_blocker_index_generation)
        return;
    m_content_blocker_list_buffer = move(index);
}

void Application::start_content_blocker_list_update(ContentBlockerListUpdateTrigger trigger, Optional<StringView> requested_identifier)
{
    if (trigger == ContentBlockerListUpdateTrigger::Automatic && !m_settings->automatic_filter_list_updates_allowed())
        return;
    if (content_blocker_list_update_in_progress() && !requested_identifier.has_value())
        return;
    // NB: Each batch of updates starts a new run, which the settings show once the user asks for an update.
    if (!content_blocker_list_update_in_progress())
        m_content_blocker_run.clear();

    for (auto const& list : m_settings->content_blocker_lists()) {
        if (!list.enabled || !list.url.has_value() || (requested_identifier.has_value() && list.identifier != *requested_identifier))
            continue;
        if (m_active_content_blocker_list_update.has_value() && m_active_content_blocker_list_update->identifier == list.identifier)
            continue;
        if (any_of(m_pending_content_blocker_list_updates, [&](auto const& update) { return update.identifier == list.identifier; }))
            continue;
        auto updated_at = content_blocker_list_last_updated_at(list.identifier);
        if (trigger == ContentBlockerListUpdateTrigger::Automatic && updated_at.has_value() && UnixDateTime::now() - *updated_at < AK::Duration::from_seconds(24 * 60 * 60))
            continue;
        m_pending_content_blocker_list_updates.append({ list.identifier, list.name, *list.url, content_blocker_list_path(list.identifier), trigger });
        m_content_blocker_run.append({ .identifier = list.identifier, .name = list.name, .state = SafeBrowsingFeedStatus::State::Waiting, .rules = 0, .updated_at = {}, .error = {} });
    }

    if (!m_active_content_blocker_list_update.has_value())
        start_next_content_blocker_list_update();
}

void Application::start_next_content_blocker_list_update()
{
    m_pending_content_blocker_list_updates.remove_all_matching([&](auto const& update) {
        auto list = m_settings->content_blocker_list(update.identifier);
        return !list.has_value() || !list->enabled;
    });
    if (m_pending_content_blocker_list_updates.is_empty()) {
        if (exchange(m_content_blocker_list_update_had_success, false))
            apply_content_blocker_settings();
        return;
    }

    m_active_content_blocker_list_update = m_pending_content_blocker_list_updates.take_first();
    auto& update = *m_active_content_blocker_list_update;
    m_content_blocker_failure = {};
    m_content_blocker_outcome.clear();
    for (auto& status : m_content_blocker_run) {
        if (status.identifier == update.identifier)
            status.state = SafeBrowsingFeedStatus::State::Loading;
    }

    auto request_headers = HTTP::HeaderList::create();
    request_headers->set({ "User-Agent"sv, Web::default_user_agent });

    auto client = request_server_client();
    if (client.is_error()) {
        warnln("Unable to launch RequestServer: {}", client.error());
        m_content_blocker_failure = "Der Netzwerkdienst ist nicht verfügbar"_string;
        finish_current_content_blocker_list_update();
        return;
    }
    m_content_blocker_list_update_request = client.value()->start_request(
        "GET"sv, update.url, {}, *request_headers, {}, HTTP::CacheMode::NoStore,
        HTTP::Cookie::IncludeCredentials::No);
    if (!m_content_blocker_list_update_request) {
        warnln("Unable to start update request for {}", update.name);
        m_content_blocker_failure = "Die Anfrage ließ sich nicht starten"_string;
        finish_current_content_blocker_list_update();
        return;
    }

    auto timeout_ms = []() {
        if (auto value = Core::Environment::get("LADYBIRD_CONTENT_BLOCKER_LIST_UPDATE_TIMEOUT_MS"sv); value.has_value()) {
            if (auto parsed = value->to_number<int>(); parsed.has_value() && *parsed > 0)
                return *parsed;
        }

        return 30 * 1000;
    }();

    auto timeout = Core::Timer::create_single_shot(AK::Duration::from_milliseconds(timeout_ms), [this] {
        warnln("Content blocker list download timed out");
        m_content_blocker_failure = "Zeitüberschreitung nach 30 Sekunden"_string;
        stop_current_content_blocker_list_update_and_continue();
    });
    m_content_blocker_list_update_request->set_stop_callback([timeout] { timeout->stop(); });
    timeout->start();

    m_content_blocker_list_update_request->set_unbuffered_request_callbacks(
        [this](NonnullRefPtr<HTTP::HeaderList> headers, Optional<u32> response_code, Optional<String> const& reason_phrase, Requests::CacheState) {
            if (m_content_blocker_list_update_cancelled)
                return;
            if (response_code.has_value() && Web::Fetch::Infrastructure::is_redirect_status(*response_code)) {
                auto update = *m_active_content_blocker_list_update;
                auto location = headers->get("Location"sv);
                auto url = location.has_value() ? URL::Parser::basic_parse(*location, update.url) : Optional<URL::URL> {};
                if (url.has_value() && (url->scheme() == "https"sv || (url->scheme() == "http"sv && update.url.scheme() == "http"sv)) && update.redirect_count < 20) {
                    update.url = url.release_value();
                    ++update.redirect_count;
                    m_pending_content_blocker_list_updates.prepend(move(update));
                    stop_current_content_blocker_list_update_and_continue();
                    return;
                }
            }
            m_content_blocker_list_update_response_ok = response_code.has_value() && *response_code >= 200 && *response_code < 300;
            if (!m_content_blocker_list_update_response_ok) {
                warnln("Unable to update content blocker list: received HTTP status {} {}", response_code.value_or(0), reason_phrase.value_or(String {}));
                m_content_blocker_failure = MUST(String::formatted("Der Server antwortete mit Fehler {}", response_code.value_or(0)));
                stop_current_content_blocker_list_update_and_continue();
            }
        },
        [this](Requests::ResponseData data) {
            did_receive_content_blocker_list_update_data(data.bytes());
        },
        [this](Core::ImmutableBytes data) {
            did_receive_content_blocker_list_update_data(data.bytes());
        },
        [this, timeout](u64, Requests::RequestTimingInfo const&, Optional<Requests::NetworkError> network_error) {
            timeout->stop();
            VERIFY(m_active_content_blocker_list_update.has_value());
            if (network_error.has_value()) {
                warnln("Unable to update content blocker list: {}", Requests::network_error_to_string(*network_error));
                m_content_blocker_failure = "Keine Verbindung zum Server"_string;
            } else if (!m_content_blocker_list_update_cancelled && m_content_blocker_list_update_response_ok) {
                auto const& path = m_active_content_blocker_list_update->path;
                auto payload = m_content_blocker_list_update_payload.bytes();
                // NB: A list whose contents did not change since the last time is reported as up to date.
                auto unchanged = false;
                if (auto previous = Core::File::open(path, Core::File::OpenMode::Read); !previous.is_error()) {
                    if (auto contents = previous.value()->read_until_eof(); !contents.is_error())
                        unchanged = contents.value().bytes() == payload;
                }
                if (auto result = save_content_blocker_list(path, payload); result.is_error()) {
                    warnln("Unable to save content blocker list update: {}", result.error());
                    m_content_blocker_failure = "Die Liste ließ sich nicht speichern"_string;
                } else {
                    m_content_blocker_list_update_had_success = true;
                    m_content_blocker_outcome = unchanged ? SafeBrowsingFeedStatus::State::AlreadyCurrent : SafeBrowsingFeedStatus::State::Updated;
                    // The rules of a filter list are its lines that are neither empty nor comments.
                    m_content_blocker_rules = 0;
                    for (auto line : StringView { payload }.lines()) {
                        auto rule = line.trim_whitespace();
                        if (!rule.is_empty() && !rule.starts_with('!') && !rule.starts_with('['))
                            ++m_content_blocker_rules;
                    }
                }
            }
            finish_current_content_blocker_list_update();
        });
}

void Application::did_receive_content_blocker_list_update_data(ReadonlyBytes data)
{
    if (m_content_blocker_list_update_cancelled)
        return;

    VERIFY(m_content_blocker_list_update_payload.size() <= maximum_content_blocker_list_size);
    if (data.size() > maximum_content_blocker_list_size - m_content_blocker_list_update_payload.size()) {
        warnln("Unable to update content blocker list: response exceeds {} bytes", maximum_content_blocker_list_size);
        m_content_blocker_failure = "Die Liste ist größer als 64 MiB"_string;
        stop_current_content_blocker_list_update_and_continue();
        return;
    }

    if (auto result = m_content_blocker_list_update_payload.try_append(data); result.is_error()) {
        warnln("Unable to update content blocker list: {}", result.error());
        stop_current_content_blocker_list_update_and_continue();
    }
}

void Application::stop_current_content_blocker_list_update_and_continue()
{
    if (!m_content_blocker_list_update_request || m_content_blocker_list_update_cancelled)
        return;

    m_content_blocker_list_update_cancelled = true;
    m_content_blocker_list_update_request->stop();
    finish_current_content_blocker_list_update();
}

void Application::finish_current_content_blocker_list_update()
{
    Core::deferred_invoke([this, request = m_content_blocker_list_update_request] {
        if (m_content_blocker_list_update_request != request)
            return;
        if (m_active_content_blocker_list_update.has_value()) {
            auto const& identifier = m_active_content_blocker_list_update->identifier;
            // NB: A list that moved is asked for again at its new address, and is still loading.
            auto redirected = any_of(m_pending_content_blocker_list_updates, [&](auto const& update) { return update.identifier == identifier; });
            for (auto& status : m_content_blocker_run) {
                if (status.identifier != identifier || redirected)
                    continue;
                status.state = m_content_blocker_outcome.value_or(SafeBrowsingFeedStatus::State::Failed);
                status.updated_at = UnixDateTime::now();
                if (m_content_blocker_outcome.has_value())
                    status.rules = m_content_blocker_rules;
                else
                    status.error = m_content_blocker_failure.is_empty() ? "Unbekannter Fehler"_string : m_content_blocker_failure;
            }
        }
        m_content_blocker_list_update_request = nullptr;
        m_active_content_blocker_list_update.clear();
        m_content_blocker_list_update_payload.clear();
        m_content_blocker_list_update_response_ok = false;
        m_content_blocker_list_update_cancelled = false;
        start_next_content_blocker_list_update();
    });
}

ErrorOr<void> Application::save_content_blocker_list(ByteString const& path, ReadonlyBytes contents)
{
    TRY(Core::Directory::create(m_content_blocker_lists_directory, Core::Directory::CreateDirectories::Yes));
    auto temporary_path = ByteString::formatted("{}.tmp", path);
    {
        auto file = TRY(Core::File::open(temporary_path, Core::File::OpenMode::Write));
        TRY(file->write_until_depleted(contents));
    }
    return FileSystem::move_file(path, temporary_path);
}

ErrorOr<void> Application::import_local_content_blocker_list(String name, String contents)
{
    if (contents.bytes().size() > maximum_content_blocker_list_size)
        return Error::from_string_literal("Content blocker list exceeds 64 MiB");

    auto identifier = m_settings->add_content_blocker_list(move(name));
    auto result = save_content_blocker_list(content_blocker_list_path(identifier), contents.bytes());
    if (result.is_error()) {
        m_settings->remove_content_blocker_list(identifier);
        return result.release_error();
    }

    apply_content_blocker_settings();
    return {};
}

void Application::remove_content_blocker_list(Badge<SettingsUI>, StringView identifier)
{
    if (!m_settings->remove_content_blocker_list(identifier))
        return;
    m_pending_content_blocker_list_updates.remove_all_matching([&](auto const& update) { return update.identifier == identifier; });
    if (m_active_content_blocker_list_update.has_value() && m_active_content_blocker_list_update->identifier == identifier)
        stop_current_content_blocker_list_update_and_continue();
    (void)FileSystem::remove(content_blocker_list_path(identifier), FileSystem::RecursionMode::Disallowed);
}

void Application::open_url_in_new_tab(URL::URL const& url, Web::HTML::ActivateTab activate_tab, ViewImplementation const* source_view) const
{
    if (auto view = open_blank_new_tab(activate_tab, source_view); view.has_value())
        view->load_from_browser_ui(url);
}

void Application::read_clipboard_text(ClipboardType type, Function<void(Utf16String)> on_read) const
{
    on_read(clipboard_text(type));
}

void Application::read_clipboard_item(Function<void(Web::Clipboard::SystemClipboardItem)> on_read) const
{
    on_read(clipboard_item());
}

void Application::activate_or_open_tab_with_url(URL::URL const& url) const
{
    if (auto view = activate_tab_with_url(url, URL::ExcludeFragment::Yes); view.has_value())
        view->load_from_browser_ui(url);
    else
        open_url_in_new_tab(url, Web::HTML::ActivateTab::Yes);
}

void Application::open_navigation_in_new_tab(Web::HTML::PreparedNavigationDescriptor navigation, Web::HTML::ActivateTab activate_tab, ViewImplementation const* source_view) const
{
    if (auto view = open_blank_new_tab(activate_tab, source_view); view.has_value())
        view->load(move(navigation));
}

void Application::open_urls_in_new_tabs(ReadonlySpan<URL::URL> urls) const
{
    for (auto const& url : urls)
        open_url_in_new_tab(url, Web::HTML::ActivateTab::No);
}

ErrorOr<NonnullRefPtr<WebContentClient>> Application::create_web_content_client(BrowsingSession& session, Web::PageId initial_page_id, Optional<Web::HTML::CrossProcessId> navigable_to_adopt, Optional<Web::HTML::CrossProcessId> initial_document_state_id, Vector<Web::HTML::RemoteNavigableDescriptor> remote_navigables, Optional<Web::HTML::SessionHistoryEntryDescriptor> canonical_initial_history_entry, Web::HTML::VisibilityState system_visibility_state)
{
    auto cross_process_id_allocator = allocate_cross_process_id_allocator();
    auto root_navigable_id = navigable_to_adopt.has_value() ? *navigable_to_adopt : cross_process_id_allocator.allocate();
    if (!initial_document_state_id.has_value())
        initial_document_state_id = cross_process_id_allocator.allocate();
    auto initial_document_id = cross_process_id_allocator.allocate();

    auto client = TRY(WebView::launch_web_content_process(session, initial_page_id, root_navigable_id));
    // A process launched while there is no Compositor is connected to it along with every other process once it is up.
    if (m_compositor_client)
        TRY(connect_web_content_to_compositor(*client));

    // A tab's first process creates its traversable from this entry. A process hosting a navigable of an existing tab
    // stands in for the canonical current entry.
    auto initial_history_entry = [&] {
        if (canonical_initial_history_entry.has_value())
            return canonical_initial_history_entry.release_value();
        // The UI process determines the origin of the traversable's first document, which has no creator, before the
        // process creates it.
        auto entry = Web::HTML::create_initial_session_history_entry_descriptor(*initial_document_state_id, {}, {});
        entry.document_state.origin = URL::Origin::create_opaque();
        return entry;
    }();
    client->async_initialize(initial_page_id, move(remote_navigables), root_navigable_id, cross_process_id_allocator, initial_history_entry, initial_document_id, system_visibility_state);

    if (!navigable_to_adopt.has_value())
        client->set_initial_top_level_history_entry({}, move(initial_history_entry), initial_document_id);

    TRY(client->request_server_site_bindings().connect(session));
    client->async_set_site_compatibility_data(m_site_compatibility_data);
    // NB: Private windows run no extensions, as in other browsers.
    if (m_extension_store && session.is_private() == IsPrivate::No)
        client->async_set_extension_content_scripts_active(m_extension_store->has_enabled_content_scripts());
    send_extension_net_request_rules(*client);
    // A process learns a site's permissions only when it shows that site and asks; at launch, just the defaults.
    client->async_set_permission_snapshot(client->session().permission_manager->snapshot_for({}));

    // NB: A WebDriver BiDi session gives its state to every process hosting web content when it changes.
    if (auto* webdriver_bidi = WebDriverBiDi::the(); webdriver_bidi && webdriver_bidi->session_state().is_active)
        webdriver_bidi->push_session_state_for_client(*client);

    if (m_content_blocker_list_buffer.has_value())
        client->async_set_content_blockers(*m_content_blocker_list_buffer);

    m_web_content_clients.set(client);
    return client;
}

ErrorOr<void> Application::reload_site_compatibility_data()
{
    auto data = TRY(load_site_compatibility_data());
    m_site_compatibility_data = move(data);

    WebContentClient::for_each_client([&](auto& client) {
        client.async_set_site_compatibility_data(m_site_compatibility_data);
        return IterationDecision::Continue;
    });
    WorkerAgentManager::the().update_site_compatibility_data(m_site_compatibility_data);
    return {};
}

Web::PageId Application::allocate_page_id()
{
    VERIFY(m_next_page_or_compositor_context_id > 0);
    return Web::PageId { m_next_page_or_compositor_context_id++ };
}

Web::HTML::CrossProcessIdAllocator Application::allocate_cross_process_id_allocator()
{
    VERIFY(m_next_cross_process_id_namespace > 0);
    return Web::HTML::CrossProcessIdAllocator { .namespace_id = m_next_cross_process_id_namespace++ };
}

Web::HTML::CrossProcessId Application::allocate_ui_process_cross_process_id()
{
    return m_ui_process_cross_process_id_allocator.allocate();
}

NonnullRefPtr<BrowsingSession> Application::session_for_new_view(IsPrivate is_private)
{
    if (is_private == IsPrivate::No)
        return *the().m_default_session;

    if (auto session = the().m_private_session.strong_ref())
        return *session;

    auto session = BrowsingSession::create(IsPrivate::Yes);
    session->permission_manager = PermissionManager::create_for_private_session(*the().m_default_session->permission_manager);
    session->permission_manager->register_observer(*the().m_permission_manager_observer);
    session->permission_manager->on_deadlines_changed = [] { the().schedule_permission_expiry(); };
    the().m_private_session = session;
    return session;
}

void Application::did_connect_request_server_client(int client_id, BrowsingSession& session, RequestServer::SiteBinding site_binding)
{
    m_request_server_client_sessions.set(client_id, session.make_weak_ptr());
    if (site_binding == RequestServer::SiteBinding::Unrestricted)
        m_unrestricted_request_server_clients.set(client_id);
}

void Application::did_disconnect_request_server_client(int client_id)
{
    m_request_server_client_sessions.remove(client_id);
    m_unrestricted_request_server_clients.remove(client_id);

    WebContentClient::for_each_client([&](WebContentClient& client) {
        client.request_server_site_bindings().did_disconnect(client_id);
        return IterationDecision::Continue;
    });
    WorkerAgentManager::the().for_each_request_server_site_bindings([&](RequestServerSiteBindings& bindings) {
        bindings.did_disconnect(client_id);
        return IterationDecision::Continue;
    });
}

bool Application::request_server_client_may_use_cookies_in(int client_id, URL::URL const& url, Optional<HTTP::Cookie::PartitionContext> const& context) const
{
    if (m_unrestricted_request_server_clients.contains(client_id))
        return true;

    // NB: A bound client makes a request without a context for a document under a top-level document with an opaque
    //     origin. That is a third-party context of no site, which has no cookies.
    if (!context.has_value())
        return false;

    bool may_use_cookies = false;
    auto check_bindings = [&](RequestServerSiteBindings& bindings) {
        if (!bindings.has_client(client_id))
            return IterationDecision::Continue;
        may_use_cookies = bindings.may_use_cookies_under(client_id, context->top_level_site, url);
        return IterationDecision::Break;
    };
    WebContentClient::for_each_client([&](WebContentClient& client) { return check_bindings(client.request_server_site_bindings()); });
    WorkerAgentManager::the().for_each_request_server_site_bindings([&](RequestServerSiteBindings& bindings) { return check_bindings(bindings); });
    return may_use_cookies;
}

Vector<int> Application::request_server_client_ids_for_testing(BrowsingSession const& session) const
{
    Vector<int> client_ids;
    for (auto const& [client_id, client_session] : m_request_server_client_sessions) {
        if (client_session.ptr() == &session)
            client_ids.append(client_id);
    }
    return client_ids;
}

RefPtr<BrowsingSession> Application::session_for_request_server_client(int client_id) const
{
    if (auto it = m_request_server_client_sessions.find(client_id); it != m_request_server_client_sessions.end())
        return it->value.strong_ref();
    return {};
}

WebDriverBrowserConnection* Application::webdriver_browser_connection()
{
    if (!m_browser_options.webdriver_browser_endpoint.has_value() || m_webdriver_browser_connection_failed)
        return nullptr;

    if (!m_webdriver_browser_connection) {
        auto connection = WebDriverBrowserConnection::connect(*m_browser_options.webdriver_browser_endpoint);
        if (connection.is_error()) {
            warnln("Unable to connect the browser to WebDriver: {}", connection.error());
            m_webdriver_browser_connection_failed = true;
            return nullptr;
        }
        m_webdriver_browser_connection = connection.release_value();
    }

    return m_webdriver_browser_connection.ptr();
}

void Application::run_browser_ui_test_command(String const&, JsonValue, Function<void(Web::WebDriver::Response)> on_complete)
{
    on_complete(Web::WebDriver::Error::from_code(Web::WebDriver::ErrorCode::UnsupportedOperation, "This browser has no interface commands for tests"sv));
}

void Application::notify_webdriver_window_created(String const& handle)
{
    if (auto* connection = webdriver_browser_connection())
        connection->async_did_create_window(handle);
}

void Application::notify_webdriver_window_closed(String const& handle)
{
    if (auto* connection = webdriver_browser_connection())
        connection->async_did_close_window(handle);
}

void Application::webdriver_browser_connection_died(Badge<WebDriverBrowserConnection>)
{
    m_webdriver_browser_connection = nullptr;
    m_webdriver_browser_connection_failed = true;
}

void Application::push_webdriver_session_config(ViewImplementation& view)
{
    view.traversable().for_each_hosting_page([&](WebContentPage& page) {
        push_webdriver_session_config(page);
    });
}

void Application::push_webdriver_session_config(WebContentPage& page)
{
    auto const& config = m_webdriver_session_config;
    page.async_set_webdriver_session_config(config.user_prompt_handler, config.page_load_strategy, config.strict_file_interactability, config.timeouts);
}

void Application::update_webdriver_session_config(Badge<WebDriverBrowserConnection>, Function<void(WebDriverSessionConfig&)> update)
{
    update(m_webdriver_session_config);

    ViewImplementation::for_each_view([&](ViewImplementation& view) {
        push_webdriver_session_config(view);
        return IterationDecision::Continue;
    });
}

Optional<u64> Application::webdriver_page_load_timeout() const
{
    Web::WebDriver::TimeoutsConfiguration timeouts;
    (void)Web::WebDriver::json_deserialize_as_a_timeouts_configuration_into(m_webdriver_session_config.timeouts, timeouts);
    return timeouts.page_load_timeout;
}

void Application::complete_webdriver_content_command(u64 command_id, Web::WebDriver::Response response)
{
    if (auto* webdriver_bidi = WebDriverBiDi::the(); webdriver_bidi && webdriver_bidi->did_complete_content_command(command_id, response))
        return;

    if (m_webdriver_browser_connection)
        m_webdriver_browser_connection->async_command_complete(command_id, move(response));
}

void Application::reset_private_browsing_session(RunningPrivateDownloads running_downloads)
{
    m_file_downloader.discard_private_downloads(running_downloads == RunningPrivateDownloads::Finish ? FileDownloader::RunningDownloads::Finish : FileDownloader::RunningDownloads::Cancel);

    // RequestServer answers our own private client with the cookies of the session it was created for, so the next
    // private request made by the UI process needs a client of the new session.

    // NB: Those views own the session until they are deleted, so let go of it here. The private window opened next
    //     starts a new one rather than picking up what this was asked to clear.
    m_private_session.clear();
    WorkerAgentManager::the().remove_private_workers_without_owners();
}

Web::CompositorContextId Application::allocate_compositor_context_id()
{
    VERIFY(m_next_page_or_compositor_context_id > 0);
    return Web::CompositorContextId { m_next_page_or_compositor_context_id++ };
}

template<typename Client>
static bool can_send_compositor_process_ipc(RefPtr<Client> const& compositor_client)
{
    if (!compositor_client)
        return false;
    return compositor_client->is_open();
}

ErrorOr<void> Application::connect_web_content_to_compositor(WebContentClient& web_content_client)
{
    if (web_content_client.compositor_connection_id({}).has_value())
        return {};

    if (!m_compositor_client)
        return Error::from_string_literal("Compositor process is not available");

    auto response_or_error = m_compositor_client->try_connect_web_content();
    if (response_or_error.is_error())
        return Error::from_string_literal("Compositor process disconnected while connecting WebContent");
    auto response = response_or_error.release_value();

    // The render clock channel is made here, so neither process is handed an end of the other's choosing.
    auto render_clock_channel = TRY(IPC::TransportHandle::create_pair());

    web_content_client.set_compositor_connection_id({}, response.web_content_connection_id());
    m_compositor_client->async_connect_render_clock(response.web_content_connection_id(), move(render_clock_channel.first));
    web_content_client.async_connect_to_compositor_process(response.take_handle(), move(render_clock_channel.second));
    return {};
}

bool Application::connect_video_presentation_to_compositor(WebContentClient& web_content_client, IPC::TransportHandle compositor_end)
{
    auto compositor_connection_id = web_content_client.compositor_connection_id({});
    if (!compositor_connection_id.has_value() || !can_send_compositor_process_ipc(m_compositor_client))
        return false;
    m_compositor_client->async_connect_video_presentation(*compositor_connection_id, move(compositor_end));
    return true;
}

ErrorOr<IPC::TransportHandle> Application::connect_new_compositor_canvas_client()
{
    if (!m_compositor_client)
        return Error::from_string_literal("Compositor process is not available");

    // The Compositor treats every renderer-side connection uniformly; canvas-only
    // clients (workers) simply never register navigable contexts, so the
    // returned connection id is not needed.
    auto response_or_error = m_compositor_client->try_connect_web_content();
    if (response_or_error.is_error())
        return Error::from_string_literal("Compositor process disconnected while connecting a canvas client");
    return response_or_error.release_value().take_handle();
}

void Application::register_compositor_context(WebContentClient& web_content_client, Web::CompositorContextId context_id, Optional<Web::PageId> page_id)
{
    if (!can_send_compositor_process_ipc(m_compositor_client))
        return;

    if (auto result = try_register_compositor_context(web_content_client, context_id, page_id); result.is_error())
        dbgln("Unable to register Compositor context: {}", result.error());
}

ErrorOr<void> Application::try_register_compositor_context(WebContentClient& web_content_client, Web::CompositorContextId context_id, Optional<Web::PageId> page_id)
{
    if (!m_compositor_client)
        return Error::from_string_literal("Compositor process is not available");
    if (!web_content_client.is_open())
        return {};

    auto web_content_connection_id = web_content_client.compositor_connection_id({});
    if (!web_content_connection_id.has_value()) {
        TRY(connect_web_content_to_compositor(web_content_client));
        web_content_connection_id = web_content_client.compositor_connection_id({});
    }
    VERIFY(web_content_connection_id.has_value());

    auto compositor_page_id = page_id.map([](Web::PageId id) { return id.value(); });
    auto result = m_compositor_client->try_create_context(context_id, compositor_page_id, *web_content_connection_id);
    if (result.is_error())
        return Error::from_string_literal("Compositor process disconnected while creating context");

    // A page's context presents its frames to us, and takes its input from us, through our presentation connection.
    if (page_id.has_value() && m_compositor_presentation_client) {
        if (m_compositor_client->try_bind_presentation(context_id, m_compositor_presentation_id).is_error())
            return Error::from_string_literal("Compositor process disconnected while binding context");
    }

    return {};
}

void Application::update_compositor_viewport(Web::CompositorContextId context_id, Gfx::IntSize viewport_size, double device_pixel_ratio, Compositing::WindowResizingInProgress window_resize_in_progress)
{
    if (!can_send_compositor_process_ipc(m_compositor_client))
        return;
    VERIFY(m_compositor_client);

    m_compositor_client->async_viewport_size_updated(context_id, viewport_size, device_pixel_ratio, window_resize_in_progress);
}

void Application::update_compositor_ui_overlays(Web::CompositorContextId context_id, Compositing::UIOverlays const& overlays)
{
    if (!can_send_compositor_process_ipc(m_compositor_client))
        return;
    VERIFY(m_compositor_client);

    m_compositor_client->async_set_ui_overlays(context_id, overlays);
}

void Application::update_compositor_high_dynamic_range_surfaces()
{
    if (!can_send_compositor_process_ipc(m_compositor_client))
        return;
    auto disabled = settings().config_variable_as_bool(ConfigVariableID::DisableHighDynamicRangeSurfaces);
    m_compositor_client->async_set_window_server_may_show_high_dynamic_range(!disabled);
}

void Application::update_compositor_display_metadata(Web::CompositorContextId context_id, Optional<u64> display_id, double refresh_rate)
{
    if (!can_send_compositor_process_ipc(m_compositor_client))
        return;
    VERIFY(m_compositor_client);

    m_compositor_client->async_set_display_metadata(context_id, display_id, sanitized_display_refresh_rate(refresh_rate));
}

void Application::update_compositor_context_visibility(Web::CompositorContextId context_id, Web::HTML::VisibilityState visibility_state)
{
    if (!can_send_compositor_process_ipc(m_compositor_client))
        return;
    VERIFY(m_compositor_client);

    auto context_visibility = visibility_state == Web::HTML::VisibilityState::Visible
        ? Compositing::ContextVisibility::Visible
        : Compositing::ContextVisibility::Hidden;
    m_compositor_client->async_set_context_visibility(context_id, context_visibility);
}

Optional<Application::RemoteLayer> Application::create_remote_layer()
{
    if (!m_compositor_presentation_client || !can_send_compositor_process_ipc(m_compositor_client))
        return {};
    VERIFY(m_compositor_client);

    auto remote_layer_id = m_next_remote_layer_id++;
    auto response = m_compositor_client->try_create_remote_layer(m_compositor_presentation_id, remote_layer_id);
    if (response.is_error())
        return {};
    auto host_handle = response.release_value();
    if (host_handle.kind == Compositing::RemoteLayerHostKind::None)
        return {};
#if defined(AK_OS_WINDOWS)
    if (host_handle.kind == Compositing::RemoteLayerHostKind::Win32ChildWindow && !is_window_of_compositor_process(host_handle.id)) {
        dbgln("Ignoring remote layer {}, whose window does not belong to the Compositor", remote_layer_id);
        m_compositor_client->async_destroy_remote_layer(remote_layer_id);
        return {};
    }
#endif
    return RemoteLayer { .id = remote_layer_id, .host_handle = host_handle };
}

#if defined(AK_OS_WINDOWS)
bool Application::is_window_of_compositor_process(u64 window_handle)
{
    DWORD window_process_id = 0;
    if (GetWindowThreadProcessId(reinterpret_cast<HWND>(static_cast<uintptr_t>(window_handle)), &window_process_id) == 0)
        return false;
    bool is_window_of_compositor_process = false;
    m_process_manager->for_each_process([&](Process& process) {
        if (process.type() == ProcessType::Compositor && process.pid() == static_cast<pid_t>(window_process_id))
            is_window_of_compositor_process = true;
    });
    return is_window_of_compositor_process;
}
#endif

void Application::destroy_remote_layer(u64 remote_layer_id)
{
    if (!can_send_compositor_process_ipc(m_compositor_client))
        return;
    VERIFY(m_compositor_client);

    m_compositor_client->async_destroy_remote_layer(remote_layer_id);
}

void Application::show_context_in_remote_layer(u64 remote_layer_id, Optional<Web::CompositorContextId> context_id)
{
    if (!can_send_compositor_process_ipc(m_compositor_client))
        return;
    VERIFY(m_compositor_client);

    m_compositor_client->async_show_context_in_remote_layer(remote_layer_id, context_id);
}

void Application::set_remote_layer_fit(u64 remote_layer_id, Optional<Gfx::IntSize> fit_within)
{
    if (!can_send_compositor_process_ipc(m_compositor_client))
        return;
    VERIFY(m_compositor_client);

    m_compositor_client->async_set_remote_layer_fit(remote_layer_id, fit_within);
}

void Application::begin_synchronized_resize(u64 remote_layer_id, u64 token)
{
    if (!can_send_compositor_process_ipc(m_compositor_client))
        return;
    VERIFY(m_compositor_client);

    m_compositor_client->async_begin_synchronized_resize(remote_layer_id, token);
}

void Application::await_synchronized_resize_frame(u64 remote_layer_id, u64 token, Gfx::IntSize size)
{
    if (!can_send_compositor_process_ipc(m_compositor_client))
        return;
    VERIFY(m_compositor_client);

    m_compositor_client->async_await_synchronized_resize_frame(remote_layer_id, token, size);
}

void Application::commit_synchronized_resize(u64 remote_layer_id, u64 token)
{
    if (!can_send_compositor_process_ipc(m_compositor_client))
        return;
    VERIFY(m_compositor_client);

    m_compositor_client->async_commit_synchronized_resize(remote_layer_id, token);
}

void Application::take_frame_snapshot(Web::CompositorContextId context_id, Function<void(Optional<Gfx::ShareableBitmap>)> callback)
{
    if (!m_compositor_presentation_client) {
        callback({});
        return;
    }
    m_compositor_presentation_client->take_frame_snapshot(context_id, move(callback));
}

void Application::update_compositor_context_presents_from_cpu_memory(Web::CompositorContextId context_id, bool presents_from_cpu_memory)
{
    if (!can_send_compositor_process_ipc(m_compositor_client))
        return;
    VERIFY(m_compositor_client);

    m_compositor_client->async_set_context_presents_from_cpu_memory(context_id, presents_from_cpu_memory);
}

void Application::update_compositor_context_scales_frames_to_fit(Web::CompositorContextId context_id, bool scales_frames_to_fit)
{
    if (!can_send_compositor_process_ipc(m_compositor_client))
        return;
    m_compositor_client->async_set_context_scales_frames_to_fit(context_id, scales_frames_to_fit);
}

bool Application::handle_and_dispatch_key_event_in_compositor(Web::CompositorContextId context_id, Web::KeyEvent const& event, bool allow_keyboard_scroll)
{
    if (!can_send_compositor_process_ipc(m_compositor_presentation_client))
        return false;
    VERIFY(m_compositor_presentation_client);

    m_compositor_presentation_client->async_handle_and_dispatch_key_event(context_id, event.clone_without_browser_data(), allow_keyboard_scroll);
    return true;
}

bool Application::handle_and_dispatch_pinch_event_in_compositor(Web::CompositorContextId context_id, Web::PinchEvent const& event)
{
    if (!can_send_compositor_process_ipc(m_compositor_presentation_client))
        return false;
    VERIFY(m_compositor_presentation_client);

    m_compositor_presentation_client->async_handle_and_dispatch_pinch_event(context_id, event);
    return true;
}

bool Application::handle_and_dispatch_mouse_event_in_compositor(Web::CompositorContextId context_id, Web::MouseEvent const& event)
{
    if (!can_send_compositor_process_ipc(m_compositor_presentation_client))
        return false;
    VERIFY(m_compositor_presentation_client);

    m_compositor_presentation_client->async_handle_and_dispatch_mouse_event(context_id, event.clone_without_browser_data());
    return true;
}

void Application::notify_compositor_presented_bitmap_ready_to_paint(Web::CompositorContextId context_id, i32 bitmap_id)
{
    if (!can_send_compositor_process_ipc(m_compositor_presentation_client))
        return;
    VERIFY(m_compositor_presentation_client);

    m_compositor_presentation_client->async_presented_bitmap_ready_to_paint(context_id, bitmap_id);
}

void Application::crash_compositor_process()
{
    if (!can_send_compositor_process_ipc(m_compositor_client)) {
        warnln("Unable to crash Compositor process: process is not available");
        return;
    }
    VERIFY(m_compositor_client);

    m_compositor_client->async_crash();
}

TabProcesses Application::tab_processes() const
{
    // The banking window keeps every origin in a process of its own, whatever the settings or debugging options say.
    if (is_banking_profile())
        return TabProcesses::PerOrigin;
    // Disable site isolation when debugging WebContent. Otherwise, the process swap may interfere with the gdb session.
    if (browser_options().debug_helper_processes.contains_slow(ProcessType::WebContent))
        return TabProcesses::PerTabWithoutSiteIsolation;
    return m_settings->tab_settings().tab_processes;
}

bool Application::tabs_may_share_processes() const
{
    // NB: Tests run side by side, and must not take each other's state with them.
    return m_web_content_options.is_test_mode == IsTestMode::No
        && tab_processes() != TabProcesses::PerTab;
}

ErrorOr<NonnullRefPtr<WebContentPage>> Application::open_page_for_new_tab(IsPrivate is_private)
{
    RefPtr<WebContentClient> web_content_client;
    if (is_private == IsPrivate::Yes) {
        web_content_client = TRY(create_web_content_client(session_for_new_view(IsPrivate::Yes), allocate_page_id()));
    } else if (auto spare = take_spare_web_content_process()) {
        web_content_client = move(spare);
        launch_spare_web_content_process();
    } else {
        launch_spare_web_content_process();
        web_content_client = TRY(create_web_content_client(default_session(), allocate_page_id()));
    }
    return web_content_client->open_initial_page_for_new_top_level_traversable();
}

RefPtr<WebContentClient> Application::take_spare_web_content_process()
{
    auto spare = move(m_spare_web_content_process);
    if (!spare || !spare->is_open())
        return nullptr;

    // A setting the process was launched with may have changed since, and the user expects it to apply from now on.
    if (m_spare_web_content_process_arguments != web_content_process_arguments(default_session())) {
        spare->close_server_if_unused();
        return nullptr;
    }

    if (auto process = m_process_manager->find_child(spare->child_id()); process.has_value())
        process->set_title(OptionalNone {});
    return spare;
}

RefPtr<WebContentClient> Application::take_spare_web_content_process_for_navigation(IsPrivate is_private)
{
    // NB: A process keeps to the session it was launched for, and the spare one belongs to the default session.
    if (is_private == IsPrivate::Yes)
        return nullptr;

    auto spare = take_spare_web_content_process();

    // The next one starts up after the page had the time to load, rather than at the same time.
    static constexpr int delay_in_milliseconds = 1500;
    if (!m_spare_web_content_process_timer)
        m_spare_web_content_process_timer = Core::Timer::create_single_shot(AK::Duration::from_milliseconds(delay_in_milliseconds), [this] { launch_spare_web_content_process(); });
    m_spare_web_content_process_timer->restart();
    return spare;
}

ErrorOr<NonnullRefPtr<WebContentClient>> Application::launch_web_content_process_without_page(BrowsingSession& session)
{
    return create_web_content_client(session, allocate_page_id());
}

ErrorOr<Application::ChildFrameWebContentProcess> Application::launch_child_frame_web_content_process(IsPrivate is_private, Vector<Web::HTML::RemoteNavigableDescriptor> remote_navigables, Web::HTML::CrossProcessId root_navigable_id, Web::HTML::SessionHistoryEntryDescriptor initial_history_entry, Web::HTML::VisibilityState system_visibility_state)
{
    auto page_id = allocate_page_id();
    auto initial_document_state_id = initial_history_entry.document_state.id;
    auto client = TRY(create_web_content_client(session_for_new_view(is_private), page_id, root_navigable_id, initial_document_state_id, move(remote_navigables), move(initial_history_entry), system_visibility_state));
    return ChildFrameWebContentProcess {
        .client = move(client),
        .page_id = page_id,
    };
}

void Application::launch_spare_web_content_process()
{
    // Spare WebContent processes inherit the active WebDriver endpoint, but they are not part of the
    // session and can race browser shutdown while bootstrapping.
    // NB: Page load measurements drive the browser through WebDriver and ask for what the user's browser does.
    static bool const keep_spare_with_webdriver = getenv("DUMANGO_TEST_SPARE_PROCESS_WITH_WEBDRIVER") != nullptr;
    if (browser_options().webdriver_browser_endpoint.has_value() && !keep_spare_with_webdriver)
        return;

    // Disable spare processes when debugging WebContent. Otherwise, it breaks running `gdb attach -p $(pidof WebContent)`.
    if (browser_options().debug_helper_processes.contains_slow(ProcessType::WebContent))
        return;
    // Disable spare processes when profiling WebContent. This reduces callgrind logging we are not interested in.
    if (browser_options().profile_helper_process == ProcessType::WebContent)
        return;

    if (m_spare_web_content_process || m_has_queued_task_to_launch_spare_web_content_process)
        return;
    m_has_queued_task_to_launch_spare_web_content_process = true;

    Core::deferred_invoke([this]() {
        m_has_queued_task_to_launch_spare_web_content_process = false;

        auto arguments = web_content_process_arguments(default_session());
        auto initial_page_id = allocate_page_id();
        auto web_content_client = create_web_content_client(default_session(), initial_page_id);
        if (web_content_client.is_error()) {
            dbgln("Unable to create spare web content client: {}", web_content_client.error());
            return;
        }

        m_spare_web_content_process = web_content_client.release_value();
        m_spare_web_content_process_arguments = move(arguments);
        m_spare_web_content_process->async_prepare_while_spare(initial_page_id, reject_cookie_banners());
        if (auto process = m_process_manager->find_child(m_spare_web_content_process->child_id()); process.has_value())
            process->set_title("(spare)"_utf16);
    });
}

// DevTools hears of every change to a jar, whoever made it. Each tab whose page keeps its storage in the changed
// bottle hears of it under that tab's own storage host: the host DevTools shows for a page and the key the browser
// keeps the page's storage under are two namings of one origin, and the tab's is the one its storage panel knows.
static void notify_devtools_of_storage_change(StorageJar& jar, StorageChange const& change)
{
    DevTools::DevToolsDelegate::StorageChange::Type type;
    switch (change.type) {
    case StorageChange::Type::Set:
        type = change.old_value.has_value() ? DevTools::DevToolsDelegate::StorageChange::Type::Changed : DevTools::DevToolsDelegate::StorageChange::Type::Added;
        break;
    case StorageChange::Type::Removed:
        type = DevTools::DevToolsDelegate::StorageChange::Type::Deleted;
        break;
    case StorageChange::Type::Cleared:
    case StorageChange::Type::Reset:
        type = DevTools::DevToolsDelegate::StorageChange::Type::Cleared;
        break;
    }

    Vector<DevTools::DevToolsDelegate::StorageChange> devtools_changes;
    devtools_changes.append({
        .storage_endpoint = change.storage_endpoint,
        .host = {},
        .type = type,
        .key = change.key.map([](auto const& key) { return key.to_utf8(); }),
    });

    // A reset says only that the bottle changed, not how; DevTools can't be told that, so it hears the bottle emptied
    // and then every item still in it added back.
    if (change.type == StorageChange::Type::Reset) {
        for (auto const& item : jar.get_all_items(change.storage_endpoint, change.storage_key)) {
            devtools_changes.append({
                .storage_endpoint = change.storage_endpoint,
                .host = {},
                .type = DevTools::DevToolsDelegate::StorageChange::Type::Added,
                .key = item.key.to_utf8(),
            });
        }
    }

    ViewImplementation::for_each_view([&](ViewImplementation& view) {
        bool owns_jar = view.session().storage_jar.ptr() == &jar || (view.has_traversable() && &view.traversable().session_storage() == &jar);
        if (!owns_jar)
            return IterationDecision::Continue;
        auto host = DevTools::storage_host_for_url(view.url());
        if (!host.has_value() || DevTools::storage_key_for_host(*host) != change.storage_key)
            return IterationDecision::Continue;
        for (auto devtools_change : devtools_changes) {
            devtools_change.host = *host;
            view.notify_storage_changed(move(devtools_change));
        }
        return IterationDecision::Continue;
    });
}

ErrorOr<void> Application::launch_services()
{
    m_default_session = BrowsingSession::create(IsPrivate::No);
    StorageAreaRegistry::the().on_change_for_devtools = [this](StorageJar& jar, WebView::StorageChange const& change) {
        // Only an attached DevTools has anyone to tell, and the lookup below isn't free on a page's write path.
        if (m_devtools)
            notify_devtools_of_storage_change(jar, change);
    };

    m_default_session->permission_manager = PermissionManager::create_for_ordinary_session(LexicalPath::join(profile().paths().config, "Permissions.json"sv).string());
    m_permission_manager_observer = make<ApplicationPermissionManagerObserver>();
    m_default_session->permission_manager->register_observer(*m_permission_manager_observer);
    m_default_session->permission_manager->on_deadlines_changed = [this] { schedule_permission_expiry(); };
    update_permission_defaults();
    schedule_permission_expiry();

    m_settings_observer = make<ApplicationSettingsObserver>();

#if defined(AK_OS_WINDOWS)
    m_handle_broker_server = IPC::HandleBrokerServer::create();
#endif
    m_process_manager = make<ProcessManager>();
    m_process_manager->on_process_exited = [this](Process&& process, Optional<int> exit_status) {
        process_did_exit(move(process), exit_status);
    };
    m_process_manager->on_process_near_memory_limit = [](Process& process, u64) {
        if (process.type() != ProcessType::WebContent)
            return;
        if (auto client = process.client<WebContentClient>()) {
            client->async_release_memory();
            TabDiscarder::process_is_near_memory_limit(*client);
        }
    };
    m_process_manager->on_process_exceeded_memory_limit = [](Process& process, u64) {
        if (process.type() != ProcessType::WebContent)
            return;
        if (auto client = process.client<WebContentClient>())
            client->did_exceed_memory_limit();
    };
    auto web_content_memory_limit = m_browser_options.web_content_memory_limit_in_bytes;
    // NB: WebDriver tests set a small limit this way, as WebDriver passes no such option on.
    if (auto const* test_limit = getenv("DUMANGO_TEST_WEB_CONTENT_MEMORY_LIMIT_MIB"); test_limit && !web_content_memory_limit.has_value()) {
        if (auto mebibytes = StringView { test_limit, strlen(test_limit) }.to_number<u64>(); mebibytes.has_value())
            web_content_memory_limit = *mebibytes * MiB;
    }
    m_process_manager->set_web_content_memory_limit(web_content_memory_limit.value_or(ProcessManager::default_web_content_memory_limit()));

    // NB: A tab that WebDriver drives, or that runs without a UI, must stay as it is.
    if (!m_browser_options.headless_mode.has_value() && (!m_browser_options.webdriver_browser_endpoint.has_value() || TabDiscarder::is_enabled_by_tests()))
        m_tab_discarder = make<TabDiscarder>();

    if (m_browser_options.disable_sql_database == DisableSQLDatabase::No) {
        auto database_path = profile().paths().data;
        if (!ProfileSavingLock::wait_until_saved(database_path, AK::Duration::from_milliseconds(Database::Database::PREVIOUS_WRITER_TIMEOUT_IN_MILLISECONDS)))
            warnln("The browser that used this profile before is still saving; starting with what it has saved so far");
        auto database = TRY(Database::Database::create(database_path, "Ladybird"sv, { .busy_timeout_in_milliseconds = Database::Database::PREVIOUS_WRITER_TIMEOUT_IN_MILLISECONDS }));

        // The browsing database is shared by several stores, so the decision to fall back is
        // made for the file as a whole: if any store's schema is too new, none of them may
        // modify the file. The check-only preflight never writes, so the file is untouched
        // if any store then has to veto.
        auto cookies_outcome = TRY(CookieJar::migrate_schema(database, Database::MigrationMode::CheckOnly));
        auto hsts_outcome = TRY(HSTSStore::migrate_schema(database, Database::MigrationMode::CheckOnly));
        auto storage_outcome = TRY(StorageJar::migrate_schema(database, Database::MigrationMode::CheckOnly));
        auto downloads_outcome = TRY(DownloadStore::migrate_schema(database, Database::MigrationMode::CheckOnly));

        if (cookies_outcome == Database::MigrationOutcome::Success && hsts_outcome == Database::MigrationOutcome::Success && storage_outcome == Database::MigrationOutcome::Success && downloads_outcome == Database::MigrationOutcome::Success) {
            // Apply in order, stopping at the first store that finds the database too new
            // (a concurrent process may have migrated it since the preflight).
            cookies_outcome = TRY(CookieJar::migrate_schema(database));
            hsts_outcome = cookies_outcome == Database::MigrationOutcome::Success
                ? TRY(HSTSStore::migrate_schema(database))
                : Database::MigrationOutcome::DatabaseTooNew;
            storage_outcome = hsts_outcome == Database::MigrationOutcome::Success
                ? TRY(StorageJar::migrate_schema(database))
                : Database::MigrationOutcome::DatabaseTooNew;
            downloads_outcome = storage_outcome == Database::MigrationOutcome::Success
                ? TRY(DownloadStore::migrate_schema(database))
                : Database::MigrationOutcome::DatabaseTooNew;
        }

        // If any store finds the shared file too new, including a concurrent process migrating it
        // between the preflight and an apply above, none of them may persist this session, even if
        // an earlier store already migrated. Otherwise, we would keep writing to a vetoed database.
        if (cookies_outcome != Database::MigrationOutcome::Success || hsts_outcome != Database::MigrationOutcome::Success || storage_outcome != Database::MigrationOutcome::Success || downloads_outcome != Database::MigrationOutcome::Success) {
            warnln("Browsing database was created by a newer Dumango Browser version; cookies, web storage, HSTS policies and unfinished downloads will not be persisted this session");
            cookies_outcome = Database::MigrationOutcome::DatabaseTooNew;
            hsts_outcome = Database::MigrationOutcome::DatabaseTooNew;
            storage_outcome = Database::MigrationOutcome::DatabaseTooNew;
            downloads_outcome = Database::MigrationOutcome::DatabaseTooNew;
        }

        // The banking window keeps its cookies and web storage in memory only, so that they go once it closes, those with
        // an expiry date as well, and it restores no session.
        auto keeps_session = settings().restore_previous_session() && !is_banking_profile();
        if (cookies_outcome == Database::MigrationOutcome::Success && !is_banking_profile()) {
            // NB: The values of cookies, which sign the user in to websites, are sealed on the disk with a key of their own,
            //     kept in the system keystore or in a file only the user can read, and never behind the master password, so
            //     that the sites stay signed in from the start. Without a key, they stay as they are.
            Optional<ByteBuffer> cookie_key;
            auto no_master_password = MasterPassword::load({});
            if (auto key = ProfileKey::open(profile().paths().data, "Cookies"sv, "Dumango Browser: Schlüssel der Cookies"sv,
                    m_uses_system_keystore ? ProfileKey::UseSystemKeystore::Yes : ProfileKey::UseSystemKeystore::No, no_master_password);
                !key.is_error() && !key.value().is_locked())
                cookie_key = MUST(ByteBuffer::copy(key.value().key()));
            else if (key.is_error())
                warnln("Cookies are stored without sealing their values: {}", key.error());
            m_default_session->cookie_jar = TRY(CookieJar::create(database, keeps_session ? CookieJar::KeepSessionCookies::Yes : CookieJar::KeepSessionCookies::No, move(cookie_key)));
        } else {
            // NB: An earlier version kept the banking window's cookies in its own profile's database. They go now, with
            //     their tables, which a banking profile made since never has; the database is the banking profile's
            //     alone, so no other profile's cookies are touched.
            if (cookies_outcome == Database::MigrationOutcome::Success && is_banking_profile()) {
                for (auto statement : { "DROP TABLE IF EXISTS Cookies;"sv, "DROP TABLE IF EXISTS PartitionedCookies;"sv }) {
                    if (auto result = database->execute_raw(statement); result.is_error())
                        warnln("Could not remove the cookies the banking window kept before: {}", result.error());
                }
            }
            m_default_session->cookie_jar = CookieJar::create();
        }

        if (hsts_outcome == Database::MigrationOutcome::Success)
            m_default_session->hsts_store = TRY(HSTSStore::create(database));
        else
            m_default_session->hsts_store = HSTSStore::create();

        if (storage_outcome == Database::MigrationOutcome::Success && !is_banking_profile())
            m_default_session->storage_jar = TRY(StorageJar::create(database));
        else
            m_default_session->storage_jar = StorageJar::create();

        // NB: The origin private file systems live in a directory of their own, so that their contents stay beside
        //     their database. The banking window keeps them in memory, as its web storage.
        if (storage_outcome == Database::MigrationOutcome::Success && !is_banking_profile()) {
            auto file_system_store = FileSystemStore::create(ByteString::formatted("{}/FileSystem", profile().paths().data));
            if (file_system_store.is_error())
                warnln("Origin private file systems are kept in memory this session: {}", file_system_store.error());
            else
                m_default_session->file_system_store = file_system_store.release_value();
        }
        if (!m_default_session->file_system_store)
            m_default_session->file_system_store = TRY(FileSystemStore::create_transient());

        if (downloads_outcome == Database::MigrationOutcome::Success)
            m_download_store = TRY(DownloadStore::create(database));
        else
            m_download_store = DownloadStore::create_disabled();

        // The download history is no part of the veto above: a newer version's history only means none is kept now.
        // The banking window keeps no history, as it keeps nothing beyond its run.
        auto history_outcome = Database::MigrationOutcome::DatabaseTooNew;
        if (downloads_outcome == Database::MigrationOutcome::Success && !is_banking_profile()) {
            history_outcome = TRY(DownloadHistoryStore::migrate_schema(database, Database::MigrationMode::CheckOnly));
            if (history_outcome == Database::MigrationOutcome::Success)
                history_outcome = TRY(DownloadHistoryStore::migrate_schema(database));
        }
        if (history_outcome == Database::MigrationOutcome::Success)
            m_download_history_store = TRY(DownloadHistoryStore::create(database));
        else
            m_download_history_store = DownloadHistoryStore::create_disabled();

        // NB: All input passes through this thread. The stores read and tidied what they keep, and from here on none of
        //     them makes it wait for the disk to write.
        if (auto result = database->start_writing_in_background(); result.is_error())
            warnln("The browsing database is written on the main thread: {}", result.error());
        else
            m_saves_in_background = true;

        // A headless run, a browser that WebDriver drives, and one that logs process statistics never join a browser
        // already running on their profile. Yet startup recovery would still rewrite the saved session, reset the
        // unclean-exit count, and demote the open windows of a browser running on this profile. So none of them keeps
        // its session, leaving the Sessions database as the last run left it.
        m_persists_sessions = !m_browser_options.headless_mode.has_value() && !m_browser_options.webdriver_browser_endpoint.has_value() && !m_stats_log && !is_banking_profile();
    } else {
        m_default_session->cookie_jar = CookieJar::create();
        m_default_session->hsts_store = HSTSStore::create();
        m_default_session->storage_jar = StorageJar::create();
        m_default_session->file_system_store = TRY(FileSystemStore::create_transient());
        m_download_store = DownloadStore::create_disabled();
        m_download_history_store = DownloadHistoryStore::create_disabled();
    }

    m_default_session->blob_url_store = make<BlobURLStore>();

    m_file_downloader.adopt_download_history_store({}, *m_download_history_store);
    m_file_downloader.adopt_download_store({}, *m_download_store);

#if !defined(AK_OS_WINDOWS)
    // A run stopped by SIGINT or SIGTERM ends like a quit, rather than like a crash: It saves the session, leaves its
    // windows for the next launch to recover, and records a clean exit. A run without a session of its own does so too, as
    // it may not have saved everything yet.
    if (m_persists_sessions || m_saves_in_background) {
        for (auto signal_number : { SIGINT, SIGTERM }) {
            m_session_signal_handlers.append(Core::EventLoop::register_signal(signal_number, [this](int) {
                quit_for_signal();
            }));
        }
    }
#endif

    // No need to monitor the system time zone if the TZ environment variable is set, as it overrides system preferences.
    if (!Core::Environment::has("TZ"sv)) {
        if (auto time_zone_watcher = Core::TimeZoneWatcher::create(); time_zone_watcher.is_error()) {
            warnln("Unable to monitor system time zone: {}", time_zone_watcher.error());
        } else {
            m_time_zone_watcher = time_zone_watcher.release_value();

            m_time_zone_watcher->on_time_zone_changed = [] {
                WebContentClient::for_each_client([&](WebView::WebContentClient& client) {
                    client.async_system_time_zone_changed();
                    return IterationDecision::Continue;
                });
            };
        }
    }

    m_image_decoder_manager = make<ImageDecoderManager>();
    TRY(launch_request_server());
    // NB: A run that ended without quitting, by a crash or a power cut, could not delete what the user chose to have
    //     deleted on quitting. It goes now, before any page can use it.
    delete_data_chosen_for_exit(ClearOnExitMoment::Startup);
    if (prepare_platform_features() == CompositorLaunch::Now) {
        TRY(launch_compositor_process());
    } else {
        // Pages opened in the meantime are attached to the Compositor once it is up, as after a crash.
        when_platform_features_are_current([this] {
            bring_up_compositor_process();
        });
    }

    if (m_browser_options.devtools_port.has_value()) {
        // Defer launching devtools until the entire application is initialized.
        Core::deferred_invoke([this]() {
            if (auto result = launch_devtools_server(); result.is_error())
                warnln("Unable to launch devtools server: {}", result.error());
        });
    }

    return {};
}

static constexpr u32 system_facts_cache_format = 2;

static ByteString platform_features_cache_path()
{
    auto const& profile = Application::profile();
    return LexicalPath::join(profile.paths().cache, "SystemFacts.json"sv).string();
}

static Optional<SystemFacts> read_cached_system_facts(ByteString const& path)
{
    auto file = Core::File::open(path, Core::File::OpenMode::Read);
    if (file.is_error())
        return {};
    auto contents = file.value()->read_until_eof();
    if (contents.is_error())
        return {};
    auto json = JsonValue::from_string(contents.value());
    if (json.is_error() || !json.value().is_object())
        return {};
    auto const& object = json.value().as_object();
    if (object.get_u32("format"sv) != system_facts_cache_format)
        return {};
    auto facts_object = object.get_object("facts"sv);
    if (!facts_object.has_value())
        return {};
    auto facts = SystemFacts::from_json(*facts_object);
    if (facts.is_error())
        return {};
    return facts.release_value();
}

static ErrorOr<void> write_cached_system_facts(ByteString const& path, SystemFacts const& facts)
{
    JsonObject object;
    object.set("format"sv, system_facts_cache_format);
    object.set("facts"sv, facts.to_json());

    // The file is replaced whole, so that a crash while writing it cannot leave half a cache behind.
    auto temporary_path = ByteString::formatted("{}.new", path);
    auto file = TRY(Core::File::open(temporary_path, Core::File::OpenMode::Write | Core::File::OpenMode::Truncate));
    auto serialized = object.serialized();
    TRY(file->write_until_depleted(serialized.bytes()));
    file->close();
    TRY(FileSystem::move_file(path, temporary_path));
    return {};
}

Application::CompositorLaunch Application::prepare_platform_features()
{
    // Test results must not depend on the machine's GPU, and test mode paints on the CPU regardless of what it has.
    if (m_web_content_options.is_test_mode == IsTestMode::Yes) {
        reevaluate_platform_features();
        return CompositorLaunch::Now;
    }

    auto cached_facts = read_cached_system_facts(platform_features_cache_path());
    m_system_probe = SystemProbeClient::launch(platform_presentation_gpu_device(), [this](SystemFacts const& facts) {
        system_facts_arrived(facts);
    });
    // A probe that could not be launched has already reported so.
    if (m_system_probe->has_finished())
        return CompositorLaunch::Now;

    // The Compositor starts from the facts the last probe reported, unless it would not use them. Without them, it
    // waits for this probe, which reports soon enough not to be worth starting the Compositor twice.
    auto launch = CompositorLaunch::Now;
    if (cached_facts.has_value())
        m_system_facts = cached_facts.release_value();
    else if (!PlatformFeatureDecisions::decides_without_facts(FeatureProcess::Compositor, m_feature_overrides))
        launch = CompositorLaunch::WhenPlatformFeaturesAreCurrent;

    reevaluate_platform_features();
    return launch;
}

void Application::system_facts_arrived(SystemFacts const& facts)
{
    if (facts.probe_failure.has_value()) {
        warnln("The system probe failed: {}", *facts.probe_failure);
        // The next launch waits for its probe rather than trusting facts that this one could not confirm.
        (void)FileSystem::remove(platform_features_cache_path(), FileSystem::RecursionMode::Disallowed);
    } else if (auto result = write_cached_system_facts(platform_features_cache_path(), facts); result.is_error()) {
        warnln("Could not cache the system's facts: {}", result.error());
    }

    m_system_facts = facts;
    reevaluate_platform_features();

    // A Compositor started from the cached facts is relaunched with the features the system has now.
    if (m_compositor_client && m_platform_feature_decisions->features_for(FeatureProcess::Compositor).to_byte_string() != m_compositor_launched_features) {
        dbgln("The Compositor's platform features changed, relaunching it");
        m_compositor_relaunch_is_planned = true;
        m_compositor_client->shutdown();
    }

    auto callbacks = move(m_callbacks_awaiting_current_platform_features);
    for (auto& callback : callbacks)
        callback();
}

void Application::reevaluate_platform_features()
{
    m_platform_feature_decisions = PlatformFeatureDecisions::evaluate(m_system_facts, m_feature_overrides, m_feature_runtime_failures);
    SupportUI::platform_features_changed();
}

JsonArray Application::platform_features_json(Optional<FeatureProcess> process) const
{
    JsonArray features;
    for (auto feature : PlatformFeatures::all_features) {
        if (process.has_value() && PlatformFeatures::process_of(feature) != *process)
            continue;
        auto const& status = m_platform_feature_decisions->status_of(feature);
        if (status.state == FeatureStatus::State::NotBuilt)
            continue;
        JsonObject object;
        object.set("id"sv, PlatformFeatures::feature_id(feature));
        object.set("process"sv, PlatformFeatures::process_name(PlatformFeatures::process_of(feature)));
        if (auto dependency = PlatformFeatures::dependency_of(feature); dependency.has_value())
            object.set("dependency"sv, PlatformFeatures::feature_id(*dependency));
        object.set("state"sv, feature_state_name(status.state));
        object.set("forced"sv, status.forced);
        object.set("reason"sv, status.reason);
        if (!status.rule_id.is_empty())
            object.set("rule"sv, status.rule_id);
        if (status.blocking_feature.has_value())
            object.set("blocked_by"sv, PlatformFeatures::feature_id(*status.blocking_feature));
        features.must_append(move(object));
    }
    return features;
}

JsonObject Application::platform_features_report() const
{
    JsonObject report;
    report.set("features"sv, platform_features_json({}));
    report.set("describes_gpu"sv, PlatformFeatures::this_build.paints_through_vulkan);
    report.set("describes_ffmpeg"sv, PlatformFeatures::this_build.decodes_video_through_vulkan());
    report.set("facts"sv, m_system_facts.to_json());
    if (m_system_facts.probe_failure.has_value())
        report.set("probe_failure"sv, *m_system_facts.probe_failure);
    return report;
}

ByteString Application::describe_platform_features_for_report(Optional<FeatureProcess> process) const
{
    StringBuilder builder;
    builder.appendff("Platform features: {}\n", platform_features_json(process).serialized());

    if (auto const& gpu = m_system_facts.gpu; gpu.has_value()) {
        builder.appendff("GPU device: {} ({:04x}:{:04x})\n", gpu->device_name, gpu->vendor_id, gpu->device_id);
        builder.appendff("GPU driver: {} {}\n", gpu->driver_name, gpu->driver_info);
    }

    // The identity is unique to the machine, and no rule reads it.
    auto facts = m_system_facts.to_json();
    if (auto gpu = facts.get_object("gpu"sv); gpu.has_value())
        gpu->remove("device_identity"sv);
    builder.appendff("Platform facts: {}\n", facts.serialized());
    if (m_system_facts.probe_failure.has_value())
        builder.appendff("Platform probe failure: {}\n", *m_system_facts.probe_failure);

    // Reports carry plain text, and drivers name themselves however they like.
    StringBuilder sanitized;
    for (auto character : builder.string_view())
        sanitized.append(character == '\n' || is_ascii_printable(character) ? character : '?');
    return sanitized.to_byte_string();
}

void Application::when_platform_features_are_current(Function<void()> callback)
{
    if (m_system_probe && !m_system_probe->has_finished()) {
        m_callbacks_awaiting_current_platform_features.append(move(callback));
        return;
    }
    callback();
}

PlatformFeatures::ProcessFeatures Application::platform_features_for(FeatureProcess process) const
{
    return m_platform_feature_decisions->features_for(process);
}

ErrorOr<void> Application::launch_compositor_process()
{
    VERIFY(!m_compositor_client);
    auto features = m_platform_feature_decisions->features_for(FeatureProcess::Compositor);
    m_compositor_launched_features = features.to_byte_string();
    auto gpu_painting_enabled = features.is_enabled(PlatformFeatures::Feature::GpuPainting);
    if (exchange(m_compositor_gpu_painting_enabled, gpu_painting_enabled) != gpu_painting_enabled)
        on_compositor_gpu_painting_changed();
    m_compositor_client = TRY(WebView::launch_compositor_process(m_compositor_launched_features));
    ++m_compositor_generation;
    m_compositor_client->on_death = [this]() {
        handle_compositor_process_death();
    };
    m_compositor_client->on_gpu_device_identity_reported = [this](Optional<Gfx::GpuDeviceIdentity> identity) {
        compositor_reported_gpu_device_identity(move(identity));
    };

    update_compositor_high_dynamic_range_surfaces();

    m_reported_compositor_gpu_presentation_unavailable = false;
    Optional<u64> gpu_presentation_adapter_luid;
#ifdef USE_DIRECTX
    gpu_presentation_adapter_luid = Gfx::default_dxgi_adapter_luid();
#endif
    auto presentation_or_error = m_compositor_client->try_create_presentation_connection(!platform_reports_scroll_momentum(), platform_scrolls_elastically(), gpu_presentation_adapter_luid);
    if (presentation_or_error.is_error())
        return Error::from_string_literal("Compositor process disconnected while creating presentation connection");
    auto presentation = presentation_or_error.release_value();
    auto transport = TRY(presentation.take_handle().create_transport());
    m_compositor_presentation_client = adopt_ref(*new CompositorPresentationClient(move(transport)));
    m_compositor_presentation_id = presentation.presentation_id();
    m_compositor_presentation_client->async_set_scrollbar_track_press_jumps(platform_scrollbar_track_press_jumps());
    m_compositor_presentation_client->on_death = [this, presentation_client = m_compositor_presentation_client->make_weak_ptr<CompositorPresentationClient>()] {
        // NB: This runs on a later turn, by which time a new Compositor can have replaced the one this belonged to.
        if (!presentation_client || presentation_client.ptr() != m_compositor_presentation_client.ptr())
            return;
        // NB: Our pages can neither show frames nor take input through the Compositor without this connection, so
        //     losing it is a Compositor failure. Closing the management connection ends the Compositor, and we
        //     restart it and rebind our pages as after a crash.
        if (m_compositor_client)
            m_compositor_client->shutdown();
    };

    return {};
}

void Application::compositor_reported_gpu_device_identity(Optional<Gfx::GpuDeviceIdentity> identity)
{
    auto previous_identity = exchange(m_compositor_gpu_device_identity, identity);

    // Frames decoded on another GPU cannot be displayed by this Compositor, so decoding starts over on its own. Each
    // MediaServer relaunches its server when it next asks for one.
    if (previous_identity.has_value() && *previous_identity != identity)
        shut_down_video_decoder_servers();

    auto callbacks = move(m_callbacks_awaiting_compositor_gpu_device_identity);
    for (auto& callback : callbacks)
        callback(identity);
}

void Application::when_compositor_gpu_device_identity_is_known(CompositorGpuDeviceIdentityCallback callback)
{
    if (m_compositor_gpu_device_identity.has_value()) {
        callback(*m_compositor_gpu_device_identity);
        return;
    }
    m_callbacks_awaiting_compositor_gpu_device_identity.append(move(callback));
}

void Application::platform_scrollbar_track_press_behavior_changed()
{
    if (m_compositor_presentation_client)
        m_compositor_presentation_client->async_set_scrollbar_track_press_jumps(platform_scrollbar_track_press_jumps());
}

void Application::notify_compositor_gpu_presentation_unavailable()
{
    if (m_reported_compositor_gpu_presentation_unavailable)
        return;
    m_reported_compositor_gpu_presentation_unavailable = true;
    if (m_compositor_presentation_client)
        m_compositor_presentation_client->async_set_client_gpu_presentation_capability(false, 0);
}

void Application::handle_compositor_process_death()
{
    m_compositor_client = nullptr;
    if (m_compositor_presentation_client) {
        m_compositor_presentation_client->on_death = nullptr;
        // The client can go before it hears that the connection closed, and the snapshots it waits for never come.
        m_compositor_presentation_client->fail_pending_frame_snapshots();
    }
    m_compositor_presentation_client = nullptr;

    // Nothing will forward or hand back the input events the dead compositor still held.
    WebContentClient::for_each_client([](WebContentClient& client) {
        client.for_each_page([](WebContentPage& page) {
            if (page.displays_tab())
                page.view().discard_input_events_routed_through_lost_compositor({});
            return IterationDecision::Continue;
        });
        return IterationDecision::Continue;
    });

    if (Core::EventLoop::current().was_exit_requested())
        return;
    switch (m_compositor_recovery_state) {
    case CompositorRecoveryState::Idle:
        break;
    case CompositorRecoveryState::Queued:
        return;
    case CompositorRecoveryState::Recovering:
        warnln("Compositor process died while recovering, crashing Browser");
        VERIFY_NOT_REACHED();
    }

    m_compositor_recovery_state = CompositorRecoveryState::Queued;
    Core::deferred_invoke([this] {
        VERIFY(m_compositor_recovery_state == CompositorRecoveryState::Queued);
        m_compositor_recovery_state = CompositorRecoveryState::Idle;
        recover_compositor_process();
    });

    if (on_compositor_process_death)
        on_compositor_process_death();
}

void Application::recover_compositor_process()
{
    if (Core::EventLoop::current().was_exit_requested())
        return;

    bool counts_as_crash = !exchange(m_compositor_relaunch_is_planned, false);

    // A Compositor started from cached facts may have died of what changed since they were cached, so it is held until
    // the probe reports. It only counts as a crash if the probe leaves it with the same features.
    if (counts_as_crash && m_system_probe && !m_system_probe->has_finished()) {
        when_platform_features_are_current([this] {
            auto features = m_platform_feature_decisions->features_for(FeatureProcess::Compositor).to_byte_string();
            relaunch_compositor_process(features == m_compositor_launched_features);
        });
        return;
    }

    relaunch_compositor_process(counts_as_crash);
}

void Application::relaunch_compositor_process(bool counts_as_crash)
{
    if (Core::EventLoop::current().was_exit_requested())
        return;

    if (counts_as_crash) {
        constexpr size_t max_compositor_restart_count = 3;
        if (m_compositor_restart_count >= max_compositor_restart_count) {
            if (!m_platform_feature_decisions->is_enabled(PlatformFeatures::Feature::GpuPainting)) {
                warnln("Compositor process crashed repeatedly, crashing Browser");
                VERIFY_NOT_REACHED();
            }
            warnln("Compositor process crashed repeatedly while painting on the GPU, painting on the CPU instead");
            m_feature_runtime_failures.set(PlatformFeatures::Feature::GpuPainting, "The Compositor crashed repeatedly while painting on the GPU"_string);
            reevaluate_platform_features();
            m_compositor_restart_count = 0;
        }

        ++m_compositor_restart_count;
        dbgln("Compositor process died, restarting ({}/{})", m_compositor_restart_count, max_compositor_restart_count);
    }

    VERIFY(m_compositor_recovery_state == CompositorRecoveryState::Idle);
    m_compositor_recovery_state = CompositorRecoveryState::Recovering;
    ScopeGuard clear_recovery_flag = [this] {
        m_compositor_recovery_state = CompositorRecoveryState::Idle;
    };
    bring_up_compositor_process();
}

void Application::bring_up_compositor_process()
{
    if (Core::EventLoop::current().was_exit_requested())
        return;

    if (auto result = launch_compositor_process(); result.is_error()) {
        warnln("Unable to launch Compositor process: {}", result.error());
        VERIFY_NOT_REACHED();
    }

    Vector<NonnullRefPtr<WebContentClient>> clients;
    WebContentClient::for_each_client([&](WebContentClient& client) {
        if (client.is_open())
            clients.append(NonnullRefPtr { client });
        return IterationDecision::Continue;
    });

    for (auto& client : clients) {
        if (auto result = client->reconnect_to_compositor_process({}); result.is_error()) {
            warnln("Unable to reconnect WebContent process {} to Compositor: {}", client->pid(), result.error());
            VERIFY_NOT_REACHED();
        }
    }
    for (auto& client : clients) {
        if (auto result = client->recreate_compositor_contexts({}); result.is_error()) {
            warnln("Unable to recreate Compositor contexts for WebContent process {}: {}", client->pid(), result.error());
            VERIFY_NOT_REACHED();
        }
    }
    for (auto& client : clients)
        client->replay_compositor_view_state_after_reconnect({});
    for (auto& client : clients)
        client->notify_compositor_process_reconnected({});
    WorkerAgentManager::the().notify_compositor_process_reconnected(m_compositor_generation);
}

ErrorOr<void> Application::launch_request_server()
{
    m_request_server_manager = make<RequestServerManager>();
    apply_permanently_trusted_certificates();
    (void)TRY(m_request_server_manager->browser_instance(*m_default_session));

    if (m_browser_options.dns_settings.has_value())
        m_settings->set_dns_settings(m_browser_options.dns_settings.value(), true);

    return {};
}

void Application::configure_request_server_control_client(Requests::RequestControlClient& control_client)
{
    control_client.on_store_response_cookies_and_hsts_policy = [](int client_id, URL::URL const& url, Optional<HTTP::Cookie::PartitionContext> const& partition_context, HTTP::Cookie::SameSiteContext same_site_context, Vector<HTTP::Cookie::ParsedCookie> const& cookies, Optional<HTTP::HSTS::ParsedHSTSPolicy> const& hsts_policy, HTTP::ClearSiteDataTypes clear_site_data_types) {
        auto session = the().session_for_request_server_client(client_id);
        if (!session)
            return;

        if (the().request_server_client_may_use_cookies_in(client_id, url, partition_context)) {
            for (auto const& cookie : cookies)
                session->cookie_jar->set_cookie(url, cookie, HTTP::Cookie::Source::Http, partition_context, same_site_context);
        }

        if (hsts_policy.has_value() && url.host().has_value() && url.host()->is_domain())
            session->hsts_store->store_policy(url.host()->get<String>(), *hsts_policy);

        // NB: RequestServer sends these types only for a potentially trustworthy URL of a request with credentials, and
        //     the response waits until they are cleared, after the cookies it sets were stored.
        if (clear_site_data_types != HTTP::ClearSiteDataTypes::None)
            clear_site_data_for_response(*session, url, clear_site_data_types);
    };

    control_client.on_retrieve_http_cookie = [](int client_id, URL::URL const& url, Optional<HTTP::Cookie::PartitionContext> const& partition_context, HTTP::Cookie::SameSiteContext same_site_context) -> String {
        auto session = the().session_for_request_server_client(client_id);
        if (!session)
            return {};
        if (!the().request_server_client_may_use_cookies_in(client_id, url, partition_context))
            return {};
        auto& cookie_jar = *session->cookie_jar;
        if constexpr (!REQUESTSERVER_WIRE_DEBUG)
            return cookie_jar.get_cookie(url, HTTP::Cookie::Source::Http, partition_context, same_site_context);
        auto started_at = MonotonicTime::now();
        auto cookie = cookie_jar.get_cookie(url, HTTP::Cookie::Source::Http, partition_context, same_site_context);
        auto elapsed_ms = (MonotonicTime::now() - started_at).to_milliseconds();
        if (elapsed_ms > 5) {
            dbgln("UI wire-cookie: get_cookie({}) took {} ms ({} bytes returned)",
                url, elapsed_ms, cookie.bytes().size());
        }
        return cookie;
    };

    TabPerformanceMonitor::configure(control_client);
}

ErrorOr<void> Application::launch_devtools_server()
{
    VERIFY(!m_devtools);
    if (is_banking_profile())
        return Error::from_string_literal("The banking profile has no developer tools");

    if (!m_browser_options.devtools_port.has_value())
        m_browser_options.devtools_port = WebView::default_devtools_port;

    m_devtools = TRY(DevTools::DevToolsServer::create(*this, *m_browser_options.devtools_port));
    on_devtools_enabled();

    return {};
}

ErrorOr<void> Application::launch_devtools_client()
{
    if (!m_devtools || !m_browser_options.devtools_port.has_value())
        return Error::from_string_literal("DevTools is not currently enabled");

    if (m_devtools->has_active_connection())
        return Error::from_string_literal("A DevTools client is already connected");

    auto view = active_web_view();
    if (!view.has_value())
        return Error::from_string_literal("No active tab is available for DevTools");

    if (!m_devtools_client)
        m_devtools_client = DevTools::FirefoxClient::create();

    return m_devtools_client->ensure_running(*m_browser_options.devtools_port, view->view_id());
}

static NonnullRefPtr<Core::Timer> load_page_for_screenshot_and_exit(Core::EventLoop& event_loop, HeadlessWebView& view, URL::URL const& url, u32 screenshot_timeout)
{
    outln("Taking screenshot after {} seconds", screenshot_timeout);

    auto timer = Core::Timer::create_single_shot(
        AK::Duration::from_seconds(screenshot_timeout),
        [&]() {
            view.take_screenshot(ViewImplementation::ScreenshotType::Full)
                ->when_resolved([&event_loop](auto const& path) {
                    outln("Saved screenshot to: {}", path);
                    event_loop.quit(0);
                })
                .when_rejected([&event_loop](auto const& error) {
                    warnln("Unable to take screenshot: {}", error);
                    event_loop.quit(0);
                });
        });

    view.load_from_browser_ui(url);
    timer->start();

    return timer;
}

static void load_page_for_info_and_exit(Core::EventLoop& event_loop, HeadlessWebView& view, URL::URL const& url, WebView::PageInfoType type)
{
    view.on_load_finish = [&view, &event_loop, url, type](auto const& loaded_url) {
        if (!url.equals(loaded_url, URL::ExcludeFragment::Yes))
            return;

        view.request_internal_page_info(type)
            ->when_resolved([&event_loop](auto const& text) {
                outln("{}", text);
                event_loop.quit(0);
            })
            .when_rejected([&event_loop](auto const& error) {
                warnln("Unable to get page info: {}", error);
                event_loop.quit(1);
            });
    };
    // NB: A page that was ended for its memory use is not loaded again, so its load never finishes.
    view.on_web_content_crashed = [&event_loop](auto crash_reason) {
        if (crash_reason != ViewImplementation::WebContentCrashReason::ExceededMemoryLimit)
            return;
        warnln("Unable to get page info: the page was ended for its memory use");
        event_loop.quit(1);
    };

    view.load_from_browser_ui(url);
}

static void load_page_and_exit_on_close(Core::EventLoop& event_loop, HeadlessWebView& view, URL::URL const& url)
{
    view.on_close = [&event_loop]() {
        event_loop.quit(0);
    };

    view.load_from_browser_ui(url);
}

ErrorOr<int> Application::execute()
{
    if (!m_browser_options.headless_mode.has_value())
        set_media_session_platform_backend(create_media_session_platform_backend());

    OwnPtr<HeadlessWebView> view;
    RefPtr<Core::Timer> screenshot_timer;

    if (m_browser_options.headless_mode.has_value()) {
        auto theme_path = LexicalPath::join(WebView::s_ladybird_resource_root, "themes"sv, "Default.ini"sv);
        auto theme = TRY(Gfx::load_system_theme(theme_path.string()));

#if !defined(AK_OS_WINDOWS)
        if (*m_browser_options.headless_mode == HeadlessMode::Terminal)
            view = TRY(TerminalWebView::create(move(theme), m_browser_options.device_pixel_ratio));
        else
#endif
            view = HeadlessWebView::create(move(theme), { m_browser_options.window_width, m_browser_options.window_height });

        if (!m_browser_options.webdriver_browser_endpoint.has_value()) {
            if (m_browser_options.urls.size() != 1)
                return Error::from_string_literal("Headless mode currently only supports exactly one URL");

            switch (*m_browser_options.headless_mode) {
            case HeadlessMode::Screenshot:
                screenshot_timer = load_page_for_screenshot_and_exit(*m_event_loop, *view, m_browser_options.urls.first(), m_browser_options.screenshot_delay);
                break;
            case HeadlessMode::LayoutTree:
                load_page_for_info_and_exit(*m_event_loop, *view, m_browser_options.urls.first(), WebView::PageInfoType::LayoutTree);
                break;
            case HeadlessMode::Text:
                load_page_for_info_and_exit(*m_event_loop, *view, m_browser_options.urls.first(), WebView::PageInfoType::Text);
                break;
            case HeadlessMode::Manual:
            case HeadlessMode::Terminal:
                load_page_and_exit_on_close(*m_event_loop, *view, m_browser_options.urls.first());
                break;
            case HeadlessMode::Test:
                VERIFY_NOT_REACHED();
            }
        }
    }

    auto exit_code = m_event_loop->exec();
    delete_data_chosen_for_exit(ClearOnExitMoment::Quit);
    return exit_code;
}

void Application::delete_data_chosen_for_exit(ClearOnExitMoment moment)
{
    auto const& choice = settings().clear_on_exit();
    // NB: The banking window keeps nothing beyond its run anyway.
    if (!choice.deletes_anything() || !m_default_session || is_banking_profile())
        return;
    // NB: A browser that runs headless or that WebDriver drives may share its profile with the user's own browser, which
    //     still uses the data. Only the tests of this ask for it.
    auto is_driven = m_browser_options.headless_mode.has_value() || m_browser_options.webdriver_browser_endpoint.has_value();
    if (is_driven && Core::Environment::get("DUMANGO_TEST_CLEAR_ON_EXIT"sv) != "1"sv)
        return;

    auto& session = *m_default_session;
    if (choice.site_data && choice.keep_sites.is_empty() && choice.delete_sites.is_empty()) {
        session.cookie_jar->expire_cookies_accessed_since(UnixDateTime::earliest());
        session.storage_jar->remove_items_accessed_since(UnixDateTime::earliest());
        session.file_system_store->remove_accessed_since(UnixDateTime::earliest());
        if (moment == ClearOnExitMoment::Startup) {
            ViewImplementation::for_each_view([](ViewImplementation& view) {
                view.clear_cache_storage_for_site("*"sv);
                return IterationDecision::Continue;
            });
        }
    } else {
        for (auto const& usage : site_data_usage()) {
            if (choice.deletes_site_data_of(usage.site))
                delete_site_data(session, usage.site);
        }
    }
    // NB: HSTS policies stay: they only ever make connections safer, and forgetting them would open a first insecure
    //     request again.

    if (choice.download_history)
        m_file_downloader.remove_inactive_downloads_created_since(UnixDateTime::earliest());

    if (!choice.cache || !m_request_server_manager)
        return;

    auto promise = m_request_server_manager->clear_cache(UnixDateTime::earliest());
    if (moment == ClearOnExitMoment::Startup)
        return;

    // The cache lives with the RequestServer, which is still there after the last window closed. The browser waits a
    // few seconds at most for it to empty the cache; whatever is left goes on the next start.
    bool finished = false;
    promise->when_resolved([&finished](Empty) { finished = true; }).when_rejected([&finished](Error&) { finished = true; });
    auto give_up = Core::Timer::create_single_shot(AK::Duration::from_seconds(5), [&finished] { finished = true; });
    give_up->start();
    m_event_loop->spin_until([&finished] { return finished; });
    give_up->stop();
}

Core::EventLoop& Application::create_platform_event_loop()
{
    return Core::EventLoop::initialize_for_current_thread();
}

NonnullOwnPtr<MicrophoneAuthorizer> Application::create_microphone_authorizer()
{
    return make<NoOpMicrophoneAuthorizer>();
}

NonnullOwnPtr<CameraProvider> Application::create_camera_provider()
{
    if (FakeCameraProvider::is_requested())
        return make<FakeCameraProvider>();
    return make<NoCameraProvider>();
}

NonnullOwnPtr<DefaultBrowser> Application::create_default_browser()
{
    return make<NoOpDefaultBrowser>();
}

ChildIdentity Application::add_child_process(WebView::Process&& process)
{
    return m_process_manager->add_process(move(process));
}

#if defined(AK_OS_MACH)
void Application::set_process_task_name_port(pid_t pid, Core::MachPort&& port)
{
    m_process_manager->set_process_task_name_port(pid, move(port));
}
#endif

#if defined(AK_OS_MACOS)
void Application::set_browser_process_transport_handler(Function<void(NonnullOwnPtr<IPC::Transport>)> handler)
{
    m_on_browser_process_transport = move(handler);
}
#endif

Optional<Process&> Application::find_process(pid_t pid)
{
    return m_process_manager->find_process(pid);
}

void Application::process_did_exit(Process&& process, Optional<int>)
{
#if defined(AK_OS_MACOS)
    // A helper that exits before it fetches its transport leaves its ports registered. Holding them would keep the
    // other end of the transport from noticing that the helper is gone.
    m_transport_bootstrap_server.unregister_child_transport(process.pid());
#endif

    if (m_event_loop->was_exit_requested())
        return;

    m_image_decoder_manager->process_did_exit(process.child_id());

    dbgln_if(WEBVIEW_PROCESS_DEBUG, "Process {} died, type: {}", process.pid(), process_name_from_type(process.type()));

    auto const& report_name = process.saved_crash_report_name();

    switch (process.type()) {
    case ProcessType::Compositor:
        if (auto client = process.client<CompositorClient>()) {
            if (auto on_death = move(client->on_death))
                on_death();
        }
        break;
    case ProcessType::ImageDecoder:
        // The processes it served ask for a new one when they next have an image to decode.
        break;
    case ProcessType::MediaServer:
        // The connection's holder launches a new MediaServer when it next connects a client.
        break;
    case ProcessType::AudioServer:
        // The connection's holder launches a new AudioServer when it next connects a client; the streams of the old
        // one report their loss and reopen.
        break;
    case ProcessType::VideoDecoderServer:
        // The MediaServer it served asks for a new one once its decoders notice the loss.
        break;
    case ProcessType::WebRTCClient:
        // The WebContent process it served asks for a new one the next time it needs one.
        break;
    case ProcessType::RequestServer:
        if (auto client = process.client<Requests::RequestControlClient>()) {
            dbgln_if(WEBVIEW_PROCESS_DEBUG, "Restart request server");
            if (auto on_request_server_died = move(client->on_request_server_died))
                on_request_server_died();
        }
        break;
    case ProcessType::WebContent:
        if (auto client = process.client<WebContentClient>()) {
            if (m_spare_web_content_process == client)
                m_spare_web_content_process = nullptr;
            client->did_lose_process();
            if (!report_name.is_empty())
                client->did_save_crash_report(report_name);
            m_web_content_clients.remove(client.release_nonnull());
        }
        break;
    case ProcessType::Browser:
    case ProcessType::UI:
    case ProcessType::Hub:
        dbgln("Invalid process type to be dying: {}", process_name_from_type(process.type()));
        VERIFY_NOT_REACHED();
    }

    if (report_name.is_empty())
        return;

    // A report waits until it is answered, on a tab's crash screen or in the list of reports.
    CrashReportOutbox::the().reports_changed();
}

static bool download_path_is_available(LexicalPath const& path)
{
    if (FileSystem::exists(path.string()))
        return false;

    for (auto const& download : Application::the().file_downloader().downloads()) {
        if (FileDownloader::status_is_active(download.status) && download.destination.string() == path.string())
            return false;
    }

    return true;
}

static LexicalPath unique_download_path(ByteString const& downloads_directory, ByteString const& file)
{
    auto destination = LexicalPath::join(downloads_directory, file.view());
    if (download_path_is_available(destination))
        return destination;

    for (u64 index = 1;; ++index) {
        auto candidate_filename = Web::numbered_download_filename(file, index);
        auto candidate = LexicalPath::join(downloads_directory, candidate_filename.view());
        if (download_path_is_available(candidate))
            return candidate;
    }
}

ByteString Application::download_directory() const
{
    if (m_settings) {
        auto const& chosen = m_settings->download_directory();
        if (!chosen.is_empty() && m_download_directory_policy.is_usable(chosen))
            return chosen.to_byte_string();
    }
    return Core::StandardPaths::downloads_directory();
}

bool Application::chosen_download_directory_is_unavailable() const
{
    if (!m_settings)
        return false;
    auto const& chosen = m_settings->download_directory();
    return !chosen.is_empty() && !m_download_directory_policy.is_usable(chosen);
}

ErrorOr<void> Application::set_download_directory(StringView directory)
{
    auto checked = TRY(m_download_directory_policy.check(directory));
    // NB: The system's downloads folder stays the default, so that it follows the system when that moves it.
    if (checked == Core::StandardPaths::downloads_directory()) {
        reset_download_directory();
        return {};
    }
    settings().set_download_directory(TRY(String::from_byte_string(checked)));
    return {};
}

void Application::reset_download_directory()
{
    settings().set_download_directory({});
}

void Application::ask_where_to_save_download_if_wanted(u64 download_id)
{
    if (!settings().asks_where_to_save_downloads() || browser_options().headless_mode.has_value())
        return;

    auto download = file_downloader().download(download_id);
    if (!download.has_value() || !file_downloader().wait_for_destination(download_id))
        return;

    auto directory = download->destination.dirname();
    auto file = download->destination.basename();
    ask_user_for_download_path(directory, file)
        ->when_resolved([download_id](ByteString& chosen_path) {
            // NB: The dialog asked before replacing a file that is already there.
            auto may_replace_destination = FileSystem::exists(chosen_path)
                ? FileDownloader::MayReplaceDestination::Yes
                : FileDownloader::MayReplaceDestination::No;
            Application::the().file_downloader().set_chosen_destination(download_id, LexicalPath { chosen_path }, may_replace_destination);
        })
        .when_rejected([download_id](Error&) {
            Application::the().file_downloader().cancel_download(download_id);
        });
}

ErrorOr<LexicalPath> Application::default_path_for_downloaded_file(ByteString const& file) const
{
    auto downloads_directory = download_directory();

    if (!FileSystem::is_directory(downloads_directory)) {
        dbgln("Unable to find download folder, please ensure {} is a directory or use the XDG_DOWNLOAD_DIR environment variable to set a new download directory", downloads_directory);
        return Error::from_errno(ENOENT);
    }

    return unique_download_path(downloads_directory, Web::sanitize_suggested_download_filename(file));
}

NonnullRefPtr<Core::Promise<LexicalPath>> Application::path_for_downloaded_file(ByteString const& file) const
{
    if (browser_options().headless_mode.has_value()) {
        auto download_path = default_path_for_downloaded_file(file);
        if (download_path.is_error())
            return Core::Promise<LexicalPath>::rejected(download_path.release_error());
        return Core::Promise<LexicalPath>::resolved(download_path.release_value());
    }

    return ask_user_for_download_path(download_directory(), Web::sanitize_suggested_download_filename(file))->map<LexicalPath>([](auto& download_path) {
        return LexicalPath { download_path };
    });
}

NonnullRefPtr<Core::Promise<ByteString>> Application::ask_user_for_download_path(ByteString const&, ByteString const&) const
{
    return Core::Promise<ByteString>::rejected(Error::from_errno(ECANCELED));
}

void Application::display_download_confirmation_dialog(StringView download_name, LexicalPath const& path) const
{
    outln("{} saved to: {}", download_name, path);
}

void Application::import_browser_data(String, JsonArray const&, JsonArray const&) const
{
}

void Application::display_error_dialog(StringView error_message) const
{
    warnln("{}", error_message);
}

bool Application::supports_clipboard_type(ClipboardType type) const
{
    return type == ClipboardType::Text;
}

bool Application::supports_picture_in_picture() const
{
    return browser_options().headless_mode.has_value();
}

NonnullOwnPtr<NotificationBackend> Application::create_notification_backend()
{
    return make<NoOpNotificationBackend>();
}

OwnPtr<PictureInPictureWindow> Application::create_picture_in_picture_window(WebContentPage& requesting_page, CanonicalTraversable& traversable, Gfx::IntSize video_size)
{
    if (!browser_options().headless_mode.has_value())
        return {};

    // Every view in a headless browser is a HeadlessWebView.
    auto& requesting_view = static_cast<HeadlessWebView&>(requesting_page.view());
    return HeadlessWebView::create_picture_in_picture_window(requesting_view, traversable, video_size);
}

Utf16String Application::clipboard_text(ClipboardType) const
{
    for (auto const& representation : m_clipboard.system_clipboard_representations) {
        if (representation.name == "text/plain"sv) {
            if (auto const* data = representation.data.get_pointer<ByteString>())
                return Utf16String::from_utf8(*data);
        }
    }
    return {};
}

void Application::set_clipboard_text(String text, ClipboardType)
{
    m_clipboard = Web::Clipboard::SystemClipboardItem {
        .system_clipboard_representations = {
            {
                .name = "text/plain"_string,
                .data = text.to_byte_string(),
            },
        },
    };
}

void Application::insert_clipboard_entry(Web::Clipboard::SystemClipboardRepresentation entry)
{
    insert_clipboard_item({ { move(entry) } });
}

NonnullRefPtr<Core::Promise<Application::BrowsingDataSizes>> Application::estimate_browsing_data_size_accessed_since(UnixDateTime since)
{
    auto promise = Core::Promise<BrowsingDataSizes>::construct();

    m_request_server_manager->estimate_cache_size_accessed_since(since)
        ->when_resolved([this, promise, since](Requests::CacheSizes cache_sizes) {
            m_default_session->storage_jar->estimate_storage_size_accessed_since(since, [this, promise, since, cache_sizes](Requests::CacheSizes storage_sizes) {
                auto cookie_sizes = m_default_session->cookie_jar->estimate_storage_size_accessed_since(since);
                storage_sizes.since_requested_time += m_default_session->file_system_store->size_accessed_since(since);
                storage_sizes.total += m_default_session->file_system_store->size_accessed_since(UnixDateTime::earliest());

                BrowsingDataSizes sizes;

                sizes.cache_size_since_requested_time = cache_sizes.since_requested_time;
                sizes.total_cache_size = cache_sizes.total;

                sizes.site_data_size_since_requested_time = cookie_sizes.since_requested_time + storage_sizes.since_requested_time;
                sizes.total_site_data_size = cookie_sizes.total + storage_sizes.total;

                promise->resolve(sizes);
            });
        })
        .when_rejected([promise](Error& error) {
            promise->reject(move(error));
        });

    return promise;
}

NonnullRefPtr<Core::Promise<Empty>> Application::clear_browsing_data(ClearBrowsingDataOptions const& options)
{
    RefPtr<Core::Promise<Empty>> promise;
    bool did_change_history = false;

    if (options.delete_cached_files == ClearBrowsingDataOptions::Delete::Yes) {
        promise = m_request_server_manager->clear_cache(options.since);

        // FIXME: Maybe we should forward the "since" parameter to the WebContent process, but the in-memory cache is
        //        transient anyways, so just assuming they were all accessed in the last hour is fine for now.
        ViewImplementation::for_each_view([](ViewImplementation& view) {
            // FIXME: This should be promoted from a debug request to a proper endpoint.
            view.debug_request("clear-cache"sv);
            return IterationDecision::Continue;
        });
    }

    if (options.delete_history == ClearBrowsingDataOptions::Delete::Yes) {
        if (auto result = CrashReportStore::the().remove_websites_saved_since(options.since); result.is_error())
            dbgln("Unable to remove the websites of crash reports: {}", result.error());
        CrashReportOutbox::the().reports_changed();
        did_change_history = true;
    }

    if (options.delete_download_history == ClearBrowsingDataOptions::Delete::Yes)
        m_file_downloader.remove_inactive_downloads_created_since(options.since);

    if (options.delete_site_data == ClearBrowsingDataOptions::Delete::Yes) {
        m_default_session->cookie_jar->expire_cookies_accessed_since(options.since);
        m_default_session->storage_jar->remove_items_accessed_since(options.since);
        m_default_session->file_system_store->remove_accessed_since(options.since);
        m_default_session->hsts_store->remove_policies_observed_since(options.since);

        if (auto private_session = m_private_session.strong_ref()) {
            private_session->cookie_jar->expire_cookies_accessed_since(options.since);
            private_session->storage_jar->remove_items_accessed_since(options.since);
            private_session->file_system_store->remove_accessed_since(options.since);
            private_session->hsts_store->remove_policies_observed_since(options.since);
        }

        // NB: Open pages take part at once: deleting everything empties their caches and stops their service workers,
        //     and a deletion of some time makes them read their service workers anew.
        auto deletes_everything = options.since == UnixDateTime::earliest();
        ViewImplementation::for_each_view([&](ViewImplementation& view) {
            if (deletes_everything)
                view.clear_cache_storage_for_site("*"sv);
            else
                view.forget_service_workers();
            return IterationDecision::Continue;
        });
    }

    if (did_change_history)
        did_clear_history_since(options.since);

    if (!promise) {
        promise = Core::Promise<Empty>::construct();

        Core::deferred_invoke([promise]() {
            promise->resolve({});
        });
    }

    return promise.release_nonnull();
}

Vector<Application::SiteDataUsage> Application::site_data_usage() const
{
    HashMap<String, SiteDataUsage> usage_by_site;

    for (auto const& [site, cookie_usage] : m_default_session->cookie_jar->usage_by_site()) {
        auto& usage = usage_by_site.ensure(site, [&] { SiteDataUsage entry; entry.site = site; return entry; });
        usage.cookies = cookie_usage.cookies;
        usage.cookie_size = cookie_usage.size;
        usage.last_cookie_access_time = cookie_usage.last_access_time;
    }

    for (auto const& [site, storage_usage] : m_default_session->storage_jar->usage_by_site()) {
        auto& usage = usage_by_site.ensure(site, [&] { SiteDataUsage entry; entry.site = site; return entry; });
        usage.storage_areas = storage_usage.storage_areas;
        usage.storage_size = storage_usage.size;
    }

    for (auto const& [site, file_system_size] : m_default_session->file_system_store->usage_by_site()) {
        auto& usage = usage_by_site.ensure(site, [&] { SiteDataUsage entry; entry.site = site; return entry; });
        ++usage.storage_areas;
        usage.storage_size += file_system_size;
    }

    Vector<SiteDataUsage> usage;
    usage.ensure_capacity(usage_by_site.size());
    for (auto& it : usage_by_site)
        usage.unchecked_append(move(it.value));

    quick_sort(usage, [](auto const& a, auto const& b) {
        return a.site < b.site;
    });
    return usage;
}

Application::SiteDataDeletion Application::delete_site_data(BrowsingSession& session, StringView site)
{
    SiteDataDeletion deletion;
    if (site.is_empty())
        return deletion;

    deletion.deleted_cookies = session.cookie_jar->delete_cookies_for_site(site);
    deletion.cleared_storage_areas = session.storage_jar->remove_items_for_site(site);
    if (session.file_system_store)
        deletion.cleared_storage_areas += session.file_system_store->remove_for_site(site);

    ViewImplementation::for_each_view([&](ViewImplementation& view) {
        if (&view.session() == &session)
            view.clear_cache_storage_for_site(site);
        return IterationDecision::Continue;
    });

    return deletion;
}

// https://w3c.github.io/webappsec-clear-site-data/#clear-response
void Application::clear_site_data_for_response(BrowsingSession& session, URL::URL const& url, HTTP::ClearSiteDataTypes types)
{
    // 2. Let origin be response's url's origin.
    auto origin = url.origin();
    if (origin.is_opaque() || !url.host().has_value())
        return;

    // https://w3c.github.io/webappsec-clear-site-data/#clear-cookies
    if (has_flag(types, HTTP::ClearSiteDataTypes::Cookies)) {
        // 1. Let registered be the registered domain of origin's host.
        // NB: An address, or a name with no registrable domain such as localhost, is a registered domain of its own.
        auto registered = url.host()->registrable_domain();
        if (!registered.has_value())
            registered = MUST(String::from_utf8(url.serialized_host()));
        session.cookie_jar->delete_cookies_for_registered_domain(*registered);
    }

    // https://w3c.github.io/webappsec-clear-site-data/#clear-dom
    // Local and session storage, IndexedDB, the Cache API, the origin private file system and the registrations of
    // service workers of the origin go. The browser keeps local storage and the files; open pages keep the rest.
    if (has_flag(types, HTTP::ClearSiteDataTypes::Storage)) {
        auto serialized_origin = origin.serialize();
        session.storage_jar->remove_items_for_origin(serialized_origin);
        if (session.file_system_store)
            session.file_system_store->remove_for_origin(serialized_origin);
    }

    ViewImplementation::for_each_view([&](ViewImplementation& view) {
        if (&view.session() != &session)
            return IterationDecision::Continue;
        if (has_flag(types, HTTP::ClearSiteDataTypes::Storage))
            view.clear_storage_for_origin(origin);
        // https://w3c.github.io/webappsec-clear-site-data/#clear-cache
        // NB: RequestServer already removed the origin's entries from its disk cache; the caches of the pages go here.
        if (has_flag(types, HTTP::ClearSiteDataTypes::Cache))
            view.debug_request("clear-cache"sv);
        return IterationDecision::Continue;
    });

    // NB: "executionContexts" is not acted on, as in other browsers: reloading the pages of the origin would reload
    //     the page whose response asked for it again and again.
}

static constexpr auto google_safe_browsing_key_name = "google-safe-browsing-key"sv;

void Application::load_google_safe_browsing_key()
{
    auto key = SystemKeystore::load_secret(google_safe_browsing_key_name, profile().paths().data);
    if (!key.is_error() && key.value().has_value()) {
        if (auto string = String::from_utf8(StringView { key.value()->bytes() }); !string.is_error() && !string.value().is_empty()) {
            m_google_safe_browsing_key = string.release_value();
            m_google_safe_browsing_key_kept = true;
        }
    }
}

void Application::set_google_safe_browsing_key(Optional<String> key)
{
    if (key.has_value() && key->is_empty())
        key.clear();
    m_google_safe_browsing_key = key;
    m_google_safe_browsing_key_kept = false;
    m_google_safe_browsing_cache.clear();
    // NB: A browser of tests or automation keeps the key only while it runs.
    if (!m_uses_system_keystore)
        return;
    if (key.has_value()) {
        // The key is kept only in the system keystore, never in a plain file; without one it lasts until the browser quits.
        if (auto result = SystemKeystore::store_secret(google_safe_browsing_key_name, profile().paths().data, "Dumango Browser: API-Schlüssel für Google Safe Browsing"sv, key->bytes()); result.is_error())
            warnln("Unable to keep the Google Safe Browsing key: {}", result.error());
        else
            m_google_safe_browsing_key_kept = true;
    } else {
        (void)SystemKeystore::remove_secret(google_safe_browsing_key_name, profile().paths().data);
    }
}

Optional<SafeBrowsingMatch> Application::match_cached_google_safe_browsing_hashes(Vector<ByteBuffer> const& full_hashes) const
{
    for (auto const& full_hash : full_hashes) {
        auto prefix = (static_cast<u32>(full_hash[0]) << 24) | (full_hash[1] << 16) | (full_hash[2] << 8) | full_hash[3];
        auto entry = m_google_safe_browsing_cache.get(prefix);
        if (!entry.has_value())
            continue;
        for (auto const& cached : entry->full_hashes) {
            if (cached.hash == full_hash)
                return SafeBrowsingMatch { cached.threat, "Google Safe Browsing"sv, true };
        }
    }
    return {};
}

// https://developers.google.com/safe-browsing/reference/rest/v5/hashes/search
void Application::check_url_with_google_safe_browsing(URL::URL const& url, Function<void(SafeBrowsingMatch)> on_match, Function<void(bool answered)> on_finished)
{
    auto finish = [&](bool answered) {
        if (on_finished)
            on_finished(answered);
    };
    if (!google_safe_browsing_enabled() || !url.scheme().is_one_of("http"sv, "https"sv)) {
        finish(false);
        return;
    }

    // The full hashes of the page's expressions, and the 4-byte prefixes that are all Google learns of them.
    Vector<ByteBuffer> full_hashes;
    Vector<u32> prefixes_to_ask;
    auto now = UnixDateTime::now();
    for (auto const& expression : SafeBrowsing::lookup_expressions(url)) {
        auto digest = Crypto::Hash::digest(Crypto::Hash::HashKind::SHA256, expression.bytes());
        auto full_hash = MUST(ByteBuffer::copy(digest.bytes()));
        auto prefix = (static_cast<u32>(full_hash[0]) << 24) | (full_hash[1] << 16) | (full_hash[2] << 8) | full_hash[3];
        auto cached = m_google_safe_browsing_cache.get(prefix);
        if ((!cached.has_value() || cached->expires_at <= now) && !prefixes_to_ask.contains_slow(prefix))
            prefixes_to_ask.append(prefix);
        full_hashes.append(move(full_hash));
    }

    if (prefixes_to_ask.is_empty()) {
        if (auto match = match_cached_google_safe_browsing_hashes(full_hashes); match.has_value())
            on_match(*match);
        finish(true);
        return;
    }

    // NB: Tests point the check at a server of their own.
    auto endpoint = Core::Environment::get("LADYBIRD_GOOGLE_SAFE_BROWSING_ENDPOINT"sv).value_or("https://safebrowsing.googleapis.com/v5/hashes:search"sv);
    StringBuilder request_url;
    // NB: The key travels in a header, so it shows up in no URL, log or error message.
    request_url.append(endpoint);
    for (auto prefix : prefixes_to_ask) {
        u8 bytes[4] = { static_cast<u8>(prefix >> 24), static_cast<u8>(prefix >> 16), static_cast<u8>(prefix >> 8), static_cast<u8>(prefix) };
        auto encoded = MUST(encode_base64({ bytes, 4 }));
        request_url.appendff("{}hashPrefixes={}", request_url.string_view().contains('?') ? '&' : '?', URL::percent_encode(encoded.bytes_as_string_view(), URL::PercentEncodeSet::Component));
    }
    auto parsed = URL::Parser::basic_parse(request_url.string_view());
    auto client = request_server_client();
    if (!parsed.has_value() || client.is_error()) {
        finish(false);
        return;
    }

    auto request_headers = HTTP::HeaderList::create();
    request_headers->set({ "User-Agent"sv, Web::default_user_agent });
    request_headers->set({ "X-Goog-Api-Key"sv, m_google_safe_browsing_key->bytes_as_string_view() });
    auto request = client.value()->start_request("GET"sv, *parsed, {}, *request_headers, {}, HTTP::CacheMode::NoStore, HTTP::Cookie::IncludeCredentials::No);
    if (!request) {
        finish(false);
        return;
    }

    auto request_id = m_next_google_safe_browsing_request_id++;
    m_google_safe_browsing_requests.set(request_id, *request);
    request->set_buffered_request_finished_callback(
        [this, request_id, prefixes_to_ask = move(prefixes_to_ask), full_hashes = move(full_hashes), on_match = move(on_match), on_finished = move(on_finished)](u64, Requests::RequestTimingInfo const&, Optional<Requests::NetworkError> const& network_error, NonnullRefPtr<HTTP::HeaderList>, Optional<u32> response_code, Optional<String>, Requests::CacheState, Core::ImmutableBytes payload_bytes) mutable {
            auto payload = payload_bytes.bytes();
            Core::deferred_invoke([this, request_id] { m_google_safe_browsing_requests.remove(request_id); });
            auto finish = [&](bool answered) {
                if (on_finished)
                    on_finished(answered);
            };
            if (network_error.has_value() || response_code != 200u)
                return finish(false);
            auto json = JsonValue::from_string(payload);
            if (json.is_error() || !json.value().is_object())
                return finish(false);
            auto const& response = json.value().as_object();

            // The cache duration applies to every prefix that was asked for, whether a full hash came back for it or not.
            auto duration = AK::Duration::from_seconds(300);
            if (auto cache_duration = response.get_string("cacheDuration"sv); cache_duration.has_value()) {
                auto seconds = cache_duration->bytes_as_string_view().trim("s"sv, TrimMode::Right);
                if (auto value = seconds.to_number<double>(); value.has_value())
                    duration = AK::Duration::from_milliseconds(static_cast<i64>(clamp(*value, 0.0, 24.0 * 60 * 60) * 1000));
            }
            auto expires_at = UnixDateTime::now() + duration;
            for (auto prefix : prefixes_to_ask)
                m_google_safe_browsing_cache.set(prefix, { expires_at, {} });

            if (auto hashes = response.get_array("fullHashes"sv); hashes.has_value()) {
                hashes->for_each([&](JsonValue const& value) {
                    if (!value.is_object())
                        return;
                    auto hash_string = value.as_object().get_string("fullHash"sv);
                    auto details = value.as_object().get_array("fullHashDetails"sv);
                    if (!hash_string.has_value() || !details.has_value())
                        return;
                    auto hash = decode_base64(*hash_string);
                    if (hash.is_error() || hash.value().size() != 32)
                        return;

                    Optional<SafeBrowsingThreat> threat;
                    details->for_each([&](JsonValue const& detail) {
                        if (!detail.is_object())
                            return;
                        // NB: A detail with an attribute this client does not enforce, such as CANARY or FRAME_ONLY, is
                        //     disregarded, as the API asks.
                        if (auto attributes = detail.as_object().get_array("attributes"sv); attributes.has_value() && !attributes->is_empty())
                            return;
                        auto type = detail.as_object().get_string("threatType"sv);
                        if (type == "SOCIAL_ENGINEERING"sv)
                            threat = SafeBrowsingThreat::Phishing;
                        else if (!threat.has_value() && type.has_value() && type->is_one_of("MALWARE"sv, "UNWANTED_SOFTWARE"sv, "POTENTIALLY_HARMFUL_APPLICATION"sv))
                            threat = SafeBrowsingThreat::Malware;
                    });
                    if (!threat.has_value())
                        return;
                    auto const& bytes = hash.value();
                    auto prefix = (static_cast<u32>(bytes[0]) << 24) | (bytes[1] << 16) | (bytes[2] << 8) | bytes[3];
                    m_google_safe_browsing_cache.ensure(prefix, [&] { return GoogleSafeBrowsingCacheEntry { expires_at, {} }; }).full_hashes.append({ hash.release_value(), *threat });
                });
            }

            if (auto match = match_cached_google_safe_browsing_hashes(full_hashes); match.has_value())
                on_match(*match);
            finish(true);
        });
}

static constexpr auto safe_browsing_update_interval = AK::Duration::from_seconds(12 * 60 * 60);
// NB: A feed bigger than this is not a list of URLs, and is not kept.
static constexpr size_t safe_browsing_feed_size_limit = 64 * MiB;

ByteString Application::safe_browsing_index_path(StringView identifier) const
{
    return safe_browsing_path(ByteString::formatted("{}.index", identifier));
}

// The index replaces the old one whole, and one that cannot be written leaves the list to be parsed at the next start.
void Application::save_safe_browsing_index(StringView identifier) const
{
    auto list_status = Core::System::stat(safe_browsing_path(ByteString::formatted("{}.txt", identifier)));
    if (list_status.is_error())
        return;
    auto index = m_safe_browsing->feed_index(identifier, static_cast<u64>(list_status.value().st_size), static_cast<i64>(list_status.value().st_mtime));
    if (!index.has_value())
        return;

    auto path = safe_browsing_index_path(identifier);
    auto temporary_path = ByteString::formatted("{}.new", path);
    auto result = [&]() -> ErrorOr<void> {
        auto file = TRY(Core::File::open(temporary_path, Core::File::OpenMode::Write | Core::File::OpenMode::Truncate));
        TRY(file->write_until_depleted(index->bytes()));
        file->close();
        TRY(FileSystem::move_file(path, temporary_path, FileSystem::PreserveMode::Nothing));
        return {};
    }();
    if (result.is_error()) {
        (void)FileSystem::remove(temporary_path, FileSystem::RecursionMode::Disallowed);
        (void)FileSystem::remove(path, FileSystem::RecursionMode::Disallowed);
    }
}

ByteString Application::safe_browsing_path(StringView file) const
{
    return LexicalPath::join(profile().paths().data, "SafeBrowsing"sv, file).string();
}

void Application::load_safe_browsing_state()
{
    // NB: The online check is on by default. Who turned off the connections the browser makes by itself, as the
    //     installer offers, has it off too until they turn it on.
    m_reputation_check_enabled = m_settings->background_networking_enabled();
    if (auto state = read_json_file(safe_browsing_path("State.json"sv)); !state.is_error()) {
        m_safe_browsing_enabled = state.value().get_bool("enabled"sv).value_or(true);
        m_reputation_check_enabled = state.value().get_bool("reputationCheck"sv).value_or(m_reputation_check_enabled);
        if (auto hosts = state.value().get_array("reportedHosts"sv); hosts.has_value()) {
            hosts->for_each([&](JsonValue const& host) {
                if (host.is_string())
                    m_reported_phishing_hosts.set(host.as_string());
            });
        }
        if (auto updated_at = state.value().get_object("updatedAt"sv); updated_at.has_value()) {
            updated_at->for_each_member([&](String const& feed, JsonValue const& time) {
                if (time.is_integer<i64>())
                    m_safe_browsing_updated_at.set(feed, UnixDateTime::from_milliseconds_since_epoch(time.as_integer<i64>()));
            });
        }
    }

    seed_safe_browsing_lists_from_snapshot();

    // OPTIMIZATION: Each list is kept beside an index of its entries, made when it is saved, which loads without parsing
    //               the list. A missing, damaged or outdated index falls back to the list, and is made again from it.
    for (auto const& feed : SafeBrowsing::feeds()) {
        auto list_path = safe_browsing_path(ByteString::formatted("{}.txt", feed.identifier));
        auto list_status = Core::System::stat(list_path);
        if (list_status.is_error())
            continue;
        auto list_size = static_cast<u64>(list_status.value().st_size);
        auto list_modified = static_cast<i64>(list_status.value().st_mtime);

        if (auto index_file = Core::File::open(safe_browsing_index_path(feed.identifier), Core::File::OpenMode::Read); !index_file.is_error()) {
            if (auto index = index_file.value()->read_until_eof(); !index.is_error() && m_safe_browsing->set_feed_index(feed.identifier, index.value().bytes(), list_size, list_modified))
                continue;
        }

        auto file = Core::File::open(list_path, Core::File::OpenMode::Read);
        if (file.is_error())
            continue;
        if (auto contents = file.value()->read_until_eof(); !contents.is_error()) {
            m_safe_browsing->set_feed_contents(feed.identifier, StringView { contents.value().bytes() });
            save_safe_browsing_index(feed.identifier);
        }
    }
    m_safe_browsing->set_reported_hosts(m_reported_phishing_hosts);
}

// The browser comes with the lists as they were when it was built, so that a new profile is protected from its first
// page on, before any list could be downloaded, and a profile whose lists are older than those of an update gets the
// newer ones. The regular update replaces them as soon as it may.
void Application::seed_safe_browsing_lists_from_snapshot()
{
    // NB: A temporary profile, as tests use, starts without lists, unless a test asks for those of a new profile.
    if (profile().is_temporary() && !Core::Environment::get("LADYBIRD_SAFE_BROWSING_SNAPSHOT_IN_TESTS"sv).has_value())
        return;
    // NB: Tests that bring lists of their own keep them alone.
    if (Core::Environment::has("LADYBIRD_NO_SAFE_BROWSING_SNAPSHOT"sv))
        return;
    auto snapshot_directory = LexicalPath::join(WebView::s_ladybird_resource_root, "ladybird"sv, "safe-browsing"sv).string();
    auto snapshot_info = read_json_file(LexicalPath::join(snapshot_directory, "snapshot.json"sv).string());
    if (snapshot_info.is_error())
        return;
    auto created_at_ms = snapshot_info.value().get_integer<i64>("createdAt"sv);
    if (!created_at_ms.has_value())
        return;
    auto created_at = UnixDateTime::from_milliseconds_since_epoch(*created_at_ms);

    bool seeded_any = false;
    bool all_from_snapshot = true;
    for (auto const& feed : SafeBrowsing::feeds()) {
        auto feed_name = MUST(String::from_utf8(feed.identifier));
        auto list_path = safe_browsing_path(ByteString::formatted("{}.txt", feed.identifier));
        auto updated_at = m_safe_browsing_updated_at.get(feed_name);
        bool has_list = !Core::System::stat(list_path).is_error();
        if (has_list && updated_at.has_value() && *updated_at >= created_at) {
            all_from_snapshot = all_from_snapshot && *updated_at == created_at;
            continue;
        }

        auto snapshot_path = LexicalPath::join(snapshot_directory, ByteString::formatted("{}.txt", feed.identifier)).string();
        auto snapshot_file = Core::File::open(snapshot_path, Core::File::OpenMode::Read);
        if (snapshot_file.is_error()) {
            all_from_snapshot = false;
            continue;
        }
        auto contents = snapshot_file.value()->read_until_eof();
        if (contents.is_error() || contents.value().is_empty()) {
            all_from_snapshot = false;
            continue;
        }

        if (Core::Directory::create(LexicalPath { safe_browsing_path(""sv) }, Core::Directory::CreateDirectories::Yes).is_error())
            return;
        // NB: The list is written beside its place and moved there, so a crash leaves either list whole.
        auto temporary_path = ByteString::formatted("{}.new", list_path);
        auto file = Core::File::open(temporary_path, Core::File::OpenMode::Write | Core::File::OpenMode::Truncate);
        if (file.is_error() || file.value()->write_until_depleted(contents.value().bytes()).is_error()) {
            (void)Core::System::unlink(temporary_path);
            all_from_snapshot = false;
            continue;
        }
        file.value()->close();
        if (Core::System::rename(temporary_path, list_path).is_error()) {
            (void)Core::System::unlink(temporary_path);
            all_from_snapshot = false;
            continue;
        }
        (void)Core::System::unlink(safe_browsing_index_path(feed.identifier));
        m_safe_browsing_updated_at.set(feed_name, created_at);
        seeded_any = true;
    }

    m_safe_browsing_lists_from_snapshot = all_from_snapshot;
    if (seeded_any)
        persist_safe_browsing_state();
}

Optional<UnixDateTime> Application::safe_browsing_oldest_update() const
{
    Optional<UnixDateTime> oldest;
    for (auto const& feed : SafeBrowsing::feeds()) {
        auto updated_at = m_safe_browsing_updated_at.get(MUST(String::from_utf8(feed.identifier)));
        if (!updated_at.has_value())
            return {};
        if (!oldest.has_value() || *updated_at < *oldest)
            oldest = *updated_at;
    }
    return oldest;
}

bool Application::reputation_check_enabled() const
{
    if (!m_safe_browsing_enabled || !m_reputation_check_enabled)
        return false;
    // NB: A temporary profile, as tests use, asks no outside service, unless a test points the check at its own server.
    return !profile().is_temporary() || Core::Environment::get("LADYBIRD_REPUTATION_CHECK_ENDPOINT"sv).has_value();
}

void Application::set_reputation_check_enabled(bool enabled)
{
    if (m_reputation_check_enabled == enabled)
        return;
    m_reputation_check_enabled = enabled;
    m_reputation_cache.clear();
    persist_safe_browsing_state();
}

// https://www.rfc-editor.org/rfc/rfc1035#section-4.1
static Optional<ByteBuffer> dns_query_for_host(StringView host)
{
    host = host.trim("."sv, TrimMode::Right);
    if (host.is_empty() || host.length() > 253)
        return {};
    ByteBuffer query;
    // NB: The ID is 0, as DNS over HTTPS asks for cache-friendliness (RFC 8484, section 4.1). Recursion desired.
    u8 header[12] = { 0, 0, 0x01, 0x00, 0, 1, 0, 0, 0, 0, 0, 0 };
    query.append(header, sizeof(header));
    for (auto label : host.split_view('.', SplitBehavior::KeepEmpty)) {
        if (label.is_empty() || label.length() > 63)
            return {};
        query.append(static_cast<u8>(label.length()));
        query.append(label.bytes());
    }
    // The root, then QTYPE A and QCLASS IN.
    u8 question_end[5] = { 0, 0, 1, 0, 1 };
    query.append(question_end, sizeof(question_end));
    return query;
}

// https://docs.quad9.net/FAQs/#identifying-a-quad9-block
// Quad9 answers a host it blocks for a threat with NXDOMAIN and no authority records; a host that does not exist gets
// NXDOMAIN with the SOA record of its zone.
void Application::check_url_with_quad9(URL::URL const& url, Function<void(SafeBrowsingMatch)> on_match, Function<void(bool answered)> on_finished)
{
    auto finish = [&](bool answered) {
        if (on_finished)
            on_finished(answered);
    };
    if (!reputation_check_enabled() || !url.scheme().is_one_of("http"sv, "https"sv) || !url.host().has_value() || !url.host()->is_domain()) {
        finish(false);
        return;
    }
    // NB: Names that never reach a public resolver, such as localhost or a name on the local network, are not asked.
    auto host = url.host()->get<String>().to_ascii_lowercase();
    auto host_view = host.bytes_as_string_view();
    if (url.host()->is_loopback_or_localhost() || !host_view.contains('.') || host_view.ends_with(".local"sv) || host_view.ends_with(".internal"sv)
        || host_view.ends_with(".lan"sv) || host_view.ends_with(".home.arpa"sv) || host_view.ends_with(".test"sv)) {
        if (!Core::Environment::get("LADYBIRD_REPUTATION_CHECK_ENDPOINT"sv).has_value()) {
            finish(false);
            return;
        }
    }

    auto make_match = [] { return SafeBrowsingMatch { SafeBrowsingThreat::Dangerous, "Quad9"sv, true }; };
    if (auto cached = m_reputation_cache.get(host); cached.has_value() && cached->expires_at > UnixDateTime::now()) {
        if (cached->blocked)
            on_match(make_match());
        finish(true);
        return;
    }

    auto query = dns_query_for_host(host_view);
    auto client = request_server_client();
    if (!query.has_value() || client.is_error()) {
        finish(false);
        return;
    }
    auto encoded = MUST(encode_base64url(query->bytes(), AK::OmitPadding::Yes));
    ask_quad9(move(host), move(encoded), 0, move(on_match), move(on_finished));
}

// NB: Quad9 answers at the name and at the two addresses of its service, which its certificate names. Asking the
//     addresses when the name fails keeps the check working when the system's own resolver does not.
static constexpr Array quad9_endpoints { "https://dns.quad9.net/dns-query"sv, "https://9.9.9.9/dns-query"sv, "https://149.112.112.112/dns-query"sv };
static constexpr auto quad9_attempt_timeout = AK::Duration::from_seconds(3);

void Application::ask_quad9(String host, String encoded_query, size_t endpoint_index, Function<void(SafeBrowsingMatch)> on_match, Function<void(bool answered)> on_finished)
{
    auto give_up = [&] {
        if (on_finished)
            on_finished(false);
    };
    // NB: Tests point the check at a server of their own, which is then the only one asked.
    auto test_endpoint = Core::Environment::get("LADYBIRD_REPUTATION_CHECK_ENDPOINT"sv);
    auto endpoint_count = test_endpoint.has_value() ? 1 : quad9_endpoints.size();
    auto client = request_server_client();
    if (endpoint_index >= endpoint_count || client.is_error())
        return give_up();
    auto endpoint = test_endpoint.has_value() ? *test_endpoint : quad9_endpoints[endpoint_index];
    auto parsed = URL::Parser::basic_parse(ByteString::formatted("{}?dns={}", endpoint, encoded_query));
    if (!parsed.has_value())
        return give_up();

    auto request_headers = HTTP::HeaderList::create();
    request_headers->set({ "Accept"sv, "application/dns-message"sv });
    request_headers->set({ "User-Agent"sv, Web::default_user_agent });
    auto request = client.value()->start_request("GET"sv, *parsed, {}, *request_headers, {}, HTTP::CacheMode::NoStore, HTTP::Cookie::IncludeCredentials::No);
    if (!request)
        return ask_quad9(move(host), move(encoded_query), endpoint_index + 1, move(on_match), move(on_finished));

    struct Attempt : RefCounted<Attempt> {
        String host;
        String encoded_query;
        Function<void(SafeBrowsingMatch)> on_match;
        Function<void(bool answered)> on_finished;
        bool done { false };
    };
    auto attempt = make_ref_counted<Attempt>();
    attempt->host = move(host);
    attempt->encoded_query = move(encoded_query);
    attempt->on_match = move(on_match);
    attempt->on_finished = move(on_finished);

    auto request_id = m_next_reputation_request_id++;
    m_reputation_requests.set(request_id, *request);
    // A server that does not answer is given up on, and the next one is asked.
    auto try_next = [this, attempt, endpoint_index, request_id] {
        if (exchange(attempt->done, true))
            return;
        Core::deferred_invoke([this, attempt, endpoint_index, request_id] {
            m_reputation_requests.remove(request_id);
            ask_quad9(move(attempt->host), move(attempt->encoded_query), endpoint_index + 1, move(attempt->on_match), move(attempt->on_finished));
        });
    };
    auto timeout = Core::Timer::create_single_shot(quad9_attempt_timeout, [this, request_id, try_next] {
        if (auto request = m_reputation_requests.get(request_id); request.has_value())
            (*request)->stop();
        try_next();
    });
    timeout->start();
    request->set_buffered_request_finished_callback(
        [this, request_id, attempt, timeout, try_next](u64, Requests::RequestTimingInfo const&, Optional<Requests::NetworkError> const& network_error, NonnullRefPtr<HTTP::HeaderList>, Optional<u32> response_code, Optional<String>, Requests::CacheState, Core::ImmutableBytes payload_bytes) mutable {
            timeout->stop();
            if (attempt->done)
                return;
            auto payload = payload_bytes.bytes();
            if (network_error.has_value() || response_code != 200u || payload.size() < 12 || (payload[2] & 0x80) == 0)
                return try_next();
            attempt->done = true;
            Core::deferred_invoke([this, request_id] { m_reputation_requests.remove(request_id); });
            auto finish = [&](bool answered) {
                if (attempt->on_finished)
                    attempt->on_finished(answered);
            };
            auto response_code_in_dns = payload[3] & 0x0f;
            auto authority_count = (static_cast<u16>(payload[8]) << 8) | payload[9];
            // NB: SERVFAIL and the like say nothing about the host.
            if (response_code_in_dns != 0 && response_code_in_dns != 3)
                return finish(false);
            bool blocked = response_code_in_dns == 3 && authority_count == 0;
            // NB: A host found harmless is asked again after a while, as threat lists change by the hour.
            m_reputation_cache.set(attempt->host, { UnixDateTime::now() + AK::Duration::from_seconds(blocked ? 60 * 60 : 30 * 60), blocked });
            if (m_reputation_cache.size() > 10000)
                m_reputation_cache.clear();
            if (blocked && attempt->on_match)
                attempt->on_match(SafeBrowsingMatch { SafeBrowsingThreat::Dangerous, "Quad9"sv, true });
            finish(true);
        });
}

void Application::check_url_online(URL::URL const& url, Function<void(SafeBrowsingMatch)> on_match, Function<void(bool answered)> on_finished)
{
    struct State : RefCounted<State> {
        Function<void(SafeBrowsingMatch)> on_match;
        Function<void(bool answered)> on_finished;
        int pending { 2 };
        bool matched { false };
        bool answered { false };
        bool finished { false };
    };
    auto state = make_ref_counted<State>();
    state->on_match = move(on_match);
    state->on_finished = move(on_finished);
    auto report = [state] {
        return [state](SafeBrowsingMatch match) {
            if (exchange(state->matched, true))
                return;
            if (state->on_match)
                state->on_match(match);
        };
    };
    // NB: Whoever waits for the answer, as the banking window does, waits no longer than this, even if a service hangs:
    //     the checks that answered by then count, and a missing answer is reported as such. The timer lives as long as
    //     a check that has not answered.
    auto timeout = Core::Timer::create_single_shot(AK::Duration::from_seconds(8), [state] {
        if (exchange(state->finished, true))
            return;
        if (state->on_finished)
            state->on_finished(state->answered);
    });
    timeout->start();
    auto done = [state, timeout] {
        return [state, timeout](bool answered) {
            state->answered = state->answered || answered;
            if (--state->pending > 0 || exchange(state->finished, true))
                return;
            timeout->stop();
            if (state->on_finished)
                state->on_finished(state->answered);
        };
    };
    check_url_with_quad9(url, report(), done());
    check_url_with_google_safe_browsing(url, report(), done());
}

void Application::persist_safe_browsing_state() const
{
    JsonObject state;
    state.set("enabled"sv, m_safe_browsing_enabled);
    state.set("reputationCheck"sv, m_reputation_check_enabled);
    JsonArray hosts;
    for (auto const& host : m_reported_phishing_hosts)
        hosts.must_append(host);
    state.set("reportedHosts"sv, move(hosts));
    JsonObject updated_at;
    for (auto const& [feed, time] : m_safe_browsing_updated_at)
        updated_at.set(feed, time.milliseconds_since_epoch());
    state.set("updatedAt"sv, move(updated_at));

    if (auto result = Core::Directory::create(LexicalPath { safe_browsing_path(""sv) }, Core::Directory::CreateDirectories::Yes); result.is_error())
        return;
    if (auto result = write_json_file(safe_browsing_path("State.json"sv), state); result.is_error())
        warnln("Unable to save the state of the phishing protection: {}", result.error());
}

void Application::set_safe_browsing_enabled(bool enabled)
{
    if (m_safe_browsing_enabled == enabled)
        return;
    m_safe_browsing_enabled = enabled;
    persist_safe_browsing_state();
    if (enabled)
        start_safe_browsing_update();
}

Vector<String> Application::reported_phishing_hosts() const
{
    Vector<String> hosts;
    for (auto const& host : m_reported_phishing_hosts)
        hosts.append(host);
    quick_sort(hosts);
    return hosts;
}

void Application::report_phishing_host(String host)
{
    m_reported_phishing_hosts.set(move(host));
    m_safe_browsing->set_reported_hosts(m_reported_phishing_hosts);
    persist_safe_browsing_state();
}

void Application::forget_reported_phishing_host(StringView host)
{
    m_reported_phishing_hosts.remove_all_matching([&](auto const& reported) { return reported == host; });
    m_safe_browsing->set_reported_hosts(m_reported_phishing_hosts);
    persist_safe_browsing_state();
}

Optional<UnixDateTime> Application::safe_browsing_last_update() const
{
    Optional<UnixDateTime> last_update;
    for (auto const& [feed, time] : m_safe_browsing_updated_at) {
        if (!last_update.has_value() || time > *last_update)
            last_update = time;
    }
    return last_update;
}

void Application::start_safe_browsing_update(bool forced)
{
    // NB: The lists protect a new profile from its first page on, so they come whenever the browser may connect to
    //     services on its own at all, even where the filter lists wait for the user's choice. Fetching public lists
    //     tells nobody anything about the user. A temporary profile, as tests use, downloads none.
    if (!m_safe_browsing_enabled || m_safe_browsing_update_request || profile().is_temporary())
        return;
    if (!forced && !m_settings->background_networking_enabled())
        return;

    m_pending_safe_browsing_feeds.clear();
    m_safe_browsing_remaining_parts.clear();
    m_safe_browsing_finished_parts.clear();
    m_safe_browsing_run.clear();
    for (auto const& feed : SafeBrowsing::feeds()) {
        auto updated_at = m_safe_browsing_updated_at.get(MUST(String::from_utf8(feed.identifier)));
        if (forced || !updated_at.has_value() || UnixDateTime::now() - *updated_at >= safe_browsing_update_interval) {
            m_pending_safe_browsing_feeds.append(feed.identifier);
            m_safe_browsing_run.append({ .identifier = feed.identifier, .name = feed.name, .state = SafeBrowsingFeedStatus::State::Waiting, .entries = 0, .updated_at = {}, .error = {} });
        }
    }
    update_next_safe_browsing_feed();
}

void Application::update_next_safe_browsing_feed()
{
    if (m_pending_safe_browsing_feeds.is_empty() || m_safe_browsing_update_request)
        return;
    auto identifier = m_pending_safe_browsing_feeds.first();
    auto feed = find_value(SafeBrowsing::feeds(), [&](auto const& feed) { return feed.identifier == identifier; });
    m_safe_browsing_failure = {};
    m_safe_browsing_feed_unchanged = false;
    for (auto& status : m_safe_browsing_run) {
        if (status.identifier == identifier)
            status.state = SafeBrowsingFeedStatus::State::Loading;
    }
    auto url = m_safe_browsing_redirect_url.has_value()  ? exchange(m_safe_browsing_redirect_url, {})
        : !m_safe_browsing_remaining_parts.is_empty() ? Optional<URL::URL> { m_safe_browsing_remaining_parts.first() }
                                                      : URL::Parser::basic_parse(m_safe_browsing_use_mirror ? feed->mirror_url : feed->url);
    auto client = request_server_client();
    if (!url.has_value() || client.is_error()) {
        m_safe_browsing_failure = "Der Netzwerkdienst ist nicht verfügbar"_string;
        finish_safe_browsing_feed_update(false);
        return;
    }

    auto request_headers = HTTP::HeaderList::create();
    request_headers->set({ "User-Agent"sv, Web::default_user_agent });
    m_safe_browsing_update_payload.clear();
    m_safe_browsing_update_response_ok = false;
    m_safe_browsing_update_request_url = *url;
    m_safe_browsing_update_request = client.value()->start_request("GET"sv, *url, {}, *request_headers, {}, HTTP::CacheMode::NoStore, HTTP::Cookie::IncludeCredentials::No);
    if (!m_safe_browsing_update_request) {
        finish_safe_browsing_feed_update(false);
        return;
    }

    auto timeout = Core::Timer::create_single_shot(AK::Duration::from_seconds(60), [this] {
        warnln("Download of a phishing protection list timed out");
        m_safe_browsing_failure = "Zeitüberschreitung nach einer Minute"_string;
        if (auto request = m_safe_browsing_update_request)
            request->stop();
    });
    m_safe_browsing_update_request->set_stop_callback([this, timeout] {
        timeout->stop();
        finish_safe_browsing_feed_update(false);
    });
    timeout->start();

    auto receive = [this](ReadonlyBytes data) {
        if (m_safe_browsing_update_payload.size() + data.size() > safe_browsing_feed_size_limit) {
            m_safe_browsing_update_response_ok = false;
            m_safe_browsing_failure = "Die Liste ist größer als erlaubt"_string;
            return;
        }
        m_safe_browsing_update_payload.append(data);
    };
    m_safe_browsing_update_request->set_unbuffered_request_callbacks(
        [this](NonnullRefPtr<HTTP::HeaderList> headers, Optional<u32> response_code, Optional<String> const&, Requests::CacheState) {
            m_safe_browsing_update_response_ok = response_code.has_value() && *response_code >= 200 && *response_code < 300;
            if (!m_safe_browsing_update_response_ok)
                m_safe_browsing_failure = MUST(String::formatted("Der Server antwortete mit Fehler {}", response_code.value_or(0)));
            // NB: A feed that moved is followed over HTTPS, a few times at most.
            if (response_code.has_value() && Web::Fetch::Infrastructure::is_redirect_status(*response_code) && m_safe_browsing_redirect_count < 5) {
                if (auto location = headers->get("Location"sv); location.has_value()) {
                    auto target = URL::Parser::basic_parse(*location, m_safe_browsing_update_request_url);
                    if (target.has_value() && target->scheme() == "https"sv) {
                        m_safe_browsing_redirect_url = target.release_value();
                        ++m_safe_browsing_redirect_count;
                    }
                }
            }
        },
        [receive](Requests::ResponseData data) { receive(data.bytes()); },
        [receive](Core::ImmutableBytes data) { receive(data.bytes()); },
        [this, timeout](u64, Requests::RequestTimingInfo const&, Optional<Requests::NetworkError> network_error) {
            timeout->stop();
            auto saved = false;
            if (network_error.has_value() && m_safe_browsing_failure.is_empty())
                m_safe_browsing_failure = "Keine Verbindung zum Server"_string;
            // A list that came back empty, as a broken server or someone in between can answer, keeps the one before.
            if (!network_error.has_value() && m_safe_browsing_update_response_ok && StringView { m_safe_browsing_update_payload.bytes() }.trim_whitespace().is_empty()) {
                m_safe_browsing_update_response_ok = false;
                m_safe_browsing_failure = "Die Liste kam leer an; die bisherige bleibt aktiv"_string;
            }
            if (!network_error.has_value() && m_safe_browsing_update_response_ok && !m_pending_safe_browsing_feeds.is_empty()) {
                auto feed = find_value(SafeBrowsing::feeds(), [&](auto const& feed) { return feed.identifier == m_pending_safe_browsing_feeds.first(); });
                if (feed->url_is_manifest && !m_safe_browsing_use_mirror && !take_part_of_safe_browsing_feed()) {
                    finish_safe_browsing_feed_update(false);
                    return;
                }
            }
            if (!network_error.has_value() && m_safe_browsing_update_response_ok && !m_pending_safe_browsing_feeds.is_empty()) {
                auto identifier = m_pending_safe_browsing_feeds.first();
                auto path = safe_browsing_path(ByteString::formatted("{}.txt", identifier));
                // NB: A list whose contents did not change since the last time is reported as up to date.
                if (auto previous = Core::File::open(path, Core::File::OpenMode::Read); !previous.is_error()) {
                    if (auto contents = previous.value()->read_until_eof(); !contents.is_error())
                        m_safe_browsing_feed_unchanged = contents.value().bytes() == m_safe_browsing_update_payload.bytes();
                }
                // NB: A list that shrank to a small part of the one before is more likely cut off or tampered with than
                //     cleared of most of its threats, so the one before stays active.
                size_t new_entries = 0;
                StringView { m_safe_browsing_update_payload.bytes() }.for_each_split_view('\n', SplitBehavior::Nothing, [&](StringView line) {
                    line = line.trim_whitespace();
                    if (!line.is_empty() && !line.starts_with('#'))
                        ++new_entries;
                });
                auto old_entries = m_safe_browsing->entry_count(identifier);
                bool suspiciously_small = old_entries >= 1000 && new_entries * 4 < old_entries;
                if (suspiciously_small)
                    m_safe_browsing_failure = "Die neue Liste ist verdächtig klein; die bisherige bleibt aktiv"_string;
                auto result = suspiciously_small ? ErrorOr<void> { Error::from_errno(EINVAL) } : [&]() -> ErrorOr<void> {
                    TRY(Core::Directory::create(LexicalPath { safe_browsing_path(""sv) }, Core::Directory::CreateDirectories::Yes));
                    auto file = TRY(Core::File::open(path, Core::File::OpenMode::Write | Core::File::OpenMode::Truncate));
                    TRY(file->write_until_depleted(m_safe_browsing_update_payload.bytes()));
                    return {};
                }();
                if (result.is_error() && !suspiciously_small)
                    m_safe_browsing_failure = "Die Liste ließ sich nicht speichern"_string;
                if (!result.is_error()) {
                    m_safe_browsing->set_feed_contents(identifier, StringView { m_safe_browsing_update_payload.bytes() });
                    save_safe_browsing_index(identifier);
                    m_safe_browsing_updated_at.set(MUST(String::from_utf8(identifier)), UnixDateTime::now());
                    saved = true;
                }
            }
            finish_safe_browsing_feed_update(saved);
        });
}

// Takes what arrived of a list with a manifest, which is the manifest or one of its files. Returns whether the whole list
// is in the payload now. Otherwise, the next file is asked for, or the list failed.
bool Application::take_part_of_safe_browsing_feed()
{
    if (m_safe_browsing_remaining_parts.is_empty()) {
        m_safe_browsing_finished_parts.clear();
        // NB: The files are next to the address the manifest came from, which a redirect may have changed.
        m_safe_browsing_remaining_parts = SafeBrowsing::parts_of_manifest(m_safe_browsing_update_request_url, StringView { m_safe_browsing_update_payload.bytes() });
        m_safe_browsing_asks_for_next_part = !m_safe_browsing_remaining_parts.is_empty();
        if (!m_safe_browsing_asks_for_next_part)
            m_safe_browsing_failure = "Das Verzeichnis der Liste ist unbrauchbar"_string;
        return false;
    }

    if (m_safe_browsing_finished_parts.size() + m_safe_browsing_update_payload.size() >= safe_browsing_feed_size_limit) {
        m_safe_browsing_failure = "Die Liste ist größer als erlaubt"_string;
        return false;
    }
    m_safe_browsing_remaining_parts.take_first();
    m_safe_browsing_finished_parts.append(m_safe_browsing_update_payload.bytes());
    // NB: The last line of a file may come without its end.
    m_safe_browsing_finished_parts.append('\n');
    if (!m_safe_browsing_remaining_parts.is_empty()) {
        m_safe_browsing_asks_for_next_part = true;
        return false;
    }
    m_safe_browsing_update_payload = move(m_safe_browsing_finished_parts);
    return true;
}

void Application::finish_safe_browsing_feed_update(bool saved)
{
    if (!m_safe_browsing_update_request)
        return;
    m_safe_browsing_update_request->set_stop_callback({});
    m_safe_browsing_update_request = nullptr;
    m_safe_browsing_update_payload.clear();
    // NB: A feed that moved is asked for again at its new address.
    if (m_safe_browsing_redirect_url.has_value() && !saved) {
        Core::deferred_invoke([this] { update_next_safe_browsing_feed(); });
        return;
    }
    m_safe_browsing_redirect_count = 0;
    if (exchange(m_safe_browsing_asks_for_next_part, false)) {
        Core::deferred_invoke([this] { update_next_safe_browsing_feed(); });
        return;
    }
    m_safe_browsing_remaining_parts.clear();
    m_safe_browsing_finished_parts.clear();
    // NB: A feed that failed at its own address is asked for once more where another site publishes the same list.
    if (!saved && !m_safe_browsing_use_mirror && !m_pending_safe_browsing_feeds.is_empty()) {
        auto identifier = m_pending_safe_browsing_feeds.first();
        auto feed = find_value(SafeBrowsing::feeds(), [&](auto const& feed) { return feed.identifier == identifier; });
        if (feed.has_value() && !feed->mirror_url.is_empty()) {
            warnln("Phishing protection list {} failed ({}); asking its mirror", identifier, m_safe_browsing_failure);
            m_safe_browsing_use_mirror = true;
            Core::deferred_invoke([this] { update_next_safe_browsing_feed(); });
            return;
        }
    }
    m_safe_browsing_use_mirror = false;
    if (!m_pending_safe_browsing_feeds.is_empty()) {
        auto identifier = m_pending_safe_browsing_feeds.take_first();
        for (auto& status : m_safe_browsing_run) {
            if (status.identifier != identifier)
                continue;
            using State = SafeBrowsingFeedStatus::State;
            status.state = !saved ? State::Failed : m_safe_browsing_feed_unchanged ? State::AlreadyCurrent : State::Updated;
            status.entries = m_safe_browsing->entry_count(identifier);
            status.updated_at = UnixDateTime::now();
            if (!saved)
                status.error = m_safe_browsing_failure.is_empty() ? "Unbekannter Fehler"_string : m_safe_browsing_failure;
        }
    }
    if (saved)
        persist_safe_browsing_state();
    // NB: The next feed starts on a later turn, outside of the request's callbacks.
    Core::deferred_invoke([this] { update_next_safe_browsing_feed(); });
}

void Application::initialize_page_options()
{
    m_user_agent_string = MUST(String::from_utf8(m_web_content_options.user_agent_preset.has_value()
            ? *WebView::user_agents.get(*m_web_content_options.user_agent_preset)
            : default_user_agent_for_settings()));
    m_scripting_enabled = m_browser_options.disable_scripting == DisableScripting::No;
    // NB: Allowing pop-ups on the command line, as tests do, holds whatever the settings say.
    m_blocks_pop_ups = m_browser_options.allow_popups == AllowPopups::No && (!m_settings || m_settings->blocks_pop_ups());
    update_website_color_scheme();

    create_platform_actions();
}

void Application::set_preferred_contrast(Web::CSS::PreferredContrast contrast)
{
    m_contrast = contrast;
    ViewImplementation::for_each_view([&](ViewImplementation& view) {
        view.set_preferred_contrast(m_contrast);
        return IterationDecision::Continue;
    });
}

void Application::platform_contrast_preference_changed()
{
    // Only Auto follows the platform.
    if (m_contrast != Web::CSS::PreferredContrast::Auto)
        return;
    ViewImplementation::for_each_view([&](ViewImplementation& view) {
        view.set_preferred_contrast(m_contrast);
        return IterationDecision::Continue;
    });
}

void Application::set_preferred_motion(Web::CSS::PreferredMotion motion)
{
    m_motion = motion;
    ViewImplementation::for_each_view([&](ViewImplementation& view) {
        view.set_preferred_motion(m_motion);
        return IterationDecision::Continue;
    });
}

void Application::platform_motion_preference_changed()
{
    // Only Auto follows the platform.
    if (m_motion != Web::CSS::PreferredMotion::Auto)
        return;
    ViewImplementation::for_each_view([&](ViewImplementation& view) {
        view.set_preferred_motion(m_motion);
        return IterationDecision::Continue;
    });
}

// NB: Tests and automation keep the browser's own name, which they check for.
StringView Application::default_user_agent_for_settings() const
{
    if (m_web_content_options.is_test_mode == IsTestMode::Yes || !m_settings || m_settings->identifies_as_ladybird())
        return Web::default_user_agent;
    return Web::chrome_like_user_agent;
}

void Application::set_user_agent_string(String user_agent)
{
    m_user_agent_string = move(user_agent);

    // Workers take no debug requests; the worker process manager hands the new value to every live worker.
    WorkerAgentManager::the().update_user_agent(m_user_agent_string);

    ViewImplementation::for_each_view([&](ViewImplementation& view) {
        view.debug_request("spoof-user-agent"sv, m_user_agent_string.to_byte_string());
        view.debug_request("clear-cache"sv); // Clear the cache to ensure requests are re-done with the new value.
        return IterationDecision::Continue;
    });
}

void Application::set_navigator_compatibility_mode(Web::NavigatorCompatibilityMode mode)
{
    m_navigator_compatibility_mode = mode;

    // Workers take no debug requests; the worker process manager hands the new value to every live worker.
    WorkerAgentManager::the().update_navigator_compatibility_mode(m_navigator_compatibility_mode);

    ViewImplementation::for_each_view([&](ViewImplementation& view) {
        view.debug_request("navigator-compatibility-mode"sv, navigator_compatibility_mode_to_string(m_navigator_compatibility_mode));
        view.debug_request("clear-cache"sv); // Clear the cache to ensure requests are re-done with the new value.
        return IterationDecision::Continue;
    });
}

static void send_debug_switch_to_every_view(StringView request, bool on)
{
    ViewImplementation::for_each_view([&](ViewImplementation& view) {
        view.debug_request(request, on ? "on"sv : "off"sv);
        return IterationDecision::Continue;
    });
}

void Application::set_scripting_enabled(bool enabled)
{
    m_scripting_enabled = enabled;
    send_debug_switch_to_every_view("scripting"sv, enabled);
}

void Application::set_blocks_pop_ups(bool blocks)
{
    if (m_settings && m_browser_options.allow_popups == AllowPopups::No && m_settings->blocks_pop_ups() != blocks) {
        // NB: The settings tell their observers, which apply the change.
        m_settings->set_blocks_pop_ups(blocks);
        return;
    }
    m_blocks_pop_ups = blocks;
    send_debug_switch_to_every_view("block-pop-ups"sv, blocks);
}

void Application::apply_pop_up_setting()
{
    if (m_browser_options.allow_popups == AllowPopups::Yes || !m_settings)
        return;
    auto blocks = m_settings->blocks_pop_ups();
    if (blocks == m_blocks_pop_ups)
        return;
    m_blocks_pop_ups = blocks;
    send_debug_switch_to_every_view("block-pop-ups"sv, blocks);
}

bool Application::blocks_pop_ups_for(URL::URL const& url, BrowsingSession const& session) const
{
    // NB: The choice for the host wins over the setting for all sites, as it does in the renderer.
    if (!m_settings)
        return m_blocks_pop_ups;
    auto host = host_for_settings(url);
    if (!host.is_empty() && session.hosts_allowed_pop_ups.contains(host))
        return false;
    if (!host.is_empty()) {
        if (auto allowed = m_settings->content_settings().pop_ups_per_host.get(host); allowed.has_value())
            return !*allowed;
    }
    return m_blocks_pop_ups;
}

void Application::set_shows_line_box_borders(bool shows)
{
    m_shows_line_box_borders = shows;
    send_debug_switch_to_every_view("set-line-box-borders"sv, shows);
}

void Application::set_shows_caret_hit_test_debug_overlay(bool shows)
{
    m_shows_caret_hit_test_debug_overlay = shows;
    send_debug_switch_to_every_view("set-caret-hit-test-debug-overlay"sv, shows);
}

void Application::set_shows_compositor_layers(bool shows)
{
    m_shows_compositor_layers = shows;
    ViewImplementation::for_each_view([](ViewImplementation& view) {
        view.update_ui_overlays();
        return IterationDecision::Continue;
    });
}

void Application::dump_cookies() const
{
    m_default_session->cookie_jar->dump_cookies();
}

// The options every page hosting the tab's document runs with.
void Application::apply_view_options(Badge<ViewImplementation>, ViewImplementation& view, WebContentPage& page)
{
    view.set_preferred_color_scheme(m_color_scheme);
    view.set_preferred_contrast(m_contrast);
    view.set_preferred_motion(m_motion);

    apply_content_blocking_policy(page);
    apply_https_only_policy(page);

    page.async_debug_request("set-line-box-borders"sv, m_shows_line_box_borders ? "on"sv : "off"sv);
    page.async_debug_request("set-caret-hit-test-debug-overlay"sv, m_shows_caret_hit_test_debug_overlay ? "on"sv : "off"sv);
    page.async_debug_request("scripting"sv, m_scripting_enabled ? "on"sv : "off"sv);
    page.async_debug_request("block-pop-ups"sv, m_blocks_pop_ups ? "on"sv : "off"sv);
    page.async_debug_request("spoof-user-agent"sv, m_user_agent_string);
    page.async_debug_request("navigator-compatibility-mode"sv, navigator_compatibility_mode_to_string(m_navigator_compatibility_mode));
}

bool Application::sites_can_ask_for_location() const
{
    // NB: Tests and WebDriver sessions get their positions from emulation, so they need no provider.
    auto has_location_source = Core::GeolocationProvider::is_available() || web_content_options().is_test_mode == IsTestMode::Yes
        || browser_options().webdriver_browser_endpoint.has_value() || own_location_from_settings().has_value();
    return settings().permission_policy(Web::Permissions::PermissionName::Geolocation) == PermissionPolicy::Ask && has_location_source;
}

void Application::permissions_changed(Badge<ApplicationPermissionManagerObserver>, PermissionManager const& manager)
{
    // https://w3c.github.io/push-api/#subscription-expiration: a site that may no longer notify loses its push
    // subscriptions, as it could not show what it is sent.
    if (m_push_service && &manager == default_session().permission_manager.ptr()) {
        Vector<URL::URL> revoked;
        for (auto const& subscription : m_push_service->subscriptions()) {
            if (manager.effective_state(Web::Permissions::PermissionName::Notifications, subscription.scope.origin()) != Web::Permissions::EffectiveState::Granted)
                revoked.append(subscription.scope);
        }
        for (auto const& scope : revoked)
            m_push_service->unsubscribe(scope);
    }

    // A revoked site loses what it was using before its pages hear of the change.
    ViewImplementation::for_each_view([&](ViewImplementation& view) {
        if (view.session().permission_manager.ptr() == &manager)
            view.revoke_geolocation_without_permission();
        return IterationDecision::Continue;
    });
    WebContentClient::for_each_client([&](WebContentClient& client) {
        if (client.session().permission_manager.ptr() == &manager) {
            client.update_audio_capture_permission();
            client.for_each_page([](WebContentPage& page) {
                page.stop_video_captures_without_permission();
                return IterationDecision::Continue;
            });
        }
        return IterationDecision::Continue;
    });

    // Each process hears only about the sites it asked about, which are sites it shows.
    WebContentClient::for_each_client([&](WebContentClient& client) {
        if (client.session().permission_manager.ptr() == &manager)
            client.async_set_permission_snapshot(manager.snapshot_for(client.permission_origins()));
        return IterationDecision::Continue;
    });
    WorkerAgentManager::the().update_permission_snapshot(manager);

    schedule_permission_expiry();
}

void Application::schedule_permission_expiry()
{
    Optional<UnixDateTime> deadline;
    auto consider = [&](PermissionManager const& manager) {
        if (auto next = manager.next_deadline(); next.has_value() && (!deadline.has_value() || *next < *deadline))
            deadline = next;
    };
    consider(*m_default_session->permission_manager);
    if (auto private_session = m_private_session.strong_ref())
        consider(*private_session->permission_manager);

    if (!deadline.has_value()) {
        if (m_permission_expiry_timer)
            m_permission_expiry_timer->stop();
        return;
    }

    auto delay = max(*deadline - UnixDateTime::now(), AK::Duration::zero());
    if (!m_permission_expiry_timer) {
        m_permission_expiry_timer = Core::Timer::create_single_shot(AK::Duration::zero(), [this] {
            m_default_session->permission_manager->run_expiry();
            if (auto private_session = m_private_session.strong_ref())
                private_session->permission_manager->run_expiry();
            schedule_permission_expiry();
        });
    }
    // NB: The timer's resolution is a millisecond, so wait one more to land at or after the deadline.
    m_permission_expiry_timer->restart(delay + AK::Duration::from_milliseconds(1));
}

void Application::permission_settings_changed(Badge<ApplicationSettingsObserver>)
{
    update_permission_defaults();
}

void Application::update_os_location_authorization()
{
    auto denied = m_geolocation_provider && m_geolocation_provider->authorization() == Core::GeolocationAuthorization::Denied;
    m_default_session->permission_manager->set_os_denies_geolocation(denied);
}

void Application::location_source_changed()
{
    update_permission_defaults();
    ViewImplementation::for_each_view([](ViewImplementation& view) {
        view.location_source_changed();
        return IterationDecision::Continue;
    });
}

void Application::own_location_changed()
{
    if (m_geolocation_provider)
        m_geolocation_provider->set_own_location(own_location_from_settings());
    location_source_changed();
}

Core::GeolocationAuthorization Application::geolocation_authorization()
{
    if (!sites_can_ask_for_location())
        return Core::GeolocationAuthorization::Unknown;
    auto provider = ensure_geolocation_provider();
    if (provider.is_error())
        return Core::GeolocationAuthorization::Unknown;
    return provider.value()->authorization();
}

void Application::update_permission_defaults()
{
    // A private session reads its defaults from the ordinary one.
    for (auto name : Web::Permissions::PERMISSION_NAMES) {
        auto state = [&]() {
            switch (settings().permission_policy(name)) {
            case PermissionPolicy::Ask:
                return name == Web::Permissions::PermissionName::Geolocation && !sites_can_ask_for_location()
                    ? Web::Permissions::EffectiveState::Denied
                    : Web::Permissions::EffectiveState::Prompt;
            case PermissionPolicy::Block:
                return Web::Permissions::EffectiveState::Denied;
            }
            VERIFY_NOT_REACHED();
        }();

        m_default_session->permission_manager->set_global_default(name, state);
    }
}

void Application::languages_changed(Badge<ApplicationSettingsObserver>)
{
    WorkerAgentManager::the().update_preferred_languages(m_settings->languages());
}

String Application::user_agent_string() const
{
    return m_user_agent_string;
}

Web::NavigatorCompatibilityMode Application::navigator_compatibility_mode() const
{
    return m_navigator_compatibility_mode;
}

static Web::CSS::PreferredColorScheme preferred_color_scheme_for(ThemePreference preference)
{
    switch (preference) {
    case ThemePreference::System:
        return Web::CSS::PreferredColorScheme::Auto;
    case ThemePreference::Light:
        return Web::CSS::PreferredColorScheme::Light;
    case ThemePreference::Dark:
        return Web::CSS::PreferredColorScheme::Dark;
    }
    VERIFY_NOT_REACHED();
}

Web::CSS::PreferredColorScheme Application::interface_color_scheme() const
{
    return preferred_color_scheme_for(m_settings->appearance().interface_theme);
}

void Application::update_website_color_scheme()
{
    auto color_scheme = preferred_color_scheme_for(m_settings->appearance().website_color_scheme);
    if (color_scheme == m_color_scheme)
        return;
    m_color_scheme = color_scheme;

    ViewImplementation::for_each_view([&](ViewImplementation& view) {
        view.set_preferred_color_scheme(m_color_scheme);
        return IterationDecision::Continue;
    });
}

void Application::appearance_changed(Badge<ApplicationSettingsObserver>)
{
    update_website_color_scheme();
}

void Application::apply_permanently_trusted_certificates()
{
    if (!m_request_server_manager || !m_default_session)
        return;

    // NB: A certificate the user no longer trusts for good stays trusted until the browser quits, like one trusted
    //     from its warning.
    for (auto const& [site, fingerprint] : settings().content_settings().trusted_certificates) {
        auto separator = site.bytes_as_string_view().find_last(':');
        if (!separator.has_value())
            continue;
        auto port = site.bytes_as_string_view().substring_view(*separator + 1).to_number<u16>();
        if (!port.has_value())
            continue;
        // NB: The entry stays in the settings, but a public site is never trusted by hand any more, and the banking
        //     window trusts no certificate by hand at all.
        if (is_banking_profile() || !is_local_or_development_host(site.bytes_as_string_view().substring_view(0, *separator)))
            continue;
        m_request_server_manager->trust_certificate(*m_default_session, {
                                                                            .host = site.bytes_as_string_view().substring_view(0, *separator),
                                                                            .port = *port,
                                                                            .fingerprint = fingerprint.to_byte_string(),
                                                                        });
    }
}

void Application::tab_settings_changed(Badge<ApplicationSettingsObserver>)
{
    update_tabs_display();
}

void Application::extensions_changed()
{
    if (m_extension_host)
        m_extension_host->extensions_did_change();
    if (m_extension_net_request && !is_banking_profile())
        m_extension_net_request->extensions_did_change();
    if (m_settings)
        m_settings->notify_extensions_changed();
    auto active = m_extension_store->has_enabled_content_scripts();
    WebContentClient::for_each_client([&](WebContentClient& client) {
        if (client.is_private() == IsPrivate::No)
            client.async_set_extension_content_scripts_active(active);
        return IterationDecision::Continue;
    });
}

// NB: Private windows and the banking window run no extensions, so their processes get no rules.
void Application::send_extension_net_request_rules(WebContentClient& client) const
{
    if (!m_extension_net_request || client.is_private() == IsPrivate::Yes || is_banking_profile())
        return;
    auto const& rules = m_extension_net_request->rules();
    if (!rules.is_valid() && !client.has_extension_net_request_rules())
        return;
    client.set_has_extension_net_request_rules(rules.is_valid());
    client.async_set_extension_net_request_rules(rules, m_extension_net_request->wants_matches());
}

void Application::extension_net_request_rules_changed()
{
    WebContentClient::for_each_client([&](WebContentClient& client) {
        send_extension_net_request_rules(client);
        return IterationDecision::Continue;
    });
}

bool Application::deliver_push_message(URL::URL const& scope, Optional<ByteBuffer> data)
{
    // https://w3c.github.io/push-api/#receiving-a-push-message
    // NB: The worker runs in the process of a client of it, so the message goes to a page that shows a document of the
    //     scope's origin, which runs the worker if it does not run yet. A private page has no registrations.
    auto origin = scope.origin();
    bool delivered = false;
    WebContentClient::for_each_client([&](WebContentClient& client) {
        client.for_each_page([&](WebContentPage& page) {
            if (page.view().is_private() == IsPrivate::Yes)
                return IterationDecision::Continue;
            Optional<Web::HTML::CrossProcessId> document_id;
            page.for_each_navigable_with_a_hosted_active_document([&](CanonicalNavigable const& navigable) {
                auto const& document = navigable.active_document();
                if (!document.origin().is_same_origin(origin))
                    return IterationDecision::Continue;
                document_id = document.id();
                return IterationDecision::Break;
            });
            if (!document_id.has_value())
                return IterationDecision::Continue;
            page.async_deliver_push_message(*document_id, {}, scope, move(data));
            delivered = true;
            return IterationDecision::Break;
        });
        return delivered ? IterationDecision::Break : IterationDecision::Continue;
    });
    return delivered;
}

ErrorOr<NonnullRefPtr<WebContentPage>> Application::open_page_for_push_host(URL::Origin const& origin)
{
    // NB: The page has a process of its own, which shows nothing but the empty document of the origin.
    auto entry = Web::HTML::create_initial_session_history_entry_descriptor(allocate_ui_process_cross_process_id(), {}, {});
    entry.document_state.origin = origin;
    auto client = TRY(create_web_content_client(default_session(), allocate_page_id(), {}, entry.document_state.id, {}, entry, Web::HTML::VisibilityState::Hidden));
    CanonicalBrowsingContext::set_origin_given_by_the_browser({}, origin);
    ScopeGuard forget = [] { CanonicalBrowsingContext::set_origin_given_by_the_browser({}, {}); };
    return client->open_initial_page_for_new_top_level_traversable();
}

bool Application::is_push_host_page(WebContentPage const& page) const
{
    for (auto const& [origin, host] : m_push_hosts) {
        if (host.view && &host.view->page() == &page)
            return true;
    }
    return false;
}

// How long a hidden host stays after the last push message, for the worker to finish and for further messages.
static constexpr auto push_host_lifetime = AK::Duration::from_seconds(30);

void Application::deliver_push_message_through_host(URL::URL const& scope, Optional<ByteBuffer> data)
{
    auto origin = scope.origin();
    // NB: Only a secure context has service workers; a local host is one without TLS.
    auto is_local = scope.serialized_host() == "localhost"sv || scope.serialized_host() == "127.0.0.1"sv;
    if (origin.is_opaque() || !(scope.scheme() == "https"sv || (scope.scheme() == "http"sv && is_local)))
        return;
    auto key = origin.serialize();
    auto host = m_push_hosts.get(key);
    if (!host.has_value()) {
        if (!m_push_host_theme.has_value()) {
            auto theme_path = LexicalPath::join(WebView::s_ladybird_resource_root, "themes"sv, "Default.ini"sv);
            auto theme = Gfx::load_system_theme(theme_path.string());
            if (theme.is_error())
                return;
            m_push_host_theme = theme.release_value();
        }
        auto page = open_page_for_push_host(origin);
        if (page.is_error()) {
            warnln("Unable to start the host of a push message: {}", page.error());
            return;
        }
        auto view = HeadlessWebView::create_for_traversable(*m_push_host_theme, page.value()->traversable());
        // NB: The host goes after its timer has fired, as the timer belongs to it; its view closes the page as it goes.
        auto close_timer = Core::Timer::create_single_shot(push_host_lifetime, [key] {
            Core::deferred_invoke([key] { the().m_push_hosts.remove(key); });
        });
        m_push_hosts.set(key, { move(view), move(close_timer) });
        host = m_push_hosts.get(key);
    }
    auto& page = host->view->page();
    auto document_id = page.traversable().active_document().id();
    if (!page.traversable().active_document().origin().is_same_origin(origin))
        return;
    auto const& environment_id = page.traversable().active_document().relevant_global_object().relevant_settings_object().id();
    page.async_deliver_push_message(document_id, environment_id, scope, move(data));
    host->close_timer->restart();
}

void Application::background_networking_settings_changed(Badge<ApplicationSettingsObserver>)
{
#if defined(LADYBIRD_HAS_UPDATE_CHECK)
    if (m_update_checker)
        m_update_checker->settings_changed();
#endif

    if (m_push_service)
        m_push_service->connections_allowed_changed();

    if (!m_settings->automatic_filter_list_updates_allowed()) {
        m_pending_content_blocker_list_updates.remove_all_matching([](auto const& update) { return update.trigger == ContentBlockerListUpdateTrigger::Automatic; });
        if (m_active_content_blocker_list_update.has_value() && m_active_content_blocker_list_update->trigger == ContentBlockerListUpdateTrigger::Automatic)
            stop_current_content_blocker_list_update_and_continue();
        return;
    }

    start_content_blocker_list_update(ContentBlockerListUpdateTrigger::Automatic);
}

bool Application::content_blocking_enabled() const
{
    return m_browser_options.enable_content_blocker == EnableContentBlocker::Yes && m_settings->content_blocker_enabled();
}

// NB: Tests and WebDriver see pages as they are, with their banners.
bool Application::reject_cookie_banners() const
{
    return m_browser_options.enable_content_blocker == EnableContentBlocker::Yes && m_settings->reject_cookie_banners();
}

bool Application::has_content_blocking_rules() const
{
    return m_content_blocker_list_buffer.has_value() && m_content_blocker_list_buffer->size() > 0;
}

void Application::apply_content_blocking_policy(WebContentPage& page)
{
    auto disabled_sites = m_settings->content_blocker_disabled_sites().values();
    page.async_set_content_blocking_policy(content_blocking_enabled(), disabled_sites);
    page.async_set_reject_cookie_banners(reject_cookie_banners());
}

bool Application::https_only_mode_enabled() const
{
    return is_banking_profile() || m_settings->config_variable_as_bool(ConfigVariableID::HttpsOnlyMode);
}

// NB: A temporary profile, as tests and WebDriver use, manages no profiles of the installation.
Optional<ProfileManager> Application::profile_manager() const
{
    if (!m_profile.has_value() || m_profile->is_temporary() || !m_profile_roots.has_value())
        return {};
    return ProfileManager { *m_profile_roots, m_profile->identifier() };
}

bool Application::is_banking_profile() const
{
    return m_banking_profile_for_testing || (m_profile.has_value() && !m_profile->is_temporary() && m_profile->identifier() == BANKING_PROFILE_NAME);
}

void Application::apply_https_only_policy(WebContentPage& page)
{
    page.async_set_https_only_policy(https_only_mode_enabled_for(page.client().is_private()), https_only_exempt_hosts());
}

void Application::add_https_only_exemption(String host)
{
    auto canonical_host = Web::canonical_content_blocking_host(host);
    if (!canonical_host.has_value())
        return;
    if (m_https_only_exempt_hosts.set(canonical_host.release_value()) != HashSetResult::InsertedNewEntry)
        return;

    // NB: Every page learns of it, as the site may next be loaded in any of them.
    auto exempt_hosts = https_only_exempt_hosts();
    WebContentClient::for_each_client([&](WebContentClient& client) {
        auto enabled = https_only_mode_enabled_for(client.is_private());
        client.for_each_page([&](WebContentPage& page) {
            page.async_set_https_only_policy(enabled, exempt_hosts);
            return IterationDecision::Continue;
        });
        return IterationDecision::Continue;
    });
}

void Application::content_blocker_settings_changed(Badge<ApplicationSettingsObserver>)
{
    apply_content_blocker_settings();
}

void Application::apply_content_blocker_settings()
{
    rebuild_content_blocker_list_paths();
    bool rules_changed = false;

    if (auto result = load_content_blocker_lists(); result.is_error())
        warnln("Unable to apply content blocker settings: {}", result.error());
    else
        rules_changed = result.release_value();

    auto enabled = content_blocking_enabled();
    auto disabled_sites = m_settings->content_blocker_disabled_sites().values();
    auto reject_banners = reject_cookie_banners();

    WebContentClient::for_each_client([&](WebContentClient& client) {
        client.for_each_page([&](WebContentPage& page) {
            client.async_set_content_blocking_policy(page.id(), enabled, disabled_sites);
            client.async_set_reject_cookie_banners(page.id(), reject_banners);
            return IterationDecision::Continue;
        });
        if (rules_changed)
            client.async_set_content_blockers(*m_content_blocker_list_buffer);
        return IterationDecision::Continue;
    });
    ViewImplementation::for_each_view([](ViewImplementation& view) {
        view.notify_content_blocking_changed();
        return IterationDecision::Continue;
    });
}

bool Application::content_blocker_list_update_in_progress() const
{
    return m_active_content_blocker_list_update.has_value() || !m_pending_content_blocker_list_updates.is_empty();
}

void Application::update_content_blocker_lists(Badge<SettingsUI>)
{
    start_content_blocker_list_update(ContentBlockerListUpdateTrigger::UserInitiated);
}

void Application::download_content_blocker_list_if_needed(Badge<Application, SettingsUI>, StringView identifier)
{
    if (content_blocker_list_last_updated_at(identifier).has_value())
        return;
    start_content_blocker_list_update(ContentBlockerListUpdateTrigger::UserInitiated, identifier);
}

// The shared actions that depend on the page follow the active view, whichever tab or window made it the active one.
void Application::set_spell_checker(OwnPtr<SpellChecker> spell_checker)
{
    m_spell_checker = move(spell_checker);
}

void Application::set_translator(OwnPtr<Translator> translator)
{
    m_translator = move(translator);
    if (!m_translator)
        return;
    m_translator->on_languages_changed = [] {
        ViewImplementation::for_each_view([](ViewImplementation& view) {
            view.page_translation().did_change_installed_languages();
            return IterationDecision::Continue;
        });
    };
}

CameraProvider& Application::camera_provider()
{
    if (!m_camera_provider) {
        m_camera_provider = create_camera_provider();
        m_camera_provider->on_devices_changed = [] {
            WebContentClient::for_each_client([](WebContentClient& client) {
                client.for_each_page([](WebContentPage& page) {
                    page.camera_devices_changed();
                    return IterationDecision::Continue;
                });
                return IterationDecision::Continue;
            });
        };
    }
    return *m_camera_provider;
}

MicrophoneAuthorizer& Application::microphone_authorizer()
{
    if (!m_microphone_authorizer)
        m_microphone_authorizer = create_microphone_authorizer();
    return *m_microphone_authorizer;
}

DefaultBrowser& Application::default_browser()
{
    if (m_default_browser)
        return *m_default_browser;

    m_default_browser = create_default_browser();
    m_default_browser->on_status_change = [] {
        WebContentClient::for_each_client([](WebContentClient& client) {
            client.for_each_page([](WebContentPage& page) {
                if (auto* settings_ui = as_if<SettingsUI>(page.web_ui().ptr()))
                    settings_ui->default_browser_status_changed({});
                return IterationDecision::Continue;
            });
            return IterationDecision::Continue;
        });
    };
    return *m_default_browser;
}

ErrorOr<NonnullRawPtr<Core::GeolocationProvider>> Application::ensure_geolocation_provider()
{
    if (!m_geolocation_provider) {
        auto own_location = own_location_from_settings();
        if (!own_location.has_value() && !should_use_os_geolocation())
            return Error::from_string_literal("The OS location provider is disabled");
        m_geolocation_provider = make<LocationSource>(move(own_location), [this]() -> ErrorOr<NonnullOwnPtr<Core::GeolocationProvider>> {
            if (!should_use_os_geolocation())
                return Error::from_string_literal("The OS location provider is disabled");
            return Core::GeolocationProvider::create();
        });
        m_geolocation_provider->on_authorization_change = [this] { update_os_location_authorization(); };
        update_os_location_authorization();
    }

    return NonnullRawPtr<Core::GeolocationProvider> { *m_geolocation_provider };
}

static Core::GeolocationError geolocation_provider_unavailable_error(Error const& error)
{
    return { Core::GeolocationError::Type::PositionUnavailable, MUST(String::from_utf8(error.string_literal())) };
}

ErrorOr<Core::GeolocationProvider::RequestId, Core::GeolocationError> Application::request_geolocation_position(Core::GeolocationProvider::SuccessCallback on_success, Core::GeolocationProvider::ErrorCallback on_error)
{
    auto provider = ensure_geolocation_provider();
    if (provider.is_error())
        return geolocation_provider_unavailable_error(provider.error());

    return provider.value()->request_current_position(move(on_success), move(on_error));
}

void Application::cancel_geolocation_position_request(Core::GeolocationProvider::RequestId request_id)
{
    if (!m_geolocation_provider)
        return;

    m_geolocation_provider->cancel_current_position_request(request_id);
}

ErrorOr<Core::GeolocationProvider::WatchId, Core::GeolocationError> Application::start_watching_geolocation_position(Core::GeolocationProvider::SuccessCallback on_success, Core::GeolocationProvider::ErrorCallback on_error)
{
    auto provider = ensure_geolocation_provider();
    if (provider.is_error())
        return geolocation_provider_unavailable_error(provider.error());

    return provider.value()->start_watching_position(move(on_success), move(on_error));
}

void Application::stop_watching_geolocation_position(Core::GeolocationProvider::WatchId watch_id)
{
    if (!m_geolocation_provider)
        return;

    m_geolocation_provider->stop_watching_position(watch_id);
}

ErrorOr<void> Application::toggle_devtools_enabled()
{
    if (m_devtools) {
        m_devtools_client.clear();
        m_devtools.clear();
        on_devtools_disabled();
    } else {
        TRY(launch_devtools_server());
    }

    return {};
}

void Application::refresh_tab_list()
{
    if (!m_devtools)
        return;
    m_devtools->refresh_tab_list();
}

Optional<Core::TimeZoneWatcher&> Application::time_zone_watcher()
{
    if (m_time_zone_watcher != nullptr)
        return *m_time_zone_watcher;
    return {};
}

Vector<DevTools::TabDescription> Application::tab_list() const
{
    Vector<DevTools::TabDescription> tabs;

    ViewImplementation::for_each_view([&](ViewImplementation& view) {
        if (!view.owner_view_id().has_value())
            tabs.empend(view.view_id(), view.title().to_utf8(), view.url().to_string());
        return IterationDecision::Continue;
    });

    return tabs;
}

Vector<DevTools::CSSProperty> Application::css_property_list() const
{
    Vector<DevTools::CSSProperty> property_list;

    for (auto const& entry : Web::CSS::property_list()) {
        DevTools::CSSProperty property;
        property.name = MUST(String::from_utf8(entry.name));
        property.is_inherited = entry.is_inherited;
        property_list.append(move(property));
    }

    return property_list;
}

void Application::reload_tab(DevTools::TabDescription const& description, bool) const
{
    if (auto view = ViewImplementation::find_view_by_id(description.id); view.has_value())
        view->reload();
}

void Application::navigate_tab(DevTools::TabDescription const& description, String const& url) const
{
    auto view = ViewImplementation::find_view_by_id(description.id);
    if (!view.has_value())
        return;

    auto parsed_url = sanitize_url(url, Application::settings().search_engine_settings().engine);
    if (!parsed_url.has_value())
        return;

    view->load_from_browser_ui(*parsed_url);
}

void Application::traverse_the_history_by_delta(DevTools::TabDescription const& description, int delta) const
{
    if (auto view = ViewImplementation::find_view_by_id(description.id); view.has_value())
        view->traverse_the_history_by_delta(delta);
}

Vector<HTTP::Cookie::Cookie> Application::cookies(DevTools::TabDescription const& description) const
{
    auto view = ViewImplementation::find_view_by_id(description.id);
    if (!view.has_value())
        return {};

    return view->session().cookie_jar->get_all_cookies();
}

ErrorOr<void> Application::set_cookie(DevTools::TabDescription const& description, Optional<HTTP::Cookie::Cookie> old_cookie, HTTP::Cookie::Cookie cookie) const
{
    auto view = ViewImplementation::find_view_by_id(description.id);
    if (!view.has_value())
        return Error::from_string_literal("Unable to locate tab");

    auto url = URL::Parser::basic_parse(description.url);
    if (!url.has_value())
        return Error::from_string_literal("Unable to parse tab URL");

    Optional<CookieStorageKey> old_key;
    if (old_cookie.has_value())
        old_key = CookieStorageKey { old_cookie->name, old_cookie->domain, old_cookie->host_only, old_cookie->path, old_cookie->partition_key };

    TRY(view->session().cookie_jar->set_cookie_from_devtools(*url, move(old_key), move(cookie)));
    return {};
}

void Application::delete_cookies(DevTools::TabDescription const& description, Vector<HTTP::Cookie::Cookie> cookies) const
{
    auto view = ViewImplementation::find_view_by_id(description.id);
    if (!view.has_value())
        return;

    for (auto const& cookie : cookies)
        view->session().cookie_jar->delete_cookie({ cookie.name, cookie.domain, cookie.host_only, cookie.path, cookie.partition_key });
}

void Application::listen_for_host_cookie_changes(DevTools::TabDescription const& description, OnHostCookieChange on_host_cookie_change) const
{
    if (auto view = ViewImplementation::find_view_by_id(description.id); view.has_value())
        view->listen_for_host_cookie_changes(move(on_host_cookie_change));
}

void Application::stop_listening_for_host_cookie_changes(DevTools::TabDescription const& description) const
{
    if (auto view = ViewImplementation::find_view_by_id(description.id); view.has_value())
        view->stop_listening_for_host_cookie_changes();
}

static ErrorOr<Optional<String>> storage_set_result_to_error_or_old_value(StorageSetResult result)
{
    if (result.has<StorageOperationError>())
        return Error::from_string_literal("Unable to store more than the storage quota");

    auto old_value = result.get<Optional<Utf16String>>();
    if (!old_value.has_value())
        return Optional<String> {};
    return old_value->to_utf8();
}

void Application::inspect_storage(DevTools::TabDescription const& description, Web::StorageAPI::StorageEndpointType storage_endpoint, OnStorageItemsReceived on_complete) const
{
    static u64 next_request_id = 0;

    auto view = ViewImplementation::find_view_by_id(description.id);
    if (!view.has_value()) {
        on_complete(Error::from_string_literal("Unable to locate tab"));
        return;
    }

    auto request_id = next_request_id++;
    view->on_received_storage_items.set(request_id, move(on_complete));
    view->inspect_storage(storage_endpoint, request_id);
}

// The jar a tab's storage of this kind lives in: session storage belongs to the tab's traversable, local storage to
// its browsing session. Every DevTools edit goes through the jar, like every other write, so the pages mirroring the
// bottle hear of it the same way.
static ErrorOr<StorageJar*> storage_jar_for_devtools(ViewImplementation& view, Web::StorageAPI::StorageEndpointType storage_endpoint)
{
    if (storage_endpoint == Web::StorageAPI::StorageEndpointType::SessionStorage) {
        if (!view.has_traversable())
            return Error::from_string_literal("Unable to locate session storage");
        return &view.traversable().session_storage();
    }
    return view.session().storage_jar.ptr();
}

// The bottle the pages of a DevTools storage host keep their storage in: the host names an origin, and the key is
// that origin's, the way every page names it.
static ErrorOr<String> storage_key_for_devtools_host(String const& host)
{
    auto storage_key = DevTools::storage_key_for_host(host);
    if (!storage_key.has_value())
        return Error::from_string_literal("Storage host is not available");
    return storage_key.release_value();
}

ErrorOr<Optional<String>> Application::set_storage_item(DevTools::TabDescription const& description, Web::StorageAPI::StorageEndpointType storage_endpoint, String const& host, String const& key, String const& value) const
{
    auto view = ViewImplementation::find_view_by_id(description.id);
    if (!view.has_value())
        return Error::from_string_literal("Unable to locate tab");

    auto* storage_jar = TRY(storage_jar_for_devtools(*view, storage_endpoint));
    auto storage_key = TRY(storage_key_for_devtools_host(host));
    return TRY(storage_set_result_to_error_or_old_value(storage_jar->set_item(storage_endpoint, storage_key, Utf16String::from_utf8(key), Utf16String::from_utf8(value))));
}

ErrorOr<Optional<String>> Application::remove_storage_item(DevTools::TabDescription const& description, Web::StorageAPI::StorageEndpointType storage_endpoint, String const& host, String const& key) const
{
    auto view = ViewImplementation::find_view_by_id(description.id);
    if (!view.has_value())
        return Error::from_string_literal("Unable to locate tab");

    auto* storage_jar = TRY(storage_jar_for_devtools(*view, storage_endpoint));
    auto storage_key = TRY(storage_key_for_devtools_host(host));
    auto key_utf16 = Utf16String::from_utf8(key);
    auto old_value = storage_jar->get_item(storage_endpoint, storage_key, key_utf16);
    if (!old_value.has_value())
        return Optional<String> {};

    storage_jar->remove_item(storage_endpoint, storage_key, key_utf16);
    return old_value->to_utf8();
}

ErrorOr<void> Application::clear_storage(DevTools::TabDescription const& description, Web::StorageAPI::StorageEndpointType storage_endpoint, String const& host) const
{
    auto view = ViewImplementation::find_view_by_id(description.id);
    if (!view.has_value())
        return Error::from_string_literal("Unable to locate tab");

    auto* storage_jar = TRY(storage_jar_for_devtools(*view, storage_endpoint));
    auto storage_key = TRY(storage_key_for_devtools_host(host));
    storage_jar->clear_storage_key(storage_endpoint, storage_key);
    return {};
}

u64 Application::add_storage_change_listener(DevTools::TabDescription const& description, OnStorageChange on_storage_change) const
{
    if (auto view = ViewImplementation::find_view_by_id(description.id); view.has_value())
        return view->add_storage_change_listener(move(on_storage_change));
    return 0;
}

void Application::remove_storage_change_listener(DevTools::TabDescription const& description, u64 listener_id) const
{
    if (auto view = ViewImplementation::find_view_by_id(description.id); view.has_value())
        view->remove_storage_change_listener(listener_id);
}

void Application::inspect_indexed_database_storage(DevTools::TabDescription const& description, OnIndexedDBInspectionComplete on_complete) const
{
    auto view = ViewImplementation::find_view_by_id(description.id);
    if (!view.has_value()) {
        on_complete(Error::from_string_literal("Unable to locate tab"));
        return;
    }

    view->inspect_indexed_database_storage(move(on_complete));
}

void Application::inspect_indexed_database_objects(DevTools::TabDescription const& description, String const& host, Optional<JsonArray> names, JsonObject options, OnIndexedDBInspectionComplete on_complete) const
{
    auto view = ViewImplementation::find_view_by_id(description.id);
    if (!view.has_value()) {
        on_complete(Error::from_string_literal("Unable to locate tab"));
        return;
    }

    view->inspect_indexed_database_objects(host, move(names), move(options), move(on_complete));
}

void Application::delete_indexed_database(DevTools::TabDescription const& description, String const& host, String const& name, OnIndexedDBInspectionComplete on_complete) const
{
    auto view = ViewImplementation::find_view_by_id(description.id);
    if (!view.has_value()) {
        on_complete(Error::from_string_literal("Unable to locate tab"));
        return;
    }

    view->delete_indexed_database(host, name, move(on_complete));
}

void Application::clear_indexed_database_object_store(DevTools::TabDescription const& description, String const& host, String const& name, OnIndexedDBInspectionComplete on_complete) const
{
    auto view = ViewImplementation::find_view_by_id(description.id);
    if (!view.has_value()) {
        on_complete(Error::from_string_literal("Unable to locate tab"));
        return;
    }

    view->clear_indexed_database_object_store(host, name, move(on_complete));
}

void Application::delete_indexed_database_record(DevTools::TabDescription const& description, String const& host, String const& name, OnIndexedDBInspectionComplete on_complete) const
{
    auto view = ViewImplementation::find_view_by_id(description.id);
    if (!view.has_value()) {
        on_complete(Error::from_string_literal("Unable to locate tab"));
        return;
    }

    view->delete_indexed_database_record(host, name, move(on_complete));
}

u64 Application::add_indexed_database_change_listener(DevTools::TabDescription const& description, OnIndexedDatabaseChange on_indexed_database_change) const
{
    if (auto view = ViewImplementation::find_view_by_id(description.id); view.has_value())
        return view->add_indexed_database_change_listener(move(on_indexed_database_change));
    return 0;
}

void Application::remove_indexed_database_change_listener(DevTools::TabDescription const& description, u64 listener_id) const
{
    if (auto view = ViewImplementation::find_view_by_id(description.id); view.has_value())
        view->remove_indexed_database_change_listener(listener_id);
}

void Application::inspect_tab(DevTools::TabDescription const& description, OnTabInspectionComplete on_complete) const
{
    auto view = ViewImplementation::find_view_by_id(description.id);
    if (!view.has_value()) {
        on_complete(Error::from_string_literal("Unable to locate tab"));
        return;
    }

    view->on_received_dom_tree = [&view = *view, on_complete = move(on_complete)](JsonObject dom_tree) {
        view.on_received_dom_tree = nullptr;
        on_complete(move(dom_tree));
    };

    view->inspect_dom_tree();
}

void Application::inspect_accessibility_tree(DevTools::TabDescription const& description, OnAccessibilityTreeInspectionComplete on_complete) const
{
    auto view = ViewImplementation::find_view_by_id(description.id);
    if (!view.has_value()) {
        on_complete(Error::from_string_literal("Unable to locate tab"));
        return;
    }

    view->on_received_accessibility_tree = [&view = *view, on_complete = move(on_complete)](JsonObject accessibility_tree) {
        view.on_received_accessibility_tree = nullptr;
        on_complete(move(accessibility_tree));
    };

    view->inspect_accessibility_tree();
}

void Application::listen_for_dom_properties(DevTools::TabDescription const& description, OnDOMNodePropertiesReceived on_dom_node_properties_received) const
{
    auto view = ViewImplementation::find_view_by_id(description.id);
    if (!view.has_value())
        return;

    view->on_received_dom_node_properties = move(on_dom_node_properties_received);
}

void Application::stop_listening_for_dom_properties(DevTools::TabDescription const& description) const
{
    auto view = ViewImplementation::find_view_by_id(description.id);
    if (!view.has_value())
        return;

    view->on_received_dom_node_properties = nullptr;
}

void Application::inspect_dom_node(DevTools::TabDescription const& description, DOMNodeProperties::Type property_type, Web::UniqueNodeID node_id, Optional<Web::CSS::PseudoElement> pseudo_element, JsonObject options) const
{
    auto view = ViewImplementation::find_view_by_id(description.id);
    if (!view.has_value())
        return;

    view->inspect_dom_node(node_id, property_type, pseudo_element, JsonValue { move(options) });
}

void Application::inspect_grid_layouts(DevTools::TabDescription const& description, Web::UniqueNodeID root_node_id, OnGridLayoutsReceived on_grid_layouts_received) const
{
    auto view = ViewImplementation::find_view_by_id(description.id);
    if (!view.has_value()) {
        on_grid_layouts_received({});
        return;
    }

    view->on_received_grid_layouts = [&view = *view, on_grid_layouts_received = move(on_grid_layouts_received)](JsonArray grid_layouts) {
        view.on_received_grid_layouts = nullptr;
        on_grid_layouts_received(move(grid_layouts));
    };

    view->inspect_grid_layouts(root_node_id);
}

void Application::inspect_current_grid(DevTools::TabDescription const& description, Web::UniqueNodeID node_id, OnCurrentGridReceived on_current_grid_received) const
{
    auto view = ViewImplementation::find_view_by_id(description.id);
    if (!view.has_value()) {
        on_current_grid_received({});
        return;
    }

    view->on_received_current_grid = [&view = *view, on_current_grid_received = move(on_current_grid_received)](Optional<JsonObject> grid_layout) {
        view.on_received_current_grid = nullptr;
        on_current_grid_received(move(grid_layout));
    };

    view->inspect_current_grid(node_id);
}

void Application::inspect_current_flexbox(DevTools::TabDescription const& description, Web::UniqueNodeID node_id, bool only_look_at_parents, OnCurrentFlexboxReceived on_current_flexbox_received) const
{
    auto view = ViewImplementation::find_view_by_id(description.id);
    if (!view.has_value()) {
        on_current_flexbox_received({});
        return;
    }

    view->on_received_current_flexbox = [&view = *view, on_current_flexbox_received = move(on_current_flexbox_received)](Optional<JsonObject> flexbox_layout) {
        view.on_received_current_flexbox = nullptr;
        on_current_flexbox_received(move(flexbox_layout));
    };

    view->inspect_current_flexbox(node_id, only_look_at_parents);
}

void Application::clear_inspected_dom_node(DevTools::TabDescription const& description) const
{
    if (auto view = ViewImplementation::find_view_by_id(description.id); view.has_value())
        view->clear_inspected_dom_node();
}

void Application::start_node_picker(DevTools::TabDescription const& description, OnNodePickerEvent on_node_picker_event) const
{
    if (auto view = ViewImplementation::find_view_by_id(description.id); view.has_value())
        view->start_node_picker(move(on_node_picker_event));
}

void Application::stop_node_picker(DevTools::TabDescription const& description) const
{
    if (auto view = ViewImplementation::find_view_by_id(description.id); view.has_value())
        view->stop_node_picker();
}

void Application::clear_node_picker(DevTools::TabDescription const& description) const
{
    if (auto view = ViewImplementation::find_view_by_id(description.id); view.has_value())
        view->clear_node_picker();
}

void Application::highlight_dom_node(DevTools::TabDescription const& description, Web::UniqueNodeID node_id, Optional<Web::CSS::PseudoElement> pseudo_element) const
{
    if (auto view = ViewImplementation::find_view_by_id(description.id); view.has_value())
        view->highlight_dom_node(node_id, pseudo_element);
}

void Application::clear_highlighted_dom_node(DevTools::TabDescription const& description) const
{
    if (auto view = ViewImplementation::find_view_by_id(description.id); view.has_value())
        view->clear_highlighted_dom_node();
}

void Application::highlight_flexbox(DevTools::TabDescription const& description, Web::UniqueNodeID node_id, JsonValue options) const
{
    if (auto view = ViewImplementation::find_view_by_id(description.id); view.has_value())
        view->highlight_flexbox(node_id, move(options));
}

void Application::clear_flexbox_highlight(DevTools::TabDescription const& description, Web::UniqueNodeID node_id) const
{
    if (auto view = ViewImplementation::find_view_by_id(description.id); view.has_value())
        view->clear_flexbox_highlight(node_id);
}

void Application::highlight_grid(DevTools::TabDescription const& description, Web::UniqueNodeID node_id, JsonValue options) const
{
    if (auto view = ViewImplementation::find_view_by_id(description.id); view.has_value())
        view->highlight_grid(node_id, move(options));
}

void Application::clear_grid_highlight(DevTools::TabDescription const& description, Web::UniqueNodeID node_id) const
{
    if (auto view = ViewImplementation::find_view_by_id(description.id); view.has_value())
        view->clear_grid_highlight(node_id);
}

void Application::listen_for_dom_mutations(DevTools::TabDescription const& description, OnDOMMutationReceived on_dom_mutation_received) const
{
    auto view = ViewImplementation::find_view_by_id(description.id);
    if (!view.has_value())
        return;

    view->on_dom_mutation_received = move(on_dom_mutation_received);
    view->set_listen_for_dom_mutations(true);
}

void Application::stop_listening_for_dom_mutations(DevTools::TabDescription const& description) const
{
    auto view = ViewImplementation::find_view_by_id(description.id);
    if (!view.has_value())
        return;

    view->on_dom_mutation_received = nullptr;
    view->set_listen_for_dom_mutations(false);
}

template<typename Edit>
static void edit_dom_node(DevTools::TabDescription const& description, Application::OnDOMNodeEditComplete on_complete, Edit&& edit)
{
    auto view = ViewImplementation::find_view_by_id(description.id);
    if (!view.has_value()) {
        on_complete(Error::from_string_literal("Unable to locate tab"));
        return;
    }

    view->on_finished_editing_dom_node = [&view = *view, on_complete = move(on_complete)](auto node_id) {
        view.on_finished_editing_dom_node = nullptr;

        if (node_id.has_value())
            on_complete(*node_id);
        else
            on_complete(Error::from_string_literal("Unable to find DOM node to edit"));
    };

    edit(*view);
}

void Application::get_dom_node_inner_html(DevTools::TabDescription const& description, Web::UniqueNodeID node_id, OnDOMNodeHTMLReceived on_complete) const
{
    auto view = ViewImplementation::find_view_by_id(description.id);
    if (!view.has_value()) {
        on_complete(Error::from_string_literal("Unable to locate tab"));
        return;
    }

    view->on_received_dom_node_html = [&view = *view, on_complete = move(on_complete)](auto html) {
        view.on_received_dom_node_html = nullptr;
        on_complete(html);
    };

    view->get_dom_node_inner_html(node_id);
}

void Application::get_dom_node_outer_html(DevTools::TabDescription const& description, Web::UniqueNodeID node_id, OnDOMNodeHTMLReceived on_complete) const
{
    auto view = ViewImplementation::find_view_by_id(description.id);
    if (!view.has_value()) {
        on_complete(Error::from_string_literal("Unable to locate tab"));
        return;
    }

    view->on_received_dom_node_html = [&view = *view, on_complete = move(on_complete)](auto html) {
        view.on_received_dom_node_html = nullptr;
        on_complete(html);
    };

    view->get_dom_node_outer_html(node_id);
}

void Application::set_dom_node_outer_html(DevTools::TabDescription const& description, Web::UniqueNodeID node_id, String const& value, OnDOMNodeEditComplete on_complete) const
{
    edit_dom_node(description, move(on_complete), [&](auto& view) {
        view.set_dom_node_outer_html(node_id, value);
    });
}

void Application::set_dom_node_text(DevTools::TabDescription const& description, Web::UniqueNodeID node_id, String const& value, OnDOMNodeEditComplete on_complete) const
{
    edit_dom_node(description, move(on_complete), [&](auto& view) {
        view.set_dom_node_text(node_id, value);
    });
}

void Application::set_dom_node_tag(DevTools::TabDescription const& description, Web::UniqueNodeID node_id, Utf16FlyString const& value, OnDOMNodeEditComplete on_complete) const
{
    edit_dom_node(description, move(on_complete), [&](auto& view) {
        view.set_dom_node_tag(node_id, value);
    });
}

void Application::add_dom_node_attributes(DevTools::TabDescription const& description, Web::UniqueNodeID node_id, ReadonlySpan<Attribute> replacement_attributes, OnDOMNodeEditComplete on_complete) const
{
    edit_dom_node(description, move(on_complete), [&](auto& view) {
        view.add_dom_node_attributes(node_id, replacement_attributes);
    });
}

void Application::replace_dom_node_attribute(DevTools::TabDescription const& description, Web::UniqueNodeID node_id, Utf16FlyString const& name, ReadonlySpan<Attribute> replacement_attributes, OnDOMNodeEditComplete on_complete) const
{
    edit_dom_node(description, move(on_complete), [&](auto& view) {
        view.replace_dom_node_attribute(node_id, name, replacement_attributes);
    });
}

void Application::create_child_element(DevTools::TabDescription const& description, Web::UniqueNodeID node_id, OnDOMNodeEditComplete on_complete) const
{
    edit_dom_node(description, move(on_complete), [&](auto& view) {
        view.create_child_element(node_id);
    });
}

void Application::insert_dom_node_before(DevTools::TabDescription const& description, Web::UniqueNodeID node_id, Web::UniqueNodeID parent_node_id, Optional<Web::UniqueNodeID> sibling_node_id, OnDOMNodeEditComplete on_complete) const
{
    edit_dom_node(description, move(on_complete), [&](auto& view) {
        view.insert_dom_node_before(node_id, parent_node_id, sibling_node_id);
    });
}

void Application::clone_dom_node(DevTools::TabDescription const& description, Web::UniqueNodeID node_id, OnDOMNodeEditComplete on_complete) const
{
    edit_dom_node(description, move(on_complete), [&](auto& view) {
        view.clone_dom_node(node_id);
    });
}

void Application::remove_dom_node(DevTools::TabDescription const& description, Web::UniqueNodeID node_id, OnDOMNodeEditComplete on_complete) const
{
    edit_dom_node(description, move(on_complete), [&](auto& view) {
        view.remove_dom_node(node_id);
    });
}

void Application::retrieve_style_sheets(DevTools::TabDescription const& description, OnStyleSheetsReceived on_complete) const
{
    auto view = ViewImplementation::find_view_by_id(description.id);
    if (!view.has_value()) {
        on_complete(Error::from_string_literal("Unable to locate tab"));
        return;
    }

    view->on_received_style_sheet_list = [&view = *view, on_complete = move(on_complete)](Vector<Web::CSS::StyleSheetIdentifier> style_sheets) {
        view.on_received_style_sheet_list = nullptr;
        on_complete(move(style_sheets));
    };

    view->list_style_sheets();
}

void Application::retrieve_style_sheet_source(DevTools::TabDescription const& description, Web::CSS::StyleSheetIdentifier const& style_sheet) const
{
    auto view = ViewImplementation::find_view_by_id(description.id);
    if (!view.has_value())
        return;

    view->request_style_sheet_source(style_sheet);
}

void Application::listen_for_style_sheet_sources(DevTools::TabDescription const& description, OnStyleSheetSourceReceived on_style_sheet_source_received) const
{
    auto view = ViewImplementation::find_view_by_id(description.id);
    if (!view.has_value())
        return;

    view->on_received_style_sheet_source = [&view = *view, on_style_sheet_source_received = move(on_style_sheet_source_received)](auto const& style_sheet, auto const&, auto const& source) {
        on_style_sheet_source_received(style_sheet, source);
    };
}

void Application::stop_listening_for_style_sheet_sources(DevTools::TabDescription const& description) const
{
    auto view = ViewImplementation::find_view_by_id(description.id);
    if (!view.has_value())
        return;

    view->on_received_style_sheet_source = nullptr;
}

void Application::retrieve_sources(DevTools::TabDescription const& description, OnSourcesReceived on_complete) const
{
    auto view = ViewImplementation::find_view_by_id(description.id);
    if (!view.has_value()) {
        on_complete(Error::from_string_literal("Unable to locate tab"));
        return;
    }

    view->retrieve_devtools_sources(move(on_complete));
}

void Application::retrieve_source(DevTools::TabDescription const& description, Web::HTML::ScriptRegistryIdentifier source_id, OnSourceReceived on_complete) const
{
    auto view = ViewImplementation::find_view_by_id(description.id);
    if (!view.has_value()) {
        on_complete(Error::from_string_literal("Unable to locate tab"));
        return;
    }

    view->on_received_devtools_source.set(source_id, [on_complete = move(on_complete)](Optional<Web::HTML::ScriptRegistryContent> source) {
        if (!source.has_value()) {
            on_complete(Error::from_string_literal("Unable to locate source"));
            return;
        }

        on_complete(source.release_value());
    });

    view->request_devtools_source(source_id);
}

void Application::listen_for_sources(DevTools::TabDescription const& description, OnSourceAvailable on_source_available) const
{
    auto view = ViewImplementation::find_view_by_id(description.id);
    if (!view.has_value())
        return;

    view->on_devtools_source_available = [on_source_available = move(on_source_available)](Web::HTML::ScriptRegistryDescription source) {
        on_source_available(move(source));
    };
}

void Application::stop_listening_for_sources(DevTools::TabDescription const& description) const
{
    auto view = ViewImplementation::find_view_by_id(description.id);
    if (!view.has_value())
        return;

    view->on_devtools_source_available = nullptr;
}

void Application::attach_debugger(DevTools::TabDescription const& description, OnDebuggerPaused on_paused, OnDebuggerResumed on_resumed) const
{
    auto view = ViewImplementation::find_view_by_id(description.id);
    if (!view.has_value())
        return;
    view->attach_debugger(move(on_paused), move(on_resumed));
}

void Application::configure_debugger(DevTools::TabDescription const& description, DebuggerConfiguration configuration) const
{
    auto view = ViewImplementation::find_view_by_id(description.id);
    if (!view.has_value())
        return;
    view->configure_debugger(configuration);
}

void Application::detach_debugger(DevTools::TabDescription const& description) const
{
    auto view = ViewImplementation::find_view_by_id(description.id);
    if (!view.has_value())
        return;
    view->detach_debugger();
}

void Application::interrupt_debugger(DevTools::TabDescription const& description) const
{
    auto view = ViewImplementation::find_view_by_id(description.id);
    if (!view.has_value())
        return;
    view->interrupt_debugger();
}

void Application::resume_debugger(DevTools::TabDescription const& description, DebuggerResumeMode mode) const
{
    auto view = ViewImplementation::find_view_by_id(description.id);
    if (!view.has_value())
        return;
    view->resume_debugger(mode);
}

void Application::update_debugger_blackboxing(DevTools::TabDescription const& description, Utf16String url, Vector<DebuggerBlackboxRange> ranges, DebuggerBlackboxingOperation operation) const
{
    auto view = ViewImplementation::find_view_by_id(description.id);
    if (!view.has_value())
        return;
    view->update_debugger_blackboxing(move(url), move(ranges), operation);
}

void Application::retrieve_debugger_environments(DevTools::TabDescription const& description, u64 frame_id, OnDebuggerEnvironmentsReceived on_complete) const
{
    auto view = ViewImplementation::find_view_by_id(description.id);
    if (!view.has_value()) {
        on_complete(Error::from_string_literal("Unable to locate tab"));
        return;
    }
    view->retrieve_debugger_environments(frame_id, move(on_complete));
}

void Application::evaluate_javascript_in_debugger_frame(DevTools::TabDescription const& description, u64 frame_id, String const& source_text, OnDebuggerEvaluationComplete on_complete) const
{
    auto view = ViewImplementation::find_view_by_id(description.id);
    if (!view.has_value()) {
        on_complete("Unable to locate tab"_string);
        return;
    }
    view->evaluate_javascript_in_debugger_frame(frame_id, source_text, move(on_complete));
}

void Application::retrieve_debugger_object_properties(DevTools::TabDescription const& description, u64 object_id, DebuggerObjectScope scope, OnDebuggerObjectPropertiesReceived on_complete) const
{
    auto view = ViewImplementation::find_view_by_id(description.id);
    if (!view.has_value()) {
        on_complete("Unable to locate tab"_string);
        return;
    }
    view->retrieve_debugger_object_properties(object_id, scope, move(on_complete));
}

void Application::set_debugger_breakpoint(DevTools::TabDescription const& description, DebuggerBreakpointLocation location, DebuggerBreakpointOptions options, OnDebuggerBreakpointOperationComplete on_complete) const
{
    auto view = ViewImplementation::find_view_by_id(description.id);
    if (!view.has_value()) {
        on_complete(Error::from_string_literal("Unable to locate tab"));
        return;
    }
    view->set_debugger_breakpoint(move(location), move(options), move(on_complete));
}

void Application::remove_debugger_breakpoint(DevTools::TabDescription const& description, DebuggerBreakpointLocation location, OnDebuggerBreakpointOperationComplete on_complete) const
{
    auto view = ViewImplementation::find_view_by_id(description.id);
    if (!view.has_value()) {
        on_complete(Error::from_string_literal("Unable to locate tab"));
        return;
    }
    view->remove_debugger_breakpoint(move(location), move(on_complete));
}

void Application::retrieve_debugger_source_positions(DevTools::TabDescription const& description, Web::HTML::ScriptRegistryIdentifier source_id, OnDebuggerSourcePositionsReceived on_complete) const
{
    auto view = ViewImplementation::find_view_by_id(description.id);
    if (!view.has_value()) {
        on_complete(Error::from_string_literal("Unable to locate tab"));
        return;
    }
    view->retrieve_debugger_source_positions(source_id, move(on_complete));
}

void Application::complete_console_input(DevTools::TabDescription const& description, String const& input, OnConsoleInputCompleted on_complete) const
{
    auto view = ViewImplementation::find_view_by_id(description.id);
    if (!view.has_value()) {
        on_complete(DevTools::DevToolsDelegate::ConsoleInputCompletion {});
        return;
    }

    view->complete_js_console_input(input, move(on_complete));
}

void Application::resolve_dom_node_url(DevTools::TabDescription const& description, Optional<Web::UniqueNodeID> node_id, String const& url, OnResolvedURLReceived on_complete) const
{
    auto view = ViewImplementation::find_view_by_id(description.id);
    if (!view.has_value()) {
        on_complete(url);
        return;
    }

    view->resolve_dom_node_url(node_id, url, move(on_complete));
}

void Application::evaluate_javascript(DevTools::TabDescription const& description, String const& script, OnScriptEvaluationComplete on_complete) const
{
    auto view = ViewImplementation::find_view_by_id(description.id);
    if (!view.has_value()) {
        on_complete(Error::from_string_literal("Unable to locate tab"));
        return;
    }

    view->on_received_js_console_result = [&view = *view, on_complete = move(on_complete)](DebuggerValue result) {
        view.on_received_js_console_result = nullptr;
        on_complete(move(result));
    };

    view->js_console_input(script);
}

void Application::listen_for_console_messages(DevTools::TabDescription const& description, OnConsoleMessage on_console_message) const
{
    auto view = ViewImplementation::find_view_by_id(description.id);
    if (!view.has_value())
        return;

    view->on_console_message = move(on_console_message);
}

void Application::stop_listening_for_console_messages(DevTools::TabDescription const& description) const
{
    auto view = ViewImplementation::find_view_by_id(description.id);
    if (!view.has_value())
        return;

    view->on_console_message = nullptr;
}

void Application::start_sending_console_output(DevTools::TabDescription const& description, bool messages, bool errors) const
{
    auto view = ViewImplementation::find_view_by_id(description.id);
    if (!view.has_value())
        return;

    view->start_sending_console_output(messages, errors);
}

void Application::listen_for_network_events(DevTools::TabDescription const& description, OnNetworkRequestStarted on_request_started, OnNetworkResponseHeadersReceived on_response_headers, OnNetworkResponseBodyReceived on_response_body, OnNetworkRequestFinished on_request_finished) const
{
    auto view = ViewImplementation::find_view_by_id(description.id);
    if (!view.has_value())
        return;

    view->on_network_request_started = [on_request_started = move(on_request_started)](u64 request_id, URL::URL const& url, ByteString const& method, Vector<HTTP::Header> const& headers, ByteBuffer request_body, Optional<String> initiator_type, String referrer_policy, bool is_navigation_request, Web::Fetch::Infrastructure::RequestPriority priority) {
        on_request_started({
            .request_id = request_id,
            .url = url.to_string(),
            .method = MUST(String::from_byte_string(method)),
            .start_time = UnixDateTime::now(),
            .request_headers = headers,
            .request_body = move(request_body),
            .initiator_type = move(initiator_type),
            .referrer_policy = move(referrer_policy),
            .is_navigation_request = is_navigation_request,
            .priority = priority,
        });
    };

    view->on_network_response_headers_received = [on_response_headers = move(on_response_headers)](u64 request_id, u32 status_code, Optional<String> const& reason_phrase, Vector<HTTP::Header> const& headers, Requests::CacheState cache_state) {
        on_response_headers({ request_id, status_code, reason_phrase, headers, cache_state });
    };

    view->on_network_response_body_received = [on_response_body = move(on_response_body)](u64 request_id, ByteBuffer data) {
        on_response_body(request_id, move(data));
    };

    view->on_network_request_finished = [on_request_finished = move(on_request_finished)](u64 request_id, u64 body_size, Requests::RequestTimingInfo const& timing_info, Optional<Requests::NetworkError> const& network_error) {
        on_request_finished({ request_id, body_size, timing_info, network_error });
    };
}

void Application::stop_listening_for_network_events(DevTools::TabDescription const& description) const
{
    auto view = ViewImplementation::find_view_by_id(description.id);
    if (!view.has_value())
        return;

    view->on_network_request_started = nullptr;
    view->on_network_response_headers_received = nullptr;
    view->on_network_response_body_received = nullptr;
    view->on_network_request_finished = nullptr;
}

void Application::listen_for_navigation_events(DevTools::TabDescription const& description, OnNavigationStarted on_started, OnNavigationFinished on_finished) const
{
    auto view = ViewImplementation::find_view_by_id(description.id);
    if (!view.has_value())
        return;

    ViewImplementation::NavigationListener listener;
    listener.on_load_start = [on_started = move(on_started)](URL::URL const& url) {
        on_started(url.to_string());
    };
    listener.on_load_finish = [view_id = view->view_id(), on_finished = move(on_finished)](URL::URL const& url) {
        auto view = ViewImplementation::find_view_by_id(view_id);
        if (!view.has_value())
            return;
        on_finished(url.to_string(), view->title().to_well_formed_utf8());
    };

    auto listener_id = view->add_navigation_listener(move(listener));
    m_navigation_listener_ids.set(description.id, listener_id);
}

void Application::stop_listening_for_navigation_events(DevTools::TabDescription const& description) const
{
    auto view = ViewImplementation::find_view_by_id(description.id);
    if (!view.has_value())
        return;

    if (auto listener_id = m_navigation_listener_ids.get(description.id); listener_id.has_value()) {
        view->remove_navigation_listener(listener_id.value());
        m_navigation_listener_ids.remove(description.id);
    }
}

void Application::listen_for_inspect_element_requests(DevTools::TabDescription const& description, OnInspectElementRequest on_inspect_element_request) const
{
    auto view = ViewImplementation::find_view_by_id(description.id);
    if (!view.has_value())
        return;

    view->on_inspect_element_request = move(on_inspect_element_request);
}

void Application::stop_listening_for_inspect_element_requests(DevTools::TabDescription const& description) const
{
    auto view = ViewImplementation::find_view_by_id(description.id);
    if (!view.has_value())
        return;

    view->on_inspect_element_request = nullptr;
}

void Application::did_connect_devtools_client(DevTools::TabDescription const& description) const
{
    auto view = ViewImplementation::find_view_by_id(description.id);
    if (!view.has_value())
        return;

    view->did_connect_devtools_client();
}

void Application::did_disconnect_devtools_client(DevTools::TabDescription const& description) const
{
    auto view = ViewImplementation::find_view_by_id(description.id);
    if (!view.has_value())
        return;

    view->did_disconnect_devtools_client();
}

void Application::did_close_devtools_connection()
{
    m_devtools_client.clear();
}

void Application::request_bookmarks_for_sync(Function<void(Optional<BookmarksForSync>)> callback) const
{
    callback({});
}

ErrorOr<bool> Application::unlock_secrets(StringView master_password)
{
    if (!m_master_password->is_unlocked() && !TRY(m_master_password->unlock(master_password)))
        return false;
    TRY(m_passkey_store->profile_key().unlock(*m_master_password));
    TRY(m_password_store->profile_key().unlock(*m_master_password));
    note_secrets_used();
    return true;
}

void Application::note_blocked_request()
{
    if (is_banking_profile() || m_profile.has_value() == false || m_profile->is_temporary())
        return;
    ++m_unsaved_blocked_requests;
    if (!m_blocked_requests_save_timer) {
        m_blocked_requests_save_timer = Core::Timer::create_single_shot(AK::Duration::from_seconds(30), [this] {
            settings().add_blocked_requests(exchange(m_unsaved_blocked_requests, 0));
        });
    }
    if (!m_blocked_requests_save_timer->is_active())
        m_blocked_requests_save_timer->start();
}

void Application::note_secrets_used()
{
    auto minutes = settings().config_variable_as_integer<u32>(ConfigVariableID::LockSecretsAfterMinutes);
    // The banking window asks for the master password every time: the passwords lock again a moment after each use.
    auto lock_after = is_banking_profile() ? AK::Duration::from_seconds(30) : AK::Duration::from_seconds(static_cast<i64>(minutes) * 60);
    if ((minutes == 0 && !is_banking_profile()) || !m_master_password->is_set()) {
        if (m_secrets_lock_timer)
            m_secrets_lock_timer->stop();
        m_secrets_unlocked_until.clear();
        if (on_secrets_lock_changed)
            on_secrets_lock_changed();
        settings().notify_secrets_lock_changed();
        return;
    }
    if (!m_secrets_lock_timer) {
        m_secrets_lock_timer = Core::Timer::create_single_shot(AK::Duration::zero(), [this] {
            lock_secrets();
        });
    }
    m_secrets_lock_timer->restart(lock_after);
    m_secrets_unlocked_until = UnixDateTime::now() + lock_after;
    if (on_secrets_lock_changed)
        on_secrets_lock_changed();
    settings().notify_secrets_lock_changed();
}

// NB: Without a master password the key comes back from the system's keystore at once, so only a profile with one
//     locks. The sealed keys stay on disk; only what is held in memory goes.
void Application::lock_secrets()
{
    if (!m_master_password->is_set())
        return;
    m_password_store->profile_key().lock();
    m_passkey_store->profile_key().lock();
    m_master_password->lock();
    m_secrets_unlocked_until.clear();
    if (m_secrets_lock_timer)
        m_secrets_lock_timer->stop();
    if (on_secrets_lock_changed)
        on_secrets_lock_changed();
    settings().notify_secrets_lock_changed();
}

static constexpr auto system_unlock_secret_name = "MasterPasswordKey"sv;

// A change of the master password rewrites several files. They are copied aside first, with a list of which existed,
// and the copies go once all files are written; a change a crash interrupted goes back at the next start.
static constexpr auto secrets_change_directory = "SecretsChange"sv;
static constexpr Array secrets_files { "MasterPassword.json"sv, "Passwords.key"sv, "Passkeys.key"sv };

// NB: The files are small, so they are copied whole, readable by the user alone.
static ErrorOr<void> copy_secret_file(ByteString const& destination, ByteString const& source)
{
    auto contents = TRY(TRY(Core::File::open(source, Core::File::OpenMode::Read))->read_until_eof());
    auto file = TRY(Core::File::open(destination, Core::File::OpenMode::Write | Core::File::OpenMode::Truncate, 0600));
    TRY(file->write_until_depleted(contents));
    return {};
}

static ErrorOr<void> begin_secrets_change(ByteString const& data_directory)
{
    auto journal = LexicalPath::join(data_directory, secrets_change_directory).string();
    TRY(Core::Directory::create(LexicalPath { journal }, Core::Directory::CreateDirectories::Yes, 0700));
    StringBuilder existing;
    for (auto file : secrets_files) {
        auto path = LexicalPath::join(data_directory, file).string();
        if (!FileSystem::exists(path))
            continue;
        TRY(copy_secret_file(LexicalPath::join(journal, file).string(), path));
        existing.appendff("{}\n", file);
    }
    // NB: The list is written last; without it, the copies are incomplete and nothing goes back.
    auto list = TRY(Core::File::open(LexicalPath::join(journal, "files"sv).string(), Core::File::OpenMode::Write | Core::File::OpenMode::Truncate, 0600));
    TRY(list->write_until_depleted(existing.string_view().bytes()));
    return {};
}

static void finish_secrets_change(ByteString const& data_directory)
{
    (void)FileSystem::remove(LexicalPath::join(data_directory, secrets_change_directory).string(), FileSystem::RecursionMode::Allowed);
}

static void recover_interrupted_secrets_change(ByteString const& data_directory)
{
    auto journal = LexicalPath::join(data_directory, secrets_change_directory).string();
    auto list = Core::File::open(LexicalPath::join(journal, "files"sv).string(), Core::File::OpenMode::Read);
    if (!list.is_error()) {
        auto contents = list.value()->read_until_eof();
        if (!contents.is_error()) {
            auto existing = StringView { contents.value() }.split_view('\n');
            for (auto file : secrets_files) {
                auto path = LexicalPath::join(data_directory, file).string();
                if (existing.contains_slow(file))
                    (void)copy_secret_file(path, LexicalPath::join(journal, file).string());
                else
                    (void)FileSystem::remove(path, FileSystem::RecursionMode::Disallowed);
            }
            warnln("Undid a change of the master password that did not finish");
        }
    }
    finish_secrets_change(data_directory);
}

ErrorOr<void> Application::set_unlock_with_system(bool enabled)
{
    auto profile_name = m_profile.has_value() ? m_profile->paths().data : ByteString {};
    if (!enabled) {
        (void)SystemKeystore::remove_secret(system_unlock_secret_name, profile_name);
        settings().set_unlock_with_system(false);
        return {};
    }
    if (!m_master_password->is_set() || !m_master_password->is_unlocked() || !SystemKeystore::is_available() || !SystemAuthentication::is_available())
        return Error::from_string_literal("Unlocking with the system is not available");
    TRY(SystemKeystore::store_secret(system_unlock_secret_name, profile_name, "Dumango Browser: Schlüssel des Master-Passworts"sv, m_master_password->key()->bytes()));
    settings().set_unlock_with_system(true);
    return {};
}

void Application::unlock_secrets_with_system(Function<void(bool unlocked)> on_done)
{
    // NB: The banking window asks for the master password every time.
    if (!settings().unlock_with_system() || is_banking_profile()) {
        on_done(false);
        return;
    }
    SystemAuthentication::verify_user([this, on_done = move(on_done)](bool confirmed) mutable {
        if (!confirmed) {
            on_done(false);
            return;
        }
        auto profile_name = m_profile.has_value() ? m_profile->paths().data : ByteString {};
        auto key = SystemKeystore::load_secret(system_unlock_secret_name, profile_name);
        if (key.is_error() || !key.value().has_value()) {
            on_done(false);
            return;
        }
        auto unlocked = [&]() -> ErrorOr<bool> {
            if (!TRY(m_master_password->unlock_with_key(key.value()->bytes())))
                return false;
            TRY(m_passkey_store->profile_key().unlock(*m_master_password));
            TRY(m_password_store->profile_key().unlock(*m_master_password));
            note_secrets_used();
            return true;
        }();
        secure_zero(key.value()->data(), key.value()->size());
        on_done(!unlocked.is_error() && unlocked.value());
    });
}

ErrorOr<void> Application::set_master_password(StringView master_password)
{
    if (secrets_are_locked())
        return Error::from_string_literal("The passwords are locked");
    auto data_directory = m_profile.has_value() ? m_profile->paths().data : ByteString {};
    if (!data_directory.is_empty())
        TRY(begin_secrets_change(data_directory));
    TRY(m_master_password->set(master_password));
    TRY(m_passkey_store->profile_key().master_password_changed(*m_master_password));
    TRY(m_password_store->profile_key().master_password_changed(*m_master_password));
    if (!data_directory.is_empty())
        finish_secrets_change(data_directory);
    m_passkey_store->profile_key().finish_master_password_change();
    m_password_store->profile_key().finish_master_password_change();
    // NB: The key in the system keyring belongs to the master password it was made from.
    if (settings().unlock_with_system())
        TRY(set_unlock_with_system(true));
    return {};
}

ErrorOr<void> Application::remove_master_password()
{
    if (secrets_are_locked())
        return Error::from_string_literal("The passwords are locked");
    TRY(set_unlock_with_system(false));
    auto data_directory = m_profile.has_value() ? m_profile->paths().data : ByteString {};
    if (!data_directory.is_empty())
        TRY(begin_secrets_change(data_directory));
    TRY(m_master_password->remove());
    TRY(m_passkey_store->profile_key().master_password_changed(*m_master_password));
    TRY(m_password_store->profile_key().master_password_changed(*m_master_password));
    if (!data_directory.is_empty())
        finish_secrets_change(data_directory);
    return {};
}

}
