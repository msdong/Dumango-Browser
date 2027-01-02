/*
 * Copyright (c) 2022, The SerenityOS developers
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/Platform.h>
#include <AK/Traits.h>
#include <LibWebCommon/Forward.h>
#include <LibWebView/Export.h>

namespace WebView {

class AddressStore;
class Application;
class ApplyHistoryStep;
class AudioServerControlClient;
class Autocomplete;
class LocationSource;
class AutocompleteService;
class BlobURLStore;
class BrowsingSession;
class CanonicalBrowsingContext;
class CanonicalBrowsingContextGroup;
class CanonicalDocument;
class CanonicalDocumentState;
class CanonicalEnvironmentSettingsObject;
class CanonicalWindowEnvironmentSettingsObject;
class CanonicalWorkerEnvironmentSettingsObject;
class CanonicalSessionHistoryEntry;
class CanonicalNavigable;
class CanonicalSimilarOriginWindowAgent;
class CanonicalTraversable;
class CanonicalWindow;
class CompositorClient;
class CompositorPresentationClient;
class CookieJar;
class DefaultBrowser;
class DownloadHistoryStore;
class DownloadStore;
class ExternalURLHandler;
class FaviconStore;
class WebAppStore;
class PushService;
class ExtensionStore;
class ExtensionHost;
class ExtensionNetRequest;
struct InstalledExtension;
class HeadlessWebView;
class FontService;
class FontServiceHost;
class HistoryStore;
class HSTSStore;
class ImageDecoderControlClient;
class ImageDecoderManager;
class CameraProvider;
class MicrophoneAuthorizer;
class NavigationLoader;
class OutOfProcessWebView;
class NotificationBackend;
class NotificationManager;
class PageTranslation;
class PictureInPictureManager;
class RecordingNotificationBackend;
class PictureInPictureWindow;
class ProcessManager;
class RequestServerInstance;
class RequestServerManager;
class RequestServerSiteBindings;
class PermissionManager;
class MasterPassword;
class PasskeyStore;
class PasswordStore;
class ProfileKey;
class ReadingList;
class SyncService;
struct BookmarksForSync;
class SafeBrowsing;
class Settings;
class CertificateUI;
class HttpsOnlyUI;
class SafeBrowsingUI;
class SettingsUI;
class SpellChecker;
class Translator;
class StorageJar;
class FileSystemStore;
class ProfileSavingLock;
class TabDiscarder;
class SystemProbeClient;
class TraversableSessionHistory;
class UpdateChecker;
class VideoDecoderServerControlClient;
class ViewImplementation;
class WebContentClient;
class WebContentTestClient;
class WebDriverBrowserConnection;
class WebWorkerClient;
class WebUI;

struct DownloadRecord;
struct BrowserOptions;
struct ChangingNavigable;
struct CookieStorageKey;
struct HistoryEntry;
struct HistoryOperation;
struct SearchEngine;
struct UpdateCheckResult;
struct WebContentOptions;
class WebContentPage;

enum class IsPrivate : u8;
enum class UpdateCheckTrigger : u8;

}

namespace AK {

template<>
struct Traits<WebView::CookieStorageKey>;

}
