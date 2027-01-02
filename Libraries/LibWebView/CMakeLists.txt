set(SOURCES
    AccessibilityTreeManager.cpp
    AddressStore.cpp
    Application.cpp
    ApplyHistoryStep.cpp
    AudioServerActivity.cpp
    AudioServerControlClient.cpp
    Autocomplete.cpp
    AutocompleteMuxer.cpp
    AutocompleteRanker.cpp
    AutocompleteService.cpp
    BergamotTranslator.cpp
    BlobURLStore.cpp
    BrowserFetch.cpp
    BrowserImport.cpp
    BrowsingSession.cpp
    CanonicalBrowsingContext.cpp
    CanonicalBrowsingContextGroup.cpp
    CanonicalDocument.cpp
    CanonicalEnvironmentSettingsObject.cpp
    CanonicalNavigable.cpp
    CanonicalSessionHistoryEntry.cpp
    CanonicalTraversable.cpp
    CanonicalWindow.cpp
    BrowserProcess.cpp
    CompositorClient.cpp
    CompositorPresentationClient.cpp
    CameraProvider.cpp
    CookieJar.cpp
    CookieJarInteractions.cpp
    StorageAccessHeuristics.cpp
    CrashReport.cpp
    CrashReportDiagnostics.cpp
    CrashReportOutbox.cpp
    CrashReportReview.cpp
    CrashReportStore.cpp
    CrashReportSubmission.cpp
    DownloadSegmentation.cpp
    DownloadDirectory.cpp
    DownloadHistoryStore.cpp
    DownloadStore.cpp
    ExternalURLHandler.cpp
    FaviconStore.cpp
    FileDownloader.cpp
    FileDownloaderHistory.cpp
    FileSystemStore.cpp
    FontService.cpp
    FontServiceHost.cpp
    GamepadManager.cpp
    HeadlessWebView.cpp
    HelperProcess.cpp
    SpareVideoDecoderServer.cpp
    HistoryDebug.cpp
    HistoryOperationAuthorization.cpp
    HistoryStore.cpp
    HSTSStore.cpp
    ImageCursorPolicy.cpp
    ImageDecoderControlClient.cpp
    ImageDecoderManager.cpp
    LingeringIndicator.cpp
    LocalFileRoot.cpp
    LocationSource.cpp
    MediaSessionCoordinator.cpp
    NavigationLoader.cpp
    Omnibox.cpp
    OmniboxAnswer.cpp
    QRCode.cpp
    PasswordLeakCheck.cpp
    OmniboxEngagement.cpp
    NotificationAttribution.cpp
    NotificationFreedesktopArguments.cpp
    NotificationManager.cpp
    NotificationManagerExtensions.cpp
    NowPlayingInfo.cpp
    PageBackingStores.cpp
    PageTranslation.cpp
    PictureInPictureManager.cpp
    PictureInPictureWindow.cpp
    PermissionManager.cpp
    PlatformFeatureDecisions.cpp
    Process.cpp
    ProcessManager.cpp
    ProcessSnapshot.cpp
    ShadowStack.cpp
    TabDiscarder.cpp
    TabIndicators.cpp
    TabPerformanceStats.cpp
    TabPerformanceMonitor.cpp
    ProcessMonitor.cpp
    PasskeyStore.cpp
    BankingSites.cpp
    SystemAuthentication.cpp
    BackgroundFetch.cpp
    CertificateTransparency.cpp
    ContentSignature.cpp
    CRLiteRecords.cpp
    CRLiteUpdate.cpp
    NewTabServices.cpp
    SecurityKey.cpp
    ProfileManager.cpp
    ProfileSavingLock.cpp
    PasswordExport.cpp
    PasswordStore.cpp
    Profile.cpp
    ExtensionHost.cpp
    ExtensionNetRequest.cpp
    ExtensionNetRequestCalls.cpp
    ExtensionNetRequestCache.cpp
    ExtensionNotifications.cpp
    ExtensionPermissions.cpp
    Extensions.cpp
    ExtensionCrx.cpp
    ExtensionUpdater.cpp
    ExtensionWebStore.cpp
    ExtensionStoreInstall.cpp
    ProfileKey.cpp
    PushMessagesPrompt.cpp
    PushService.cpp
    ReaderSanitizer.cpp
    ReadingList.cpp
    ReportSubmission.cpp
    RecordingNotificationBackend.cpp
    RequestServerManager.cpp
    RequestServerSiteBindings.cpp
    SafeBrowsing.cpp
    SearchEngine.cpp
    SessionHistory.cpp
    SessionHistoryTraversalQueue.cpp
    FontSettings.cpp
    Settings.cpp
    Sync.cpp
    SyncService.cpp
    SyncTransport.cpp
    SiteCompatibility.cpp
    StorageAreaRegistry.cpp
    StorageJar.cpp
    StorageReader.cpp
    SystemProbeClient.cpp
    TestSpellChecker.cpp
    TestTranslator.cpp
    Translator.cpp
    URL.cpp
    UpdateCheck.cpp
    UpdateDownload.cpp
    UserAgent.cpp
    Utilities.cpp
    VideoDecoderServerControlClient.cpp
    ViewImplementation.cpp
    WebApps.cpp
    WebPush.cpp
    WebCompatReport.cpp
    WebContentClient.cpp
    WebContentPage.cpp
    WebContentTestClient.cpp
    WebDriverBiDi.cpp
    WebDriverBiDiNetwork.cpp
    WebDriverBrowserConnection.cpp
    WebUI.cpp
    WebUI/AboutUI.cpp
    WebUI/ApplicationWebUI.cpp
    WebUI/CertificateUI.cpp
    WebUI/HttpsOnlyUI.cpp
    WebUI/ReaderUI.cpp
    WebUI/SafeBrowsingUI.cpp
    WebUI/CrashReportsUI.cpp
    WebUI/SupportUI.cpp
    WebUI/SettingsUI.cpp
    WebUI/SettingsUIExtensions.cpp
    WebUI/SettingsUIWebStore.cpp
    WebWorkerClient.cpp
    WebLockBroker.cpp
    WebLockIPC.cpp
    WorkerAgentManager.cpp
)

if (APPLE)
    list(APPEND SOURCES
        CrashReportPOSIX.cpp
        MediaSessionPlatformBackendMacOS.mm
        NotificationBackendMacOS.mm
        ProcessReaper.cpp
        QuarantineMacOS.mm
        StringConversionsMacOS.mm
    )
    set_source_files_properties(MediaSessionPlatformBackendMacOS.mm NotificationBackendMacOS.mm QuarantineMacOS.mm StringConversionsMacOS.mm PROPERTIES COMPILE_FLAGS "-fobjc-arc")
elseif (LINUX)
    list(APPEND SOURCES AudioDaemonSocket.cpp CrashReportPOSIX.cpp)
endif()

if (NOT WIN32)
    list(APPEND SOURCES TerminalInputParser.cpp TerminalWebView.cpp)
endif()

if (LINUX OR CMAKE_SYSTEM_NAME STREQUAL "FreeBSD")
    # Web notifications reach the desktop's notification daemon over the session bus.
    pkg_check_modules(DBUS REQUIRED IMPORTED_TARGET dbus-1)
    list(APPEND SOURCES NotificationBackendFreedesktop.cpp)
    # Secrets such as the key of the passkeys are kept with the Secret Service, over the same bus.
    list(APPEND SOURCES SystemKeystoreSecretService.cpp)
elseif (WIN32)
    list(APPEND SOURCES SystemKeystoreWindows.cpp)
else()
    list(APPEND SOURCES SystemKeystoreUnavailable.cpp)
endif()

# The choices made in the Windows installer, for the profiles that start after it.
if (WIN32)
    list(APPEND SOURCES InstallerChoicesWindows.cpp)
else()
    list(APPEND SOURCES InstallerChoicesUnavailable.cpp)
endif()

set(GENERATED_SOURCES ${CURRENT_LIB_GENERATED})

compile_ipc(UIProcessServer.ipc UIProcessServerEndpoint.h)
compile_ipc(UIProcessClient.ipc UIProcessClientEndpoint.h)

set(GENERATED_SOURCES
    ${GENERATED_SOURCES}
    ../../Services/AudioServer/AudioServerControlClientEndpoint.h
    ../../Services/AudioServer/AudioServerControlEndpoint.h
    ../../Services/ImageDecoder/ImageDecoderControlClientEndpoint.h
    ../../Services/ImageDecoder/ImageDecoderControlEndpoint.h
    ../../Services/RequestServer/RequestClientEndpoint.h
    ../../Services/RequestServer/RequestServerEndpoint.h
    ../../Services/VideoDecoderServer/VideoDecoderServerControlClientEndpoint.h
    ../../Services/VideoDecoderServer/VideoDecoderServerControlEndpoint.h
    UIProcessClientEndpoint.h
    UIProcessServerEndpoint.h
)

set(build_information_header "${CMAKE_CURRENT_BINARY_DIR}/BuildInformation.h")
set(build_information_stamp "${CMAKE_CURRENT_BINARY_DIR}/BuildInformation.stamp")
set(build_information_depfile "${CMAKE_CURRENT_BINARY_DIR}/BuildInformation.d")
set(build_information_generator "${LADYBIRD_SOURCE_DIR}/Meta/Generators/generate-build-information.py")

add_custom_command(
    COMMAND
        "${Python3_EXECUTABLE}" "${build_information_generator}"
        "${LADYBIRD_SOURCE_DIR}" "${CMAKE_BINARY_DIR}" "${build_information_header}"
        "${CMAKE_CXX_COMPILER_ID} ${CMAKE_CXX_COMPILER_VERSION}"
        --depfile "${build_information_depfile}"
        --stamp "${build_information_stamp}"
    COMMAND
        ${CMAKE_COMMAND} -E touch "${build_information_stamp}"
    DEPENDS
        "${build_information_generator}"
        "${LADYBIRD_BUILD_HEAD}"
        "${LADYBIRD_BUILD_HEAD_LOG}"
        "${CMAKE_BINARY_DIR}/CMakeCache.txt"
        "${CMAKE_BINARY_DIR}/compile_commands.json"
    DEPFILE "${build_information_depfile}"
    OUTPUT "${build_information_stamp}"
    BYPRODUCTS "${build_information_header}"
    VERBATIM
)
add_custom_target(generate_build_information DEPENDS ${build_information_stamp})

ladybird_lib(LibWebView webview EXPLICIT_SYMBOL_EXPORT)
if (LADYBIRD_ALLOW_SANDBOX_DISABLE)
    target_compile_definitions(LibWebView PRIVATE LADYBIRD_ALLOW_SANDBOX_DISABLE)
endif()
add_dependencies(LibWebView generate_build_information)
if (LADYBIRD_ENABLE_UPDATE_CHECK)
    target_compile_definitions(LibWebView PUBLIC LADYBIRD_HAS_UPDATE_CHECK)
endif()

target_link_libraries(LibWebView PUBLIC LibCompositing LibPlatformFeatures LibSandbox LibWebCommon)
target_link_libraries(LibWebView PRIVATE LibCompress LibCore LibCRLite LibCrypto LibDatabase LibDevTools LibFileSystem LibGfx LibHTTP LibImageDecoderClient LibIPC LibRequests LibMedia LibMediaClient LibUnicode LibURL LibTextCodec LibThreading LibWakeLock)

if (LINUX)
    # The connect broker asks the audio library where the daemon is before connecting a helper to it.
    include(audio)
    if (LADYBIRD_AUDIO_BACKEND STREQUAL "PULSE")
        target_compile_definitions(LibWebView PRIVATE HAVE_PULSEAUDIO=1)
        target_link_libraries(LibWebView PRIVATE PkgConfig::PULSEAUDIO)
    endif()
endif()

if (APPLE)
    target_link_libraries(LibWebView PRIVATE "-framework AppKit" "-framework CoreServices" "-framework Foundation" "-framework MediaPlayer" "-framework UserNotifications")
endif()

if (LINUX OR CMAKE_SYSTEM_NAME STREQUAL "FreeBSD")
    target_link_libraries(LibWebView PRIVATE PkgConfig::DBUS)
endif()

if (WIN32)
    target_link_libraries(LibWebView PRIVATE advapi32 crypt32 webauthn)
endif()

# Third-party
if (HAS_FONTCONFIG)
    target_link_libraries(LibWebView PRIVATE Fontconfig::Fontconfig)
endif()

if (ENABLE_INSTALL_HEADERS)
    foreach(header ${GENERATED_SOURCES})
        get_filename_component(extension ${header} EXT)
        if (NOT "${extension}" STREQUAL ".h")
            continue()
        endif()

        get_filename_component(subdirectory ${header} DIRECTORY)
        string(REGEX REPLACE "^\\.\\./\\.\\./" "" subdirectory "${subdirectory}")

        install(FILES "${CMAKE_CURRENT_BINARY_DIR}/${header}" DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}/${subdirectory}")
    endforeach()
endif()
