/*
 * Copyright (c) 2025-2026, Tim Flynn <trflynn89@ladybird.org>
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/AnyOf.h>
#include <AK/ByteString.h>
#include <AK/CharacterTypes.h>
#include <AK/JsonArray.h>
#include <AK/JsonObject.h>
#include <AK/JsonValue.h>
#include <AK/NumericLimits.h>
#include <AK/QuickSort.h>
#include <AK/Random.h>
#include <AK/Utf16String.h>
#include <LibCore/GeolocationProvider.h>
#include <LibCore/StandardPaths.h>
#include <LibURL/InternalURLs.h>
#include <LibURL/Parser.h>
#include <LibUnicode/Locale.h>
#include <LibWebCommon/Loader/ContentBlocking.h>
#include <LibWebCommon/Loader/UserAgent.h>
#include <LibUnicode/TimeZone.h>
#include <LibWebView/Application.h>
#include <LibWebView/BankingSites.h>
#include <LibWebView/LocationSource.h>
#include <LibWebView/Settings.h>
#include <LibWebView/Utilities.h>

namespace WebView {

static bool is_valid_time_zone(StringView time_zone)
{
    if (time_zone == "system"sv)
        return true;
    return Unicode::resolve_primary_time_zone(Utf16String::from_utf8(time_zone)).has_value();
}

static constexpr auto FIRST_RUN_COMPLETE_KEY = "firstRunComplete"sv;
static constexpr auto NEW_TAB_PAGE_URL_KEY = "newTabPageURL"sv;
static constexpr auto RESTORE_PREVIOUS_SESSION_KEY = "restorePreviousSession"sv;
static constexpr auto TIME_ZONE_KEY = "timeZone"sv;

static constexpr auto LANGUAGES_KEY = "languages"sv;
static constexpr auto TRANSLATION_PREFERS_HIGHER_QUALITY_KEY = "translationPrefersHigherQuality"sv;

static constexpr auto APPEARANCE_KEY = "appearance"sv;
static constexpr auto FONTS_KEY = "fonts"sv;
static constexpr auto SHOW_MENU_BAR_KEY = "showMenuBar"sv;
static constexpr auto SHOW_HOME_BUTTON_KEY = "showHomeButton"sv;
static constexpr auto HOME_PAGE_KEY = "homePage"sv;
static constexpr auto SHOW_BOOKMARKS_BAR_KEY = "showBookmarksBar"sv;
static constexpr auto INTERFACE_THEME_KEY = "interfaceTheme"sv;
static constexpr auto WEBSITE_COLOR_SCHEME_KEY = "websiteColorScheme"sv;
static constexpr auto COLOR_THEME_KEY = "colorTheme"sv;

static constexpr auto WINDOW_SETTINGS_KEY = "window"sv;
static constexpr auto WINDOW_POSITION_KEY = "position"sv;
static constexpr auto WINDOW_X_KEY = "x"sv;
static constexpr auto WINDOW_Y_KEY = "y"sv;
static constexpr auto WINDOW_SIZE_KEY = "size"sv;
static constexpr auto WINDOW_WIDTH_KEY = "width"sv;
static constexpr auto WINDOW_HEIGHT_KEY = "height"sv;
static constexpr auto WINDOW_MAXIMIZED_KEY = "maximized"sv;

static constexpr auto CONTENT_SETTINGS_KEY = "content"sv;
static constexpr auto DEFAULT_ZOOM_LEVEL_FACTOR_KEY = "defaultZoomLevelFactor"sv;
static constexpr auto FORCE_DARK_PER_HOST_KEY = "forceDarkPerHost"sv;
static constexpr auto JAVASCRIPT_PER_HOST_KEY = "javascriptPerHost"sv;
static constexpr auto COOKIES_PER_HOST_KEY = "cookiesPerHost"sv;
static constexpr auto POP_UPS_PER_HOST_KEY = "popUpsPerHost"sv;
static constexpr auto BLOCK_POP_UPS_KEY = "blockPopUps"sv;
static constexpr auto PUSH_MESSAGES_KEY = "pushMessages"sv;
static constexpr auto ZOOM_PER_HOST_KEY = "zoomPerHost"sv;
static constexpr auto ENABLE_FORCE_DARK_KEY = "enableForceDark"sv;
static constexpr auto TRUSTED_INSECURE_SITES_KEY = "trustedInsecureSites"sv;
static constexpr auto TRUSTED_CERTIFICATES_KEY = "trustedCertificates"sv;

static constexpr auto TAB_SETTINGS_KEY = "tabs"sv;
static constexpr auto VERTICAL_TABS_ENABLED_KEY = "verticalTabsEnabled"sv;
static constexpr auto VERTICAL_TABS_EXPANDED_KEY = "verticalTabsExpanded"sv;
static constexpr auto VERTICAL_TABS_EXPAND_ON_HOVER_KEY = "verticalTabsExpandOnHover"sv;
static constexpr auto VERTICAL_TABS_POSITION_KEY = "verticalTabsPosition"sv;
static constexpr auto VERTICAL_TABS_EXPANDED_WIDTH_KEY = "verticalTabsExpandedWidth"sv;
static constexpr auto EVERYTHING_IN_SIDEBAR_KEY = "everythingInSidebar"sv;
static constexpr auto DISCARD_HIDDEN_TABS_AFTER_MINUTES_KEY = "discardHiddenTabsAfterMinutes"sv;
static constexpr auto MEMORY_SAVER_MODE_KEY = "memorySaverMode"sv;
static constexpr auto TAB_PROCESSES_KEY = "tabProcesses"sv;
static constexpr auto KEEP_ACTIVE_SITES_KEY = "keepActiveSites"sv;

static constexpr auto BROWSING_BEHAVIOR_KEY = "browsingBehavior"sv;
static constexpr auto ENABLE_AUTOSCROLL_KEY = "enableAutoscroll"sv;
static constexpr auto ENABLE_PRIMARY_PASTE_KEY = "enablePrimaryPaste"sv;

static constexpr auto SEARCH_ENGINE_KEY = "searchEngine"sv;
static constexpr auto SEARCH_ENGINE_CUSTOM_KEY = "custom"sv;
static constexpr auto SEARCH_ENGINE_NAME_KEY = "name"sv;
static constexpr auto SEARCH_ENGINE_URL_KEY = "url"sv;

static constexpr auto SEARCH_ENGINE_SELECTION_KEY = "engine"sv;
static constexpr auto SEARCH_SUGGESTIONS_ENABLED_KEY = "suggestions"sv;
static constexpr auto SEARCH_SUGGESTIONS_URL_KEY = "suggestionsUrl"sv;

static constexpr auto SITE_SETTING_FILTER_KEY = "filter"sv;
static constexpr auto SITE_SETTING_POLICY_KEY = "policy"sv;
static constexpr auto SITE_SETTING_SITE_FILTERS_KEY = "siteFilters"sv;

static constexpr auto AUTOPLAY_KEY = "autoplay"sv;

static constexpr auto GLOBAL_PRIVACY_CONTROL_KEY = "globalPrivacyControl"sv;
static constexpr auto CRASH_REPORT_SENDING_KEY = "crashReportSending"sv;

static constexpr auto BACKGROUND_NETWORKING_KEY = "backgroundNetworking"sv;
static constexpr auto BACKGROUND_NETWORKING_ENABLED_KEY = "enabled"sv;
static constexpr auto BACKGROUND_NETWORKING_FEATURES_KEY = "features"sv;
#if defined(LADYBIRD_HAS_UPDATE_CHECK)
static constexpr auto UPDATE_CHECKS_KEY = "updateChecks"sv;
#endif

static constexpr auto CONTENT_BLOCKERS_KEY = "contentBlockers"sv;
static constexpr auto CONTENT_BLOCKER_SUBSCRIPTION_UPDATES_KEY = "contentBlockerSubscriptionUpdates"sv;
static constexpr auto EXTENSION_UPDATES_KEY = "extensionUpdates"sv;
static constexpr auto CONTENT_BLOCKER_DISABLED_SITES_KEY = "disabledSites"sv;
static constexpr auto CONTENT_BLOCKER_BUILT_IN_LISTS_KEY = "builtInLists"sv;
static constexpr auto CONTENT_BLOCKER_CUSTOM_SUBSCRIPTIONS_KEY = "customSubscriptions"sv;
static constexpr auto CONTENT_BLOCKER_LOCAL_LISTS_KEY = "localLists"sv;
static constexpr auto CONTENT_BLOCKER_CUSTOM_FILTERS_KEY = "customFilters"sv;
static constexpr auto CONTENT_BLOCKER_IDENTIFIER_KEY = "identifier"sv;
static constexpr auto CONTENT_BLOCKER_URL_KEY = "url"sv;
static constexpr auto CONTENT_BLOCKER_NAME_KEY = "name"sv;
static constexpr auto CONTENT_BLOCKER_ENABLED_KEY = "enabled"sv;
static constexpr auto CONTENT_BLOCKER_REJECT_COOKIE_BANNERS_KEY = "rejectCookieBanners"sv;

static constexpr auto DNS_SETTINGS_KEY = "dnsSettings"sv;

static constexpr auto CONFIG_VARIABLES_KEY = "configVariables"sv;
static constexpr auto APPLIED_MIGRATIONS_KEY = "appliedMigrations"sv;
static constexpr auto BANKING_SITES_KEY = "bankingSites"sv;
static constexpr auto BANKING_WINDOW_HINT_KEY = "bankingWindowHint"sv;
static constexpr auto UNLOCK_WITH_SYSTEM_KEY = "unlockWithSystem"sv;
static constexpr auto MASTER_PASSWORD_OFFERED_KEY = "masterPasswordOffered"sv;
static constexpr auto FINGERPRINTING_PROTECTION_KEY = "fingerprintingProtection"sv;
static constexpr auto WEBRTC_RELAY_ONLY_KEY = "webrtcRelayOnly"sv;
static constexpr auto SERVICE_WORKERS_KEY = "serviceWorkers"sv;
static constexpr auto IDENTIFY_AS_LADYBIRD_KEY = "identifyAsLadybird"sv;
static constexpr auto DOWNLOADS_KEY = "downloads"sv;
static constexpr auto DOWNLOAD_DIRECTORY_KEY = "directory"sv;
static constexpr auto ASK_WHERE_TO_SAVE_KEY = "askWhereToSave"sv;
static constexpr auto CLEAR_ON_EXIT_KEY = "clearOnExit"sv;
static constexpr auto PASSWORD_LEAK_CHECK_KEY = "passwordLeakCheck"sv;
static constexpr auto OFFER_LOGINS_IN_PRIVATE_WINDOWS_KEY = "offerLoginsInPrivateWindows"sv;
static constexpr auto BANKING_WINDOW_HINT_DISMISSED_KEY = "bankingWindowHintDismissed"sv;
static constexpr auto NEW_TAB_FAVORITES_KEY = "newTabFavorites"sv;
static constexpr auto NEW_TAB_PREFERENCES_KEY = "newTabPreferences"sv;
static constexpr auto BLOCKED_REQUESTS_TOTAL_KEY = "blockedRequestsTotal"sv;
// Version 2026.48.10 loads sites over HTTPS by default. A profile that had it off, as every profile did before, has it
// turned on once; the user may turn it off again for good.
static constexpr auto HTTPS_ONLY_BY_DEFAULT_MIGRATION = "httpsOnlyByDefault"sv;
static constexpr auto SERVICE_WORKERS_BY_DEFAULT_MIGRATION = "serviceWorkersByDefault"sv;
static constexpr auto GLOBAL_PRIVACY_CONTROL_BY_DEFAULT_MIGRATION = "globalPrivacyControlByDefault"sv;
static constexpr auto BOOKMARKS_BAR_BY_DEFAULT_MIGRATION = "bookmarksBarByDefault"sv;
static constexpr auto AUTOMATIC_DISK_CACHE_SIZE_MIGRATION = "automaticDiskCacheSize"sv;
static constexpr auto AUTOPLAY_ASK_BY_DEFAULT_MIGRATION = "autoplayAskByDefault"sv;
static constexpr auto AUTOPLAY_BLOCKED_BY_DEFAULT_MIGRATION = "autoplayBlockedByDefault"sv;
static constexpr u64 PREVIOUS_DEFAULT_MAXIMUM_DISK_CACHE_SIZE_MIB = 5 * GiB / MiB;

// The site a choice about deleting data on quit is kept for: the registrable domain of a host or address the user
// gave, or the host itself where it has none (a local name or an IP address).
static Optional<String> clear_on_exit_site(StringView input)
{
    auto trimmed = input.trim_whitespace();
    if (trimmed.is_empty() || trimmed.length() > 253 + 16)
        return {};
    auto url = trimmed.contains("://"sv)
        ? URL::Parser::basic_parse(trimmed)
        : URL::Parser::basic_parse(ByteString::formatted("https://{}/", trimmed));
    if (!url.has_value() || !url->scheme().is_one_of("http"sv, "https"sv) || !url->host().has_value())
        return {};
    if (auto domain = url->host()->registrable_domain(); domain.has_value() && !domain->is_empty())
        return domain->to_ascii_lowercase();
    auto host = url->serialized_host();
    if (host.is_empty())
        return {};
    return MUST(String::from_utf8(host)).to_ascii_lowercase();
}

static void read_clear_on_exit_sites(JsonObject const& object, StringView key, Vector<String>& sites)
{
    auto list = object.get_array(key);
    if (!list.has_value())
        return;
    list->for_each([&](JsonValue const& entry) {
        if (!entry.is_string() || sites.size() >= max_clear_on_exit_sites)
            return;
        if (auto site = clear_on_exit_site(entry.as_string()); site.has_value() && !sites.contains_slow(*site))
            sites.append(site.release_value());
    });
}

static ClearOnExitSettings clear_on_exit_from_json(JsonObject const& object)
{
    ClearOnExitSettings settings;
    settings.site_data = object.get_bool("siteData"sv).value_or(false);
    settings.cache = object.get_bool("cache"sv).value_or(false);
    settings.history = object.get_bool("history"sv).value_or(false);
    settings.download_history = object.get_bool("downloadHistory"sv).value_or(false);
    read_clear_on_exit_sites(object, "deleteSites"sv, settings.delete_sites);
    read_clear_on_exit_sites(object, "keepSites"sv, settings.keep_sites);
    // NB: A site is either deleted or kept; a file edited by hand that names it in both lists deletes it.
    settings.keep_sites.remove_all_matching([&](auto const& site) { return settings.delete_sites.contains_slow(site); });
    return settings;
}

static JsonObject clear_on_exit_to_json(ClearOnExitSettings const& settings)
{
    JsonObject object;
    object.set("siteData"sv, settings.site_data);
    object.set("cache"sv, settings.cache);
    object.set("history"sv, settings.history);
    object.set("downloadHistory"sv, settings.download_history);
    JsonArray delete_sites;
    for (auto const& site : settings.delete_sites)
        delete_sites.must_append(site);
    object.set("deleteSites"sv, move(delete_sites));
    JsonArray keep_sites;
    for (auto const& site : settings.keep_sites)
        keep_sites.must_append(site);
    object.set("keepSites"sv, move(keep_sites));
    return object;
}

static bool is_valid_content_blocker_list_identifier(StringView identifier)
{
    return !identifier.is_empty() && identifier.length() <= 128
        && all_of(identifier.bytes(), [](u8 byte) { return is_ascii_alphanumeric(byte) || byte == '-'; });
}

static auto const& CONFIG_VARIABLE_DEFINITIONS = *new Array<ConfigVariableDefinition, static_cast<size_t>(ConfigVariableID::Count)> { {
    {
        .id = ConfigVariableID::ShowWebContentProcessIDInTabTitle,
        .name = "debug.process.show_web_content_process_id"sv,
        .title = "WebContent-Prozess-ID in Tab-Titeln anzeigen"sv,
        .description = "Die ID des aktiven WebContent-Prozesses an jeden Tab-Titel und Tooltip anhängen."sv,
        .default_value = false,
        .array_element_type = {},
    },
    {
        .id = ConfigVariableID::ShowAdvancedDebugMenu,
        .name = "debug.ui.show_advanced_debug_menu"sv,
        .title = "Debug-Menü anzeigen"sv,
        .description = "Das Debug-Menü mit Werkzeugen zur Untersuchung von Dumango Browser selbst anzeigen."sv,
        .default_value = false,
        .array_element_type = {},
    },
    {
        .id = ConfigVariableID::ShowTabPerformanceMonitor,
        .name = "debug.ui.show_tab_performance_monitor"sv,
        .title = "Tab-Leistungsanzeige anzeigen"sv,
        .description = "CPU-Last pro Tab, geschätzten Speicherverbrauch, Netzwerkraten und Compositor-Bildrate in der Symbolleiste anzeigen."sv,
        .default_value = false,
        .array_element_type = {},
    },
    {
        .id = ConfigVariableID::ShowFeedbackButton,
        .name = "ui.toolbar.show_feedback_button"sv,
        .title = "Feedback-Schaltfläche anzeigen"sv,
        .description = "Die Schaltfläche zum Senden von Feedback am Ende der Symbolleiste anzeigen."sv,
        .default_value = true,
        .array_element_type = {},
    },
    {
        .id = ConfigVariableID::UseClientSideWindowDecorations,
        .name = "ui.window.use_client_side_decorations"sv,
        .title = "Fensterdekoration durch die Anwendung verwenden"sv,
        .description = "Eigene Titelleiste und Fenstersteuerung statt des Systemfensterrahmens verwenden."sv,
        .default_value = true,
        .array_element_type = {},
    },
    {
        .id = ConfigVariableID::VerticalTabsHoverExpandDelay,
        .name = "ui.tabs.vertical_tabs_hover_expand_delay_ms"sv,
        .title = "Verzögerung beim Ausklappen vertikaler Tabs"sv,
        .description = "Verzögerung in Millisekunden, bevor eingeklappte vertikale Tabs beim Darüberfahren aufklappen. Bei 0 klappen sie sofort auf."sv,
        .default_value = 100,
        .array_element_type = {},
    },
    {
        .id = ConfigVariableID::VerticalTabsHoverExpandAnimationDuration,
        .name = "ui.tabs.vertical_tabs_hover_expand_animation_duration_ms"sv,
        .title = "Animationsdauer beim Ausklappen vertikaler Tabs"sv,
        .description = "Dauer der Ausklapp-Animation vertikaler Tabs in Millisekunden. Bei 0 ist die Animation deaktiviert."sv,
        .default_value = 100,
        .array_element_type = {},
    },
    {
        .id = ConfigVariableID::MaximumDiskCacheSize,
        .name = "network.http_cache.maximum_size_mb"sv,
        .title = "Maximale Größe des Festplatten-Caches"sv,
        .description = "Begrenzt den Speicherplatz für den HTTP-Festplatten-Cache in MiB. Bei 0 (Standard) wählt Dumango Browser die Größe selbst: 2 % des freien Speicherplatzes, höchstens 1024 MiB. Wird der Platz auf dem Laufwerk knapp, bleibt der Cache auch bei einem festen Wert kleiner."sv,
        .default_value = HTTP::DEFAULT_MAXIMUM_DISK_CACHE_SIZE / MiB,
        .array_element_type = {},
    },
    {
        .id = ConfigVariableID::MaximumConnectionsPerDownload,
        .name = "downloads.maximum_connections_per_download"sv,
        .title = "Maximale Verbindungen pro Download"sv,
        .description = "Eine Datei über bis zu so viele parallele Verbindungen herunterladen, wenn der Server Byte-Bereiche unterstützt. Bei 1 wird immer eine einzelne Verbindung verwendet."sv,
        .default_value = 4,
        .array_element_type = {},
    },
    {
        .id = ConfigVariableID::SplitDownloadsWithoutValidators,
        .name = "downloads.split_without_validators"sv,
        .title = "Downloads ohne Server-Validatoren aufteilen"sv,
        .description = "Downloads über mehrere Verbindungen auch erlauben, wenn der Server weder ETag- noch Last-Modified-Header sendet. Ohne diese kann der Browser nicht prüfen, ob jede Verbindung dieselbe Datei erhält."sv,
        .default_value = false,
        .array_element_type = {},
    },
    {
        .id = ConfigVariableID::RestartStalledConnections,
        .name = "downloads.restart_stalled_connections"sv,
        .title = "Hängende Download-Verbindungen neu starten"sv,
        .description = "Wenn eine Verbindung eines Multi-Verbindungs-Downloads keine Daten mehr empfängt, wird sie verworfen und der Rest ihres Byte-Bereichs über eine neue Verbindung angefordert."sv,
        .default_value = true,
        .array_element_type = {},
    },
    {
        .id = ConfigVariableID::DisableHighDynamicRangeSurfaces,
        .name = "debug.compositor.disable_high_dynamic_range_surfaces"sv,
        .title = "HDR-Oberflächen deaktivieren"sv,
        .description = "HDR-Inhalte per Tone-Mapping als SDR in die Seite zeichnen, statt sie vom Fensterserver in hohem Dynamikumfang anzeigen zu lassen."sv,
        .default_value = false,
        .array_element_type = {},
    },
    {
        .id = ConfigVariableID::OfferToTrustSelfSignedCertificates,
        .name = "security.certificates.offer_to_trust_self_signed"sv,
        .title = "Anbieten, nicht passenden Zertifikaten zu vertrauen"sv,
        .description = "Wenn ein Gerät im lokalen Netz oder ein Entwicklungsserver ein selbstsigniertes Zertifikat vorlegt oder eines, das für einen anderen Namen ausgestellt ist (etwa ein NAS unter seiner lokalen IP), wird gefragt, ob ihm bis zum Schließen von Dumango Browser vertraut werden soll. Öffentliche Websites haben Zertifikate einer anerkannten Stelle; passt ihres nicht, kann jemand die Verbindung abfangen, daher wird die Verbindung dort immer verweigert."sv,
        .default_value = true,
        .array_element_type = {},
    },
    {
        .id = ConfigVariableID::HttpsOnlyMode,
        .name = "security.https_only_mode"sv,
        .title = "Nur HTTPS verwenden"sv,
        .description = "Websites werden immer verschlüsselt über HTTPS geladen, auch wenn ihre Adresse mit http: beginnt. Unterstützt eine Website kein HTTPS, fragt Dumango Browser, ob sie trotzdem unverschlüsselt geladen werden soll. Adressen im lokalen Netz, etwa eines Routers oder NAS, bleiben unverändert."sv,
        .default_value = true,
        .array_element_type = {},
    },
    {
        .id = ConfigVariableID::LockSecretsAfterMinutes,
        .name = "security.passwords.lock_after_minutes"sv,
        .title = "Passwörter nach Inaktivität sperren"sv,
        .description = "Ist ein Master-Passwort gesetzt, sperrt Dumango Browser Passwörter und Passkeys wieder, wenn sie so viele Minuten nicht gebraucht wurden. Danach fragt er beim nächsten Anmelden erneut nach dem Master-Passwort. 0 sperrt nie, höchstens 1440."sv,
        .default_value = 15,
        .array_element_type = {},
    },
    {
        .id = ConfigVariableID::PreferredCamera,
        .name = "media.preferred_camera"sv,
        .title = "Bevorzugte Kamera"sv,
        .description = "Die Kamera, die Websites zuerst angeboten wird. Leer heißt: die Standardkamera des Systems."sv,
        .default_value = ""sv,
        .array_element_type = {},
    },
    {
        .id = ConfigVariableID::OwnLocation,
        .name = "location.own_location"sv,
        .title = "Eigener Standort"sv,
        .description = "Der Ort als Breitengrad und Längengrad, den Websites mit erlaubtem Standort bekommen. Leer heißt: das System ermittelt ihn."sv,
        .default_value = ""sv,
        .array_element_type = {},
    },
#if defined(LADYBIRD_HAS_UPDATE_CHECK)
    {
        .id = ConfigVariableID::UpdateCheckInterval,
        .name = "updates.check_interval_minutes"sv,
        .title = "Intervall der Update-Prüfung"sv,
        .description = "Wie viele Minuten Dumango Browser nach einer Prüfung auf eine neuere Version wartet, bevor es erneut prüft, solange es selbstständig nach Updates sucht. Mindestens 5."sv,
        .default_value = 4 * 60,
        .array_element_type = {},
    },
#endif
} };

ReadonlySpan<ConfigVariableDefinition> config_variable_definitions()
{
    return CONFIG_VARIABLE_DEFINITIONS;
}

ConfigVariableDefinition const& config_variable_definition(ConfigVariableID id)
{
    return config_variable_definitions()[static_cast<size_t>(id)];
}

Optional<ConfigVariableID> config_variable_id_from_name(StringView name)
{
    for (auto const& variable : config_variable_definitions()) {
        if (variable.name == name)
            return variable.id;
    }

    return {};
}

CrashReportSending crash_report_sending_from_string(StringView string)
{
    if (string == "never"sv)
        return CrashReportSending::NeverSend;
    return CrashReportSending::AskMe;
}

StringView crash_report_sending_to_string(CrashReportSending crash_report_sending)
{
    switch (crash_report_sending) {
    case CrashReportSending::AskMe:
        return "ask"sv;
    case CrashReportSending::NeverSend:
        return "never"sv;
    }
    VERIFY_NOT_REACHED();
}

static constexpr StringView show_bookmarks_bar_to_string(ShowBookmarksBar show_bookmarks_bar)
{
    switch (show_bookmarks_bar) {
    case ShowBookmarksBar::Always:
        return "always"sv;
    case ShowBookmarksBar::Never:
        return "never"sv;
    case ShowBookmarksBar::OnHover:
        return "onHover"sv;
    }
    VERIFY_NOT_REACHED();
}

static constexpr Optional<ShowBookmarksBar> bookmarks_bar_position_from_string(StringView show_bookmarks_bar)
{
    if (show_bookmarks_bar == "always"sv)
        return ShowBookmarksBar::Always;
    if (show_bookmarks_bar == "never"sv)
        return ShowBookmarksBar::Never;
    if (show_bookmarks_bar == "onHover"sv)
        return ShowBookmarksBar::OnHover;
    return {};
}

static constexpr StringView theme_preference_to_string(ThemePreference preference)
{
    switch (preference) {
    case ThemePreference::System:
        return "system"sv;
    case ThemePreference::Light:
        return "light"sv;
    case ThemePreference::Dark:
        return "dark"sv;
    }
    VERIFY_NOT_REACHED();
}

static constexpr Optional<ThemePreference> theme_preference_from_string(StringView preference)
{
    if (preference == "system"sv)
        return ThemePreference::System;
    if (preference == "light"sv)
        return ThemePreference::Light;
    if (preference == "dark"sv)
        return ThemePreference::Dark;
    return {};
}

static constexpr StringView color_theme_to_string(ColorTheme theme)
{
    switch (theme) {
#define __ENUMERATE_COLOR_THEME(name, string) \
    case ColorTheme::name:                    \
        return string##sv;
        ENUMERATE_COLOR_THEMES(__ENUMERATE_COLOR_THEME)
#undef __ENUMERATE_COLOR_THEME
    }
    VERIFY_NOT_REACHED();
}

static constexpr Optional<ColorTheme> color_theme_from_string(StringView theme)
{
#define __ENUMERATE_COLOR_THEME(name, string) \
    if (theme == string##sv)                  \
        return ColorTheme::name;
    ENUMERATE_COLOR_THEMES(__ENUMERATE_COLOR_THEME)
#undef __ENUMERATE_COLOR_THEME
    return {};
}

static constexpr StringView vertical_tabs_position_to_string(VerticalTabsPosition position)
{
    switch (position) {
    case VerticalTabsPosition::Left:
        return "left"sv;
    case VerticalTabsPosition::Right:
        return "right"sv;
    }
    VERIFY_NOT_REACHED();
}

static constexpr Optional<VerticalTabsPosition> vertical_tabs_position_from_string(StringView position)
{
    if (position == "left"sv)
        return VerticalTabsPosition::Left;
    if (position == "right"sv)
        return VerticalTabsPosition::Right;
    return {};
}

static constexpr StringView tab_processes_to_string(TabProcesses tab_processes)
{
    switch (tab_processes) {
    case TabProcesses::PerTab:
        return "perTab"sv;
    case TabProcesses::PerOrigin:
        return "perOrigin"sv;
    case TabProcesses::PerSite:
        return "perSite"sv;
    case TabProcesses::PerTabWithoutSiteIsolation:
        break;
    }
    VERIFY_NOT_REACHED();
}

static constexpr StringView memory_saver_mode_to_string(MemorySaverMode mode)
{
    switch (mode) {
    case MemorySaverMode::Off:
        return "off"sv;
    case MemorySaverMode::Moderate:
        return "moderate"sv;
    case MemorySaverMode::Balanced:
        return "balanced"sv;
    case MemorySaverMode::Maximum:
        return "maximum"sv;
    }
    VERIFY_NOT_REACHED();
}

static constexpr Optional<MemorySaverMode> memory_saver_mode_from_string(StringView mode)
{
    if (mode == "off"sv)
        return MemorySaverMode::Off;
    if (mode == "moderate"sv)
        return MemorySaverMode::Moderate;
    if (mode == "balanced"sv)
        return MemorySaverMode::Balanced;
    if (mode == "maximum"sv)
        return MemorySaverMode::Maximum;
    return {};
}

// NB: Settings from before the memory saver modes only hold the minutes, which the closest mode takes over.
static constexpr MemorySaverMode memory_saver_mode_from_minutes(u32 minutes)
{
    if (minutes == 0)
        return MemorySaverMode::Off;
    if (minutes <= 30)
        return MemorySaverMode::Maximum;
    if (minutes <= 120)
        return MemorySaverMode::Balanced;
    return MemorySaverMode::Moderate;
}

static constexpr Optional<TabProcesses> tab_processes_from_string(StringView tab_processes)
{
    if (tab_processes == "perTab"sv)
        return TabProcesses::PerTab;
    if (tab_processes == "perOrigin"sv)
        return TabProcesses::PerOrigin;
    if (tab_processes == "perSite"sv)
        return TabProcesses::PerSite;
    return {};
}

static bool json_value_matches_type(JsonValue const& value, JsonValue::Type type)
{
    switch (type) {
    case JsonValue::Type::Null:
        return value.is_null();
    case JsonValue::Type::Bool:
        return value.is_bool();
    case JsonValue::Type::Number:
        return value.is_number();
    case JsonValue::Type::String:
        return value.is_string();
    case JsonValue::Type::Array:
        return value.is_array();
    case JsonValue::Type::Object:
        return value.is_object();
    }

    VERIFY_NOT_REACHED();
}

static bool json_array_contains_only_type(JsonArray const& array, JsonValue::Type type)
{
    bool contains_only_type = true;

    array.for_each([&](JsonValue const& value) {
        if (!json_value_matches_type(value, type))
            contains_only_type = false;
    });

    return contains_only_type;
}

static bool config_variable_value_is_valid(ConfigVariableDefinition const& variable, JsonValue const& value)
{
    if (!json_value_matches_type(value, variable.default_value.type()))
        return false;

    if (variable.id == ConfigVariableID::VerticalTabsHoverExpandDelay || variable.id == ConfigVariableID::VerticalTabsHoverExpandAnimationDuration) {
        auto milliseconds = value.get_int();
        return milliseconds.has_value() && *milliseconds >= 0 && value.get_double_with_precision_loss().value() == *milliseconds;
    }

    if (variable.id == ConfigVariableID::LockSecretsAfterMinutes) {
        auto minutes = value.get_integer<u32>();
        return minutes.has_value() && *minutes <= 24 * 60 && value.get_double_with_precision_loss() == minutes;
    }

    if (variable.id == ConfigVariableID::PreferredCamera)
        return value.as_string().bytes().size() <= 2048;

    if (variable.id == ConfigVariableID::OwnLocation)
        return value.as_string().is_empty() || parse_own_location(value.as_string()).has_value();

#if defined(LADYBIRD_HAS_UPDATE_CHECK)
    if (variable.id == ConfigVariableID::UpdateCheckInterval) {
        auto minutes = value.get_integer<u32>();
        return minutes.has_value() && *minutes >= 5 && value.get_double_with_precision_loss() == minutes;
    }
#endif

    if (variable.id == ConfigVariableID::MaximumDiskCacheSize) {
        auto size = value.get_integer<u64>();
        return size.has_value() && *size <= NumericLimits<i64>::max() / MiB
            && value.get_double_with_precision_loss() == size;
    }

    if (variable.default_value.is_array() && variable.array_element_type.has_value())
        return json_array_contains_only_type(value.as_array(), *variable.array_element_type);

    return true;
}

void Settings::load_from_json(JsonValue const& json_value)
{
    auto const& json = json_value.as_object();
    m_first_run_complete = json.get_bool(FIRST_RUN_COMPLETE_KEY).value_or(false);

    if (auto window_settings = json.get(WINDOW_SETTINGS_KEY); window_settings.has_value())
        m_window_settings = parse_window_settings(*window_settings);

    if (auto new_tab_page_url = json.get_string(NEW_TAB_PAGE_URL_KEY); new_tab_page_url.has_value()) {
        if (auto parsed_new_tab_page_url = URL::Parser::basic_parse(*new_tab_page_url); parsed_new_tab_page_url.has_value())
            m_new_tab_page_url = parsed_new_tab_page_url.release_value();
    }

    m_restore_previous_session = json.get_bool(RESTORE_PREVIOUS_SESSION_KEY).value_or(false);

    if (auto time_zone = json.get_string(TIME_ZONE_KEY); time_zone.has_value() && is_valid_time_zone(*time_zone))
        m_time_zone = *time_zone;

    if (auto languages = json.get(LANGUAGES_KEY); languages.has_value())
        m_languages = parse_json_languages(*languages);

    m_translation_prefers_higher_quality = json.get_bool(TRANSLATION_PREFERS_HIGHER_QUALITY_KEY).value_or(false);

    if (auto appearance = json.get(APPEARANCE_KEY); appearance.has_value())
        m_appearance = parse_appearance(*appearance);

    if (auto fonts = json.get(FONTS_KEY); fonts.has_value())
        m_font_settings = FontSettings::parse(*fonts);

    if (auto content_settings = json.get(CONTENT_SETTINGS_KEY); content_settings.has_value())
        m_content_settings = parse_content_settings(*content_settings);

    if (auto tab_settings = json.get(TAB_SETTINGS_KEY); tab_settings.has_value())
        m_tab_settings = parse_tab_settings(*tab_settings);

    if (auto browsing_behavior = json.get(BROWSING_BEHAVIOR_KEY); browsing_behavior.has_value())
        m_browsing_behavior = parse_browsing_behavior(*browsing_behavior);

    if (auto search_engine = json.get_object(SEARCH_ENGINE_KEY); search_engine.has_value()) {
        if (auto custom_engines = search_engine->get_array(SEARCH_ENGINE_CUSTOM_KEY); custom_engines.has_value()) {
            custom_engines->for_each([&](JsonValue const& engine) {
                auto custom_engine = parse_custom_search_engine(engine);
                if (!custom_engine.has_value() || find_search_engine_by_name(custom_engine->name).has_value())
                    return;

                m_custom_search_engines.append(custom_engine.release_value());
            });
        }

        if (auto search_engine_name = search_engine->get_string(SEARCH_ENGINE_SELECTION_KEY); search_engine_name.has_value())
            m_search_engine_settings.engine = find_search_engine_by_name(*search_engine_name);

        m_search_engine_settings.suggestions = search_engine->get_bool(SEARCH_SUGGESTIONS_ENABLED_KEY).value_or(false);
    }

    auto load_site_setting = [&](AutoplaySiteSetting& site_setting, StringView key) {
        auto saved_settings = json.get_object(key);
        if (!saved_settings.has_value())
            return;

        if (auto policy = saved_settings->get_string(SITE_SETTING_POLICY_KEY); policy.has_value() && policy->is_ascii()) {
            auto policy_utf16 = Utf16View::from_ascii(*policy);
            if (auto parsed = Web::HTML::autoplay_policy_from_string(policy_utf16); parsed.has_value())
                site_setting.policy = *parsed;
        }

        if (auto site_filters = saved_settings->get_array(SITE_SETTING_SITE_FILTERS_KEY); site_filters.has_value()) {
            site_setting.site_filters.clear();

            site_filters->for_each([&](JsonValue const& site_filter) {
                if (!site_filter.is_object())
                    return;

                auto filter = site_filter.as_object().get_string(SITE_SETTING_FILTER_KEY);
                auto policy = site_filter.as_object().get_string(SITE_SETTING_POLICY_KEY);
                if (!filter.has_value() || filter->is_empty() || !policy.has_value() || !policy->is_ascii())
                    return;

                auto policy_utf16 = Utf16View::from_ascii(*policy);
                if (auto parsed = Web::HTML::autoplay_policy_from_string(policy_utf16); parsed.has_value())
                    site_setting.site_filters.set(*filter, *parsed);
            });
        }
    };

    load_site_setting(m_autoplay, AUTOPLAY_KEY);

    for (auto name : Web::Permissions::PERMISSION_NAMES) {
        if (auto setting = json.get_object(Web::Permissions::to_string(name)); setting.has_value()) {
            if (auto policy = setting->get_string(SITE_SETTING_POLICY_KEY); policy == "ask"sv)
                m_permission_policies.set(name, PermissionPolicy::Ask);
            else if (policy == "block"sv)
                m_permission_policies.set(name, PermissionPolicy::Block);
        }
    }

    if (auto global_privacy_control = json.get_bool(GLOBAL_PRIVACY_CONTROL_KEY); global_privacy_control.has_value())
        m_global_privacy_control = *global_privacy_control ? GlobalPrivacyControl::Yes : GlobalPrivacyControl::No;

    if (auto crash_report_sending = json.get_string(CRASH_REPORT_SENDING_KEY); crash_report_sending.has_value())
        m_crash_report_sending = crash_report_sending_from_string(*crash_report_sending);

    if (auto background_networking = json.get_object(BACKGROUND_NETWORKING_KEY); background_networking.has_value()) {
        if (auto enabled = background_networking->get_bool(BACKGROUND_NETWORKING_ENABLED_KEY); enabled.has_value())
            m_background_networking_enabled = *enabled;

        if (auto features = background_networking->get_object(BACKGROUND_NETWORKING_FEATURES_KEY); features.has_value()) {
            if (auto filter_list_updates_enabled = features->get_bool(CONTENT_BLOCKER_SUBSCRIPTION_UPDATES_KEY); filter_list_updates_enabled.has_value())
                m_filter_list_updates_enabled = *filter_list_updates_enabled;
            if (auto extension_updates_enabled = features->get_bool(EXTENSION_UPDATES_KEY); extension_updates_enabled.has_value())
                m_extension_updates_enabled = *extension_updates_enabled;
#if defined(LADYBIRD_HAS_UPDATE_CHECK)
            if (auto update_checks_enabled = features->get_bool(UPDATE_CHECKS_KEY); update_checks_enabled.has_value())
                m_update_checks_enabled = *update_checks_enabled;
#endif
        }
    }

    if (auto content_blockers = json.get_object(CONTENT_BLOCKERS_KEY); content_blockers.has_value()) {
        if (auto content_blocker_enabled = content_blockers->get_bool(CONTENT_BLOCKER_ENABLED_KEY); content_blocker_enabled.has_value())
            m_content_blocker_enabled = *content_blocker_enabled;
        m_reject_cookie_banners = content_blockers->get_bool(CONTENT_BLOCKER_REJECT_COOKIE_BANNERS_KEY).value_or(true);

        if (auto sites = content_blockers->get_array(CONTENT_BLOCKER_DISABLED_SITES_KEY); sites.has_value()) {
            sites->for_each([&](JsonValue const& entry) {
                if (!entry.is_string())
                    return;
                if (auto host = Web::canonical_content_blocking_host(entry.as_string()); host.has_value())
                    m_content_blocker_disabled_sites.set(host.release_value());
            });
        }

        if (auto built_in_lists = content_blockers->get_object(CONTENT_BLOCKER_BUILT_IN_LISTS_KEY); built_in_lists.has_value()) {
            for (auto& list : m_content_blocker_lists)
                list.enabled = built_in_lists->get_bool(list.identifier).value_or(list.enabled);

            auto easy_list_enabled = built_in_lists->get_bool("easyList"sv).value_or(false);
            for (auto& list : m_content_blocker_lists) {
                if (list.follows_easy_list && !built_in_lists->has(list.identifier))
                    list.enabled = easy_list_enabled;
            }
        }

        for (auto key : { CONTENT_BLOCKER_CUSTOM_SUBSCRIPTIONS_KEY, CONTENT_BLOCKER_LOCAL_LISTS_KEY }) {
            auto lists = content_blockers->get_array(key);
            if (!lists.has_value())
                continue;
            for (auto const& value : lists->values()) {
                if (!value.is_object())
                    continue;
                auto identifier = value.as_object().get_string(CONTENT_BLOCKER_IDENTIFIER_KEY);
                auto enabled = value.as_object().get_bool(CONTENT_BLOCKER_ENABLED_KEY);
                auto source = value.as_object().get_string(key == CONTENT_BLOCKER_CUSTOM_SUBSCRIPTIONS_KEY ? CONTENT_BLOCKER_URL_KEY : CONTENT_BLOCKER_NAME_KEY);
                if (!identifier.has_value() || !is_valid_content_blocker_list_identifier(*identifier) || !enabled.has_value() || !source.has_value() || content_blocker_list(*identifier).has_value())
                    continue;
                Optional<URL::URL> url;
                if (key == CONTENT_BLOCKER_CUSTOM_SUBSCRIPTIONS_KEY) {
                    url = URL::Parser::basic_parse(*source);
                    if (!url.has_value() || !(url->scheme() == "http"sv || url->scheme() == "https"sv))
                        continue;
                }
                m_content_blocker_lists.append({ *identifier, *source, move(url), *enabled });
            }
        }

        if (auto filters = content_blockers->get_string(CONTENT_BLOCKER_CUSTOM_FILTERS_KEY); filters.has_value())
            m_custom_content_blocker_filters = *filters;
    }

    if (auto dns_settings = json.get(DNS_SETTINGS_KEY); dns_settings.has_value())
        m_dns_settings = parse_dns_settings(*dns_settings);

    if (auto config_variables = json.get_object(CONFIG_VARIABLES_KEY); config_variables.has_value()) {
        for (auto const& variable : config_variable_definitions()) {
            if (auto value = config_variables->get(variable.name); value.has_value()) {
                if (config_variable_value_is_valid(variable, *value))
                    m_config_variables[static_cast<size_t>(variable.id)] = *value;
            }
        }
    }

    if (auto preferences = json.get_object(NEW_TAB_PREFERENCES_KEY); preferences.has_value())
        m_new_tab_preferences = *preferences;
    if (auto favorites = json.get_array(NEW_TAB_FAVORITES_KEY); favorites.has_value()) {
        favorites->for_each([&](JsonValue const& favorite) {
            if (!favorite.is_object())
                return;
            auto url = favorite.as_object().get_string("url"sv);
            auto title = favorite.as_object().get_string("title"sv);
            // NB: The list also comes from other devices. A favorite is opened from the new tab page, which a javascript:
            //     URL would run in.
            auto parsed_url = url.has_value() ? URL::Parser::basic_parse(*url) : Optional<URL::URL> {};
            if (parsed_url.has_value() && parsed_url->scheme().is_one_of("http"sv, "https"sv) && m_new_tab_favorites.size() < 24)
                m_new_tab_favorites.append({ *url, title.value_or(*url) });
        });
    }
    if (auto total = json.get_integer<u64>(BLOCKED_REQUESTS_TOTAL_KEY); total.has_value())
        m_blocked_requests_total = *total;

    if (auto sites = json.get_array(BANKING_SITES_KEY); sites.has_value()) {
        sites->for_each([&](JsonValue const& site) {
            // NB: Earlier versions saved every site the user opened from the banking window's address bar, a search
            //     engine too, which is no bank. Such an entry goes.
            if (site.is_string() && !m_banking_sites.contains_slow(site.as_string()) && !is_search_engine_site_entry(site.as_string()))
                m_banking_sites.append(site.as_string());
        });
    }
    m_banking_window_hint = json.get_bool(BANKING_WINDOW_HINT_KEY).value_or(true);
    m_unlock_with_system = json.get_bool(UNLOCK_WITH_SYSTEM_KEY).value_or(false);
    m_master_password_offered = json.get_bool(MASTER_PASSWORD_OFFERED_KEY).value_or(false);
    m_fingerprinting_protection = json.get_bool(FINGERPRINTING_PROTECTION_KEY).value_or(true);
    m_webrtc_relay_only = json.get_bool(WEBRTC_RELAY_ONLY_KEY).value_or(false);
    m_service_workers_enabled = json.get_bool(SERVICE_WORKERS_KEY).value_or(true);
    m_identifies_as_ladybird = json.get_bool(IDENTIFY_AS_LADYBIRD_KEY).value_or(false);
    if (auto downloads = json.get_object(DOWNLOADS_KEY); downloads.has_value()) {
        // NB: The folder is checked again before each download, so one that is gone sends downloads to the system's folder.
        if (auto directory = downloads->get_string(DOWNLOAD_DIRECTORY_KEY); directory.has_value())
            m_download_directory = *directory;
        m_ask_where_to_save_downloads = downloads->get_bool(ASK_WHERE_TO_SAVE_KEY).value_or(false);
    }
    m_password_leak_check = json.get_bool(PASSWORD_LEAK_CHECK_KEY).value_or(false);
    m_offer_logins_in_private_windows = json.get_bool(OFFER_LOGINS_IN_PRIVATE_WINDOWS_KEY).value_or(true);
    if (auto clear_on_exit = json.get_object(CLEAR_ON_EXIT_KEY); clear_on_exit.has_value())
        m_clear_on_exit = clear_on_exit_from_json(*clear_on_exit);
    if (auto domains = json.get_array(BANKING_WINDOW_HINT_DISMISSED_KEY); domains.has_value()) {
        domains->for_each([&](JsonValue const& domain) {
            if (domain.is_string() && !m_banking_window_hint_dismissed.contains_slow(domain.as_string()))
                m_banking_window_hint_dismissed.append(domain.as_string());
        });
    }

    if (auto migrations = json.get_array(APPLIED_MIGRATIONS_KEY); migrations.has_value()) {
        migrations->for_each([&](JsonValue const& migration) {
            if (migration.is_string())
                m_applied_migrations.set(migration.as_string());
        });
    }
    // NB: Service workers were a preview that stayed off unless turned on, so being off was no choice of the user's.
    //     They are on once for everyone; turning them off afterwards sticks.
    // NB: Global Privacy Control was off unless turned on, and every profile saved that, so being off was no choice of
    //     the user's. It is on once for everyone, as in Brave; turning it off afterwards sticks.
    // NB: The bookmarks bar shows under the address field, as in Brave, also in profiles that had it hidden by default
    //     once; hiding it afterwards sticks.
    if (!m_applied_migrations.contains(BOOKMARKS_BAR_BY_DEFAULT_MIGRATION)) {
        m_appearance.show_bookmarks_bar = ShowBookmarksBar::Always;
        m_applied_migrations.set(MUST(String::from_utf8(BOOKMARKS_BAR_BY_DEFAULT_MIGRATION)));
    }
    if (!m_applied_migrations.contains(GLOBAL_PRIVACY_CONTROL_BY_DEFAULT_MIGRATION)) {
        m_global_privacy_control = GlobalPrivacyControl::Yes;
        m_applied_migrations.set(MUST(String::from_utf8(GLOBAL_PRIVACY_CONTROL_BY_DEFAULT_MIGRATION)));
    }
    if (!m_applied_migrations.contains(SERVICE_WORKERS_BY_DEFAULT_MIGRATION)) {
        m_service_workers_enabled = true;
        m_applied_migrations.set(MUST(String::from_utf8(SERVICE_WORKERS_BY_DEFAULT_MIGRATION)));
    }
    // NB: Every profile saved the former default of 5 GiB for the HTTP disk cache, so that value was no choice of the
    //     user's. Such profiles switch to the automatic size once; any other size the user set stays.
    if (!m_applied_migrations.contains(AUTOMATIC_DISK_CACHE_SIZE_MIGRATION)) {
        auto& maximum_disk_cache_size = m_config_variables[static_cast<size_t>(ConfigVariableID::MaximumDiskCacheSize)];
        if (maximum_disk_cache_size.get_integer<u64>() == PREVIOUS_DEFAULT_MAXIMUM_DISK_CACHE_SIZE_MIB)
            maximum_disk_cache_size = HTTP::AUTOMATIC_MAXIMUM_DISK_CACHE_SIZE / MiB;
        m_applied_migrations.set(MUST(String::from_utf8(AUTOMATIC_DISK_CACHE_SIZE_MIGRATION)));
    }
    // NB: Every profile saved the autoplay default of its version, so that value was no choice of the user's: blocking
    //     media with sound up to 2026.48.159, asking in 2026.48.160 (whose profiles carry its migration). Such profiles
    //     block autoplay once; any other default the user set, and every site's own setting, stay.
    if (!m_applied_migrations.contains(AUTOPLAY_BLOCKED_BY_DEFAULT_MIGRATION)) {
        auto former_default = m_applied_migrations.contains(AUTOPLAY_ASK_BY_DEFAULT_MIGRATION) ? Web::HTML::AutoplayPolicy::Ask : Web::HTML::AutoplayPolicy::BlockAudio;
        if (m_autoplay.policy == former_default)
            m_autoplay.policy = Web::HTML::AutoplayPolicy::BlockAudioAndVideo;
        m_applied_migrations.set(MUST(String::from_utf8(AUTOPLAY_ASK_BY_DEFAULT_MIGRATION)));
        m_applied_migrations.set(MUST(String::from_utf8(AUTOPLAY_BLOCKED_BY_DEFAULT_MIGRATION)));
    }
    if (!m_applied_migrations.contains(HTTPS_ONLY_BY_DEFAULT_MIGRATION)) {
        m_config_variables[static_cast<size_t>(ConfigVariableID::HttpsOnlyMode)] = true;
        m_applied_migrations.set(MUST(String::from_utf8(HTTPS_ONLY_BY_DEFAULT_MIGRATION)));
    }
}

Settings Settings::create_from_json(JsonValue const& json)
{
    Settings settings { {} };
    settings.load_from_json(json);
    return settings;
}

void Settings::replace_with_json(JsonValue const& json, PersistChange persist_change)
{
    auto previous_config_variables = m_config_variables;
    auto previous_settings = serialize_json();

    // NB: Loading only sets what the JSON has, so what it leaves out must go back to its default first.
    reset_to_defaults();
    load_from_json(json);
    if (persist_change == PersistChange::Yes)
        persist_settings();

    // NB: Observers can do a lot of work, such as reloading the content blocker lists or reconfiguring DNS, so they only
    //     hear of what changed.
    auto current_settings = serialize_json();
    auto changed = [&](StringView key) {
        auto previous = previous_settings.as_object().get(key);
        auto current = current_settings.as_object().get(key);
        if (previous.has_value() != current.has_value())
            return true;
        return previous.has_value() && !previous->equals(*current);
    };
    auto new_tab_page_url_changed = changed(NEW_TAB_PAGE_URL_KEY);
    auto restore_previous_session_changed = changed(RESTORE_PREVIOUS_SESSION_KEY);
    auto time_zone_changed = changed(TIME_ZONE_KEY);
    auto languages_changed = changed(LANGUAGES_KEY);
    auto appearance_changed = changed(APPEARANCE_KEY);
    auto font_settings_changed = changed(FONTS_KEY);
    auto content_settings_changed = changed(CONTENT_SETTINGS_KEY);
    auto tab_settings_changed = changed(TAB_SETTINGS_KEY);
    auto browsing_behavior_changed = changed(BROWSING_BEHAVIOR_KEY);
    auto search_engine_settings_changed = changed(SEARCH_ENGINE_KEY);
    auto autoplay_settings_changed = changed(AUTOPLAY_KEY);
    auto global_privacy_control_changed = changed(GLOBAL_PRIVACY_CONTROL_KEY);
    auto crash_report_sending_changed = changed(CRASH_REPORT_SENDING_KEY);
    auto dns_settings_changed = changed(DNS_SETTINGS_KEY);
    auto background_networking_settings_changed = changed(BACKGROUND_NETWORKING_KEY);
    auto content_blocker_settings_changed = changed(CONTENT_BLOCKERS_KEY);

    Vector<Web::Permissions::PermissionName> changed_site_permissions;
    for (auto name : Web::Permissions::PERMISSION_NAMES) {
        if (changed(Web::Permissions::to_string(name)))
            changed_site_permissions.append(name);
    }

    for (auto& observer : m_observers) {
        if (new_tab_page_url_changed)
            observer.new_tab_page_url_changed();
        if (restore_previous_session_changed)
            observer.restore_previous_session_changed();
        if (time_zone_changed)
            observer.time_zone_changed();
        if (languages_changed)
            observer.languages_changed();
        if (appearance_changed)
            observer.appearance_changed();
        if (font_settings_changed)
            observer.font_settings_changed();
        if (content_settings_changed)
            observer.content_settings_changed();
        if (tab_settings_changed)
            observer.tab_settings_changed();
        if (browsing_behavior_changed)
            observer.browsing_behavior_changed();
        if (search_engine_settings_changed)
            observer.search_engine_settings_changed();
        if (autoplay_settings_changed)
            observer.autoplay_settings_changed();
        for (auto name : changed_site_permissions)
            observer.permission_settings_changed(name);
        if (global_privacy_control_changed)
            observer.global_privacy_control_changed();
        if (crash_report_sending_changed)
            observer.crash_report_sending_changed();
        if (dns_settings_changed)
            observer.dns_settings_changed();
        if (background_networking_settings_changed)
            observer.background_networking_settings_changed();
        if (content_blocker_settings_changed)
            observer.content_blocker_settings_changed();
    }

    for (auto const& variable : config_variable_definitions()) {
        auto index = static_cast<size_t>(variable.id);
        if (m_config_variables[index].equals(previous_config_variables[index]))
            continue;
        for (auto& observer : m_observers)
            observer.config_variable_changed(variable.id);
    }
}

// NB: Changes go down into objects, so that two processes that change different members of one object, like the zoom
//     and the forced dark mode of different sites, do not undo each other.
JsonObject Settings::changes_between(JsonObject const& from, JsonObject const& to)
{
    JsonObject changes;
    to.for_each_member([&](auto const& key, auto const& value) {
        auto previous = from.get(key);
        if (previous.has_value() && previous->equals(value))
            return;
        if (previous.has_value() && previous->is_object() && value.is_object())
            changes.set(key, changes_between(previous->as_object(), value.as_object()));
        else
            changes.set(key, value);
    });
    from.for_each_member([&](auto const& key, auto const&) {
        if (!to.has(key))
            changes.set(key, JsonValue {});
    });
    return changes;
}

void Settings::apply_changes(JsonObject& settings, JsonObject const& changes)
{
    changes.for_each_member([&](auto const& key, auto const& value) {
        if (value.is_null()) {
            settings.remove(key);
            return;
        }
        if (value.is_object()) {
            // NB: A change to an object that is not here yet still carries no removed members into it.
            if (!settings.get_object(key).has_value())
                settings.set(key, JsonObject {});
            apply_changes(*settings.get_object(key), value.as_object());
            return;
        }
        settings.set(key, value);
    });
}

Settings Settings::create(ByteString settings_path, Vector<String> platform_languages)
{
    Settings settings { move(settings_path) };

    // The user's first platform language, then that language alone (en-US, then en): the list a browser starts with.
    platform_languages.remove_all_matching([](auto const& language) { return !Unicode::is_locale_available(language); });
    if (!platform_languages.is_empty()) {
        Vector<String> languages { platform_languages.first() };
        if (auto separator = languages.first().find_byte_offset('-'); separator.has_value()) {
            auto language = MUST(languages.first().substring_from_byte_offset(0, *separator));
            if (Unicode::is_locale_available(language))
                languages.append(move(language));
        }
        settings.m_languages = move(languages);
        settings.enable_default_content_blocker_lists();
    }

    auto settings_json = read_json_file(settings.m_settings_path);
    if (settings_json.is_error()) {
        warnln("Unable to read Dumango Browser settings: {}", settings_json.error());
        return settings;
    }

    settings.load_from_json(settings_json.value());

    return settings;
}

Settings::Settings(ByteString settings_path)
    : m_settings_path(move(settings_path))
{
    reset_to_defaults();
}

void Settings::reset_to_defaults()
{
    static_cast<SettingsData&>(*this) = SettingsData();

    m_new_tab_page_url = default_new_tab_page_url();
    m_time_zone = default_time_zone();
    m_languages = Web::default_preferred_languages();

    for (auto const& variable : config_variable_definitions()) {
        m_config_variables[static_cast<size_t>(variable.id)] = variable.default_value;
    }

    enum class ListCategory {
        General,
        Language,
        WithEasyList,
    };
    auto add_list = [&](StringView identifier, StringView name, StringView description, StringView url, ListCategory category = ListCategory::General) {
        m_content_blocker_lists.append({ MUST(String::from_utf8(identifier)), MUST(String::from_utf8(name)),
            URL::Parser::basic_parse(url), false, true, category == ListCategory::Language, MUST(String::from_utf8(description)),
            category == ListCategory::WithEasyList });
    };
    add_list("easyList"sv, "EasyList"sv, "Blockiert Werbung auf englischsprachigen Websites."sv, "https://easylist.to/easylist/easylist.txt"sv);
    add_list("easyPrivacy"sv, "EasyPrivacy"sv, "Blockiert Tracking-Skripte, Zählpixel und andere Tracking-Anfragen."sv, "https://easylist.to/easylist/easyprivacy.txt"sv);
    add_list("easyListCookie"sv, "EasyList Cookie List"sv, "Blockiert Cookie-Banner und andere Cookie-Hinweise."sv, "https://secure.fanboy.co.nz/fanboy-cookiemonster.txt"sv);
    add_list("fanboyAnnoyances"sv, "Fanboy's Annoyance List"sv, "Blockiert Pop-ups, Social-Widgets, Newsletter und andere Störungen."sv, "https://secure.fanboy.co.nz/fanboy-annoyance.txt"sv);
    add_list("fanboySocial"sv, "Fanboy's Social Blocking List"sv, "Blockiert Social-Media-Widgets und andere soziale Inhalte."sv, "https://easylist.to/easylist/fanboy-social.txt"sv);
    // The lists of uBlock Origin complement EasyList: they block what gets past it, such as ads that a site serves again
    // once it notices that the first ones were blocked, and they carry the scriptlets that defuse such sites.
    add_list("uBlockFilters"sv, "uBlock Origin – Werbung"sv, "Blockiert Werbung, die an EasyList vorbeikommt, Werbe-Wiedereinblendung und Werbeblocker-Erkennung."sv, "https://ublockorigin.github.io/uAssets/filters/filters.txt"sv, ListCategory::WithEasyList);
    add_list("uBlockPrivacy"sv, "uBlock Origin – Privatsphäre"sv, "Blockiert weitere Tracker und entfernt Tracking-Parameter aus Links."sv, "https://ublockorigin.github.io/uAssets/filters/privacy.txt"sv, ListCategory::WithEasyList);
    add_list("uBlockBadware"sv, "uBlock Origin – Badware-Risiken"sv, "Blockiert Seiten, die Schadsoftware, gefälschte Downloads oder Betrug verbreiten."sv, "https://ublockorigin.github.io/uAssets/filters/badware.txt"sv, ListCategory::WithEasyList);
    add_list("uBlockUnbreak"sv, "uBlock Origin – Reparaturen"sv, "Ausnahmen, die Seiten reparieren, die andere Listen versehentlich stören."sv, "https://ublockorigin.github.io/uAssets/filters/unbreak.txt"sv, ListCategory::WithEasyList);
    add_list("uBlockQuickFixes"sv, "uBlock Origin – Schnellkorrekturen"sv, "Kurzfristige Korrekturen für Seiten, die Werbeblocker gerade umgehen."sv, "https://ublockorigin.github.io/uAssets/filters/quick-fixes.txt"sv, ListCategory::WithEasyList);
    add_list("uBlockAnnoyances"sv, "uBlock Origin – Belästigungen"sv, "Blendet Hinweise, Newsletter-Fenster und andere Störungen aus."sv, "https://ublockorigin.github.io/uAssets/filters/annoyances-others.txt"sv);
    add_list("uBlockCookies"sv, "uBlock Origin – Cookie-Hinweise"sv, "Blendet Cookie-Hinweise aus, ohne Einwilligungen zu erteilen."sv, "https://ublockorigin.github.io/uAssets/filters/annoyances-cookies.txt"sv);
    add_list("adblockWarningRemoval"sv, "Adblock Warning Removal List"sv, "Blockiert Warnungen an Nutzer von Inhaltsblockern."sv, "https://easylist-downloads.adblockplus.org/antiadblockfilters.txt"sv);
    add_list("abpindo"sv, "ABPindo"sv, "Blockiert Werbung auf indonesischen und malaysischen Websites."sv, "https://raw.githubusercontent.com/heradhis/indonesianadblockrules/master/subscriptions/abpindo.txt"sv, ListCategory::Language);
    add_list("abpvn"sv, "ABPVN List"sv, "Blockiert Werbung auf vietnamesischen Websites."sv, "https://abpvn.com/filter/abpvn-IPl6HE.txt"sv, ListCategory::Language);
    add_list("bulgarianList"sv, "Bulgarian list"sv, "Blockiert Werbung auf bulgarischen Websites."sv, "https://stanev.org/abp/adblock_bg.txt"sv, ListCategory::Language);
    add_list("nordicFilters"sv, "Dandelion Sprout's Nordic Filters"sv, "Blockiert Werbung auf nordischsprachigen Websites."sv, "https://raw.githubusercontent.com/DandelionSprout/adfilt/master/NorwegianExperimentalList%20alternate%20versions/NordicFiltersABP-Inclusion.txt"sv, ListCategory::Language);
    add_list("easyListChina"sv, "EasyList China"sv, "Blockiert Werbung auf chinesischen Websites."sv, "https://easylist-downloads.adblockplus.org/easylistchina.txt"sv, ListCategory::Language);
    add_list("easyListCzechAndSlovak"sv, "EasyList Czech and Slovak"sv, "Blockiert Werbung auf tschechischen und slowakischen Websites."sv, "https://raw.githubusercontent.com/tomasko126/easylistczechandslovak/master/filters.txt"sv, ListCategory::Language);
    add_list("easyListDutch"sv, "EasyList Dutch"sv, "Blockiert Werbung auf niederländischen Websites."sv, "https://easylist-downloads.adblockplus.org/easylistdutch.txt"sv, ListCategory::Language);
    add_list("easyListGermany"sv, "EasyList Germany"sv, "Blockiert Werbung auf deutschen Websites."sv, "https://easylist.to/easylistgermany/easylistgermany.txt"sv, ListCategory::Language);
    add_list("easyListHebrew"sv, "EasyList Hebrew"sv, "Blockiert Werbung auf hebräischsprachigen Websites."sv, "https://raw.githubusercontent.com/easylist/EasyListHebrew/master/EasyListHebrew.txt"sv, ListCategory::Language);
    add_list("easyListItaly"sv, "EasyList Italy"sv, "Blockiert Werbung auf italienischen Websites."sv, "https://easylist-downloads.adblockplus.org/easylistitaly.txt"sv, ListCategory::Language);
    add_list("easyListLithuania"sv, "EasyList Lithuania"sv, "Blockiert Werbung auf litauischen Websites."sv, "https://raw.githubusercontent.com/EasyList-Lithuania/easylist_lithuania/master/easylistlithuania.txt"sv, ListCategory::Language);
    add_list("easyListPolish"sv, "EasyList Polish"sv, "Blockiert Werbung auf polnischen Websites."sv, "https://easylist-downloads.adblockplus.org/easylistpolish.txt"sv, ListCategory::Language);
    add_list("easyListPortuguese"sv, "EasyList Portuguese"sv, "Blockiert Werbung auf portugiesischsprachigen Websites."sv, "https://easylist-downloads.adblockplus.org/easylistportuguese.txt"sv, ListCategory::Language);
    add_list("easyListSpanish"sv, "EasyList Spanish"sv, "Blockiert Werbung auf spanischsprachigen Websites."sv, "https://easylist-downloads.adblockplus.org/easylistspanish.txt"sv, ListCategory::Language);
    add_list("indianList"sv, "IndianList"sv, "Blockiert Werbung auf Websites in Sprachen Indiens und Sri Lankas."sv, "https://easylist-downloads.adblockplus.org/indianlist.txt"sv, ListCategory::Language);
    add_list("koreanList"sv, "KoreanList"sv, "Blockiert Werbung auf koreanischen Websites."sv, "https://easylist-downloads.adblockplus.org/koreanlist.txt"sv, ListCategory::Language);
    add_list("latvianList"sv, "Latvian List"sv, "Blockiert Werbung auf lettischen Websites."sv, "https://raw.githubusercontent.com/Latvian-List/adblock-latvian/master/lists/latvian-list.txt"sv, ListCategory::Language);
    add_list("listeAR"sv, "Liste AR"sv, "Blockiert Werbung auf arabischen Websites."sv, "https://easylist-downloads.adblockplus.org/liste_ar.txt"sv, ListCategory::Language);
    add_list("listeFR"sv, "Liste FR"sv, "Blockiert Werbung auf französischen Websites."sv, "https://easylist-downloads.adblockplus.org/liste_fr.txt"sv, ListCategory::Language);
    add_list("roList"sv, "ROList"sv, "Blockiert Werbung auf rumänischen Websites."sv, "https://zoso.ro/pages/rolist.txt"sv, ListCategory::Language);
    add_list("ruAdList"sv, "RU AdList"sv, "Blockiert Werbung auf russischen und ukrainischen Websites."sv, "https://easylist-downloads.adblockplus.org/ruadlist.txt"sv, ListCategory::Language);

    enable_default_content_blocker_lists();
}

// A new profile blocks ads and trackers from the start, as Brave does: EasyList, EasyPrivacy, the lists of uBlock Origin
// that complement them, and the regional list of each preferred language. A profile that was saved keeps its own choice.
void Settings::enable_default_content_blocker_lists()
{
    static constexpr Array default_lists { "easyList"sv, "easyPrivacy"sv, "uBlockFilters"sv, "uBlockPrivacy"sv, "uBlockBadware"sv, "uBlockUnbreak"sv, "uBlockQuickFixes"sv };
    struct RegionalList {
        StringView language;
        StringView identifier;
    };
    static constexpr Array regional_lists {
        RegionalList { "de"sv, "easyListGermany"sv },
        RegionalList { "nl"sv, "easyListDutch"sv },
        RegionalList { "fr"sv, "listeFR"sv },
        RegionalList { "it"sv, "easyListItaly"sv },
        RegionalList { "es"sv, "easyListSpanish"sv },
        RegionalList { "pt"sv, "easyListPortuguese"sv },
        RegionalList { "pl"sv, "easyListPolish"sv },
        RegionalList { "cs"sv, "easyListCzechAndSlovak"sv },
        RegionalList { "sk"sv, "easyListCzechAndSlovak"sv },
        RegionalList { "zh"sv, "easyListChina"sv },
        RegionalList { "ru"sv, "ruAdList"sv },
        RegionalList { "uk"sv, "ruAdList"sv },
        RegionalList { "ko"sv, "koreanList"sv },
        RegionalList { "ar"sv, "listeAR"sv },
        RegionalList { "he"sv, "easyListHebrew"sv },
        RegionalList { "lt"sv, "easyListLithuania"sv },
        RegionalList { "lv"sv, "latvianList"sv },
        RegionalList { "ro"sv, "roList"sv },
        RegionalList { "bg"sv, "bulgarianList"sv },
        RegionalList { "da"sv, "nordicFilters"sv },
        RegionalList { "sv"sv, "nordicFilters"sv },
        RegionalList { "nb"sv, "nordicFilters"sv },
        RegionalList { "nn"sv, "nordicFilters"sv },
        RegionalList { "no"sv, "nordicFilters"sv },
        RegionalList { "fi"sv, "nordicFilters"sv },
        RegionalList { "is"sv, "nordicFilters"sv },
        RegionalList { "vi"sv, "abpvn"sv },
        RegionalList { "id"sv, "abpindo"sv },
        RegionalList { "ms"sv, "abpindo"sv },
        RegionalList { "hi"sv, "indianList"sv },
    };

    auto primary_language = [](String const& language) {
        auto view = language.bytes_as_string_view();
        if (auto separator = view.find('-'); separator.has_value())
            view = view.substring_view(0, *separator);
        return view;
    };

    for (auto& list : m_content_blocker_lists) {
        if (!list.built_in)
            continue;
        if (default_lists.contains_slow(list.identifier.bytes_as_string_view())) {
            list.enabled = true;
            continue;
        }
        if (!list.language_specific)
            continue;
        for (auto const& language : m_languages) {
            auto code = primary_language(language);
            if (any_of(regional_lists, [&](auto const& regional) { return regional.identifier == list.identifier.bytes_as_string_view() && code.equals_ignoring_ascii_case(regional.language); }))
                list.enabled = true;
        }
    }
}

JsonValue Settings::serialize_json() const
{
    JsonObject settings;
    settings.set(FIRST_RUN_COMPLETE_KEY, m_first_run_complete);
    settings.set(NEW_TAB_PAGE_URL_KEY, m_new_tab_page_url.serialize());
    settings.set(RESTORE_PREVIOUS_SESSION_KEY, m_restore_previous_session);
    settings.set(TIME_ZONE_KEY, m_time_zone);

    JsonObject window_settings;
    if (m_window_settings.position.has_value()) {
        JsonObject position;
        position.set(WINDOW_X_KEY, m_window_settings.position->x());
        position.set(WINDOW_Y_KEY, m_window_settings.position->y());
        window_settings.set(WINDOW_POSITION_KEY, move(position));
    }

    JsonObject window_size;
    window_size.set(WINDOW_WIDTH_KEY, m_window_settings.size.width());
    window_size.set(WINDOW_HEIGHT_KEY, m_window_settings.size.height());
    window_settings.set(WINDOW_SIZE_KEY, move(window_size));
    window_settings.set(WINDOW_MAXIMIZED_KEY, m_window_settings.maximized);
    settings.set(WINDOW_SETTINGS_KEY, move(window_settings));

    JsonArray languages;
    languages.ensure_capacity(m_languages.size());
    for (auto const& language : m_languages)
        languages.must_append(language);
    settings.set(LANGUAGES_KEY, move(languages));
    settings.set(TRANSLATION_PREFERS_HIGHER_QUALITY_KEY, m_translation_prefers_higher_quality);

    JsonObject appearance;
    appearance.set(SHOW_MENU_BAR_KEY, m_appearance.show_menu_bar);
    appearance.set(SHOW_HOME_BUTTON_KEY, m_appearance.show_home_button);
    appearance.set(HOME_PAGE_KEY, m_appearance.home_page.has_value() ? m_appearance.home_page->serialize() : String {});
    appearance.set(SHOW_BOOKMARKS_BAR_KEY, show_bookmarks_bar_to_string(m_appearance.show_bookmarks_bar));
    appearance.set(INTERFACE_THEME_KEY, theme_preference_to_string(m_appearance.interface_theme));
    appearance.set(WEBSITE_COLOR_SCHEME_KEY, theme_preference_to_string(m_appearance.website_color_scheme));
    appearance.set(COLOR_THEME_KEY, color_theme_to_string(m_appearance.color_theme));
    settings.set(APPEARANCE_KEY, move(appearance));
    settings.set(FONTS_KEY, m_font_settings.serialize());

    JsonObject zoom_per_host;
    for (auto const& [host, zoom_level] : m_content_settings.zoom_per_host)
        zoom_per_host.set(host, zoom_level);

    JsonObject content_settings;
    content_settings.set(DEFAULT_ZOOM_LEVEL_FACTOR_KEY, m_content_settings.default_zoom_level_factor);
    content_settings.set(ZOOM_PER_HOST_KEY, move(zoom_per_host));
    content_settings.set(ENABLE_FORCE_DARK_KEY, m_content_settings.enable_force_dark);
    JsonObject force_dark_per_host;
    for (auto const& [host, enabled] : m_content_settings.force_dark_per_host)
        force_dark_per_host.set(host, enabled);
    content_settings.set(FORCE_DARK_PER_HOST_KEY, move(force_dark_per_host));
    auto serialize_per_host = [&](StringView key, HashMap<String, bool> const& per_host) {
        JsonObject object;
        for (auto const& [host, allowed] : per_host)
            object.set(host, allowed);
        content_settings.set(key, move(object));
    };
    serialize_per_host(JAVASCRIPT_PER_HOST_KEY, m_content_settings.javascript_per_host);
    serialize_per_host(COOKIES_PER_HOST_KEY, m_content_settings.cookies_per_host);
    serialize_per_host(POP_UPS_PER_HOST_KEY, m_content_settings.pop_ups_per_host);
    content_settings.set(BLOCK_POP_UPS_KEY, m_content_settings.block_pop_ups);
    content_settings.set(PUSH_MESSAGES_KEY, m_content_settings.push_messages_enabled);
    JsonObject trusted_insecure_sites;
    for (auto const& [site, trusted] : m_content_settings.trusted_insecure_sites)
        trusted_insecure_sites.set(site, trusted);
    content_settings.set(TRUSTED_INSECURE_SITES_KEY, move(trusted_insecure_sites));
    JsonObject trusted_certificates;
    for (auto const& [site, fingerprint] : m_content_settings.trusted_certificates)
        trusted_certificates.set(site, fingerprint);
    content_settings.set(TRUSTED_CERTIFICATES_KEY, move(trusted_certificates));
    settings.set(CONTENT_SETTINGS_KEY, move(content_settings));

    JsonObject tab_settings;
    tab_settings.set(VERTICAL_TABS_ENABLED_KEY, m_tab_settings.vertical_tabs_enabled);
    tab_settings.set(VERTICAL_TABS_EXPANDED_KEY, m_tab_settings.vertical_tabs_expanded);
    tab_settings.set(VERTICAL_TABS_EXPAND_ON_HOVER_KEY, m_tab_settings.vertical_tabs_expand_on_hover);
    tab_settings.set(VERTICAL_TABS_POSITION_KEY, vertical_tabs_position_to_string(m_tab_settings.vertical_tabs_position));
    if (m_tab_settings.vertical_tabs_expanded_width.has_value())
        tab_settings.set(VERTICAL_TABS_EXPANDED_WIDTH_KEY, *m_tab_settings.vertical_tabs_expanded_width);
    tab_settings.set(EVERYTHING_IN_SIDEBAR_KEY, m_tab_settings.everything_in_sidebar);
    tab_settings.set(DISCARD_HIDDEN_TABS_AFTER_MINUTES_KEY, memory_saver_minutes_until_discarded(m_tab_settings.memory_saver_mode));
    tab_settings.set(MEMORY_SAVER_MODE_KEY, memory_saver_mode_to_string(m_tab_settings.memory_saver_mode));
    tab_settings.set(TAB_PROCESSES_KEY, tab_processes_to_string(m_tab_settings.tab_processes));
    JsonArray keep_active_sites;
    for (auto const& site : m_tab_settings.keep_active_sites)
        keep_active_sites.must_append(site);
    tab_settings.set(KEEP_ACTIVE_SITES_KEY, move(keep_active_sites));
    settings.set(TAB_SETTINGS_KEY, move(tab_settings));

    JsonObject browsing_behavior;
    browsing_behavior.set(ENABLE_AUTOSCROLL_KEY, m_browsing_behavior.enable_autoscroll);
    browsing_behavior.set(ENABLE_PRIMARY_PASTE_KEY, m_browsing_behavior.enable_primary_paste);
    settings.set(BROWSING_BEHAVIOR_KEY, move(browsing_behavior));

    JsonArray custom_search_engines;
    custom_search_engines.ensure_capacity(m_custom_search_engines.size());

    for (auto const& engine : m_custom_search_engines) {
        JsonObject search_engine;
        search_engine.set(SEARCH_ENGINE_NAME_KEY, engine.name);
        search_engine.set(SEARCH_ENGINE_URL_KEY, engine.query_url);
        if (engine.suggestions_url.has_value())
            search_engine.set(SEARCH_SUGGESTIONS_URL_KEY, *engine.suggestions_url);

        custom_search_engines.must_append(move(search_engine));
    }

    JsonObject search_engine;
    if (!custom_search_engines.is_empty())
        search_engine.set(SEARCH_ENGINE_CUSTOM_KEY, move(custom_search_engines));
    search_engine.set(SEARCH_ENGINE_SELECTION_KEY, m_search_engine_settings.engine.has_value() ? JsonValue(m_search_engine_settings.engine->name) : JsonValue {});

    search_engine.set(SEARCH_SUGGESTIONS_ENABLED_KEY, m_search_engine_settings.suggestions);
    settings.set(SEARCH_ENGINE_KEY, move(search_engine));

    auto save_site_setting = [&](AutoplaySiteSetting const& site_setting, StringView key) {
        JsonArray site_filters;
        site_filters.ensure_capacity(site_setting.site_filters.size());

        for (auto const& [filter, policy] : site_setting.site_filters) {
            JsonObject site_filter;
            site_filter.set(SITE_SETTING_FILTER_KEY, filter);
            site_filter.set(SITE_SETTING_POLICY_KEY, MUST(Web::HTML::autoplay_policy_to_string(policy).to_utf8()));
            site_filters.must_append(move(site_filter));
        }

        JsonObject setting;
        setting.set(SITE_SETTING_POLICY_KEY, MUST(Web::HTML::autoplay_policy_to_string(site_setting.policy).to_utf8()));
        setting.set(SITE_SETTING_SITE_FILTERS_KEY, move(site_filters));

        settings.set(key, move(setting));
    };

    save_site_setting(m_autoplay, AUTOPLAY_KEY);

    for (auto name : Web::Permissions::PERMISSION_NAMES) {
        JsonObject setting;
        setting.set(SITE_SETTING_POLICY_KEY, permission_policy(name) == PermissionPolicy::Block ? "block"_string : "ask"_string);
        settings.set(Web::Permissions::to_string(name), move(setting));
    }

    settings.set(GLOBAL_PRIVACY_CONTROL_KEY, m_global_privacy_control == GlobalPrivacyControl::Yes);
    settings.set(CRASH_REPORT_SENDING_KEY, crash_report_sending_to_string(m_crash_report_sending));

    JsonObject background_network_features;
    background_network_features.set(CONTENT_BLOCKER_SUBSCRIPTION_UPDATES_KEY, m_filter_list_updates_enabled);
    background_network_features.set(EXTENSION_UPDATES_KEY, m_extension_updates_enabled);
#if defined(LADYBIRD_HAS_UPDATE_CHECK)
    background_network_features.set(UPDATE_CHECKS_KEY, m_update_checks_enabled);
#endif

    JsonObject background_networking;
    background_networking.set(BACKGROUND_NETWORKING_ENABLED_KEY, m_background_networking_enabled);
    background_networking.set(BACKGROUND_NETWORKING_FEATURES_KEY, move(background_network_features));
    settings.set(BACKGROUND_NETWORKING_KEY, move(background_networking));

    JsonArray disabled_sites;
    disabled_sites.ensure_capacity(m_content_blocker_disabled_sites.size());
    for (auto const& host : m_content_blocker_disabled_sites)
        disabled_sites.must_append(host);

    JsonObject built_in_content_blocker_lists;
    JsonArray custom_content_blocker_subscriptions;
    JsonArray local_content_blocker_lists;
    for (auto const& list : m_content_blocker_lists) {
        if (list.built_in) {
            built_in_content_blocker_lists.set(list.identifier, list.enabled);
            continue;
        }
        JsonObject object;
        object.set(CONTENT_BLOCKER_IDENTIFIER_KEY, list.identifier);
        object.set(CONTENT_BLOCKER_ENABLED_KEY, list.enabled);
        if (list.url.has_value()) {
            object.set(CONTENT_BLOCKER_URL_KEY, list.url->serialize());
            custom_content_blocker_subscriptions.must_append(move(object));
        } else {
            object.set(CONTENT_BLOCKER_NAME_KEY, list.name);
            local_content_blocker_lists.must_append(move(object));
        }
    }

    JsonObject content_blockers;
    content_blockers.set(CONTENT_BLOCKER_ENABLED_KEY, m_content_blocker_enabled);
    content_blockers.set(CONTENT_BLOCKER_REJECT_COOKIE_BANNERS_KEY, m_reject_cookie_banners);
    content_blockers.set(CONTENT_BLOCKER_DISABLED_SITES_KEY, move(disabled_sites));
    content_blockers.set(CONTENT_BLOCKER_BUILT_IN_LISTS_KEY, move(built_in_content_blocker_lists));
    content_blockers.set(CONTENT_BLOCKER_CUSTOM_SUBSCRIPTIONS_KEY, move(custom_content_blocker_subscriptions));
    content_blockers.set(CONTENT_BLOCKER_LOCAL_LISTS_KEY, move(local_content_blocker_lists));
    content_blockers.set(CONTENT_BLOCKER_CUSTOM_FILTERS_KEY, m_custom_content_blocker_filters);
    settings.set(CONTENT_BLOCKERS_KEY, move(content_blockers));

    // dnsSettings :: ({ mode: "system" } | { mode: "custom", server: string, port: u16, type: "udp" | "tls", forciblyEnabled: bool, dnssec: bool })
    //                & { proxy?: { server: string, resolvesAllHostnames: bool } }
    JsonObject dns_settings;
    m_dns_settings.visit(
        [&](SystemDNS) {
            dns_settings.set("mode"sv, "system"sv);
        },
        [&](DNSOverTLS const& dot) {
            dns_settings.set("mode"sv, "custom"sv);
            dns_settings.set("server"sv, dot.server_address.view());
            dns_settings.set("port"sv, dot.port);
            dns_settings.set("type"sv, "tls"sv);
            dns_settings.set("dnssec"sv, dot.validate_dnssec_locally);
            dns_settings.set("forciblyEnabled"sv, m_dns_override_by_command_line);
        },
        [&](DNSOverUDP const& dns) {
            dns_settings.set("mode"sv, "custom"sv);
            dns_settings.set("server"sv, dns.server_address.view());
            dns_settings.set("port"sv, dns.port);
            dns_settings.set("type"sv, "udp"sv);
            dns_settings.set("dnssec"sv, dns.validate_dnssec_locally);
            dns_settings.set("forciblyEnabled"sv, m_dns_override_by_command_line);
        },
        [&](DNSOverHTTPS const& doh) {
            dns_settings.set("mode"sv, "custom"sv);
            dns_settings.set("server"sv, doh.server_address.view());
            dns_settings.set("port"sv, doh.port);
            dns_settings.set("path"sv, doh.path.view());
            dns_settings.set("type"sv, "https"sv);
            dns_settings.set("dnssec"sv, doh.validate_dnssec_locally);
            dns_settings.set("forciblyEnabled"sv, m_dns_override_by_command_line);
        });

    // Proxy-side resolution bypasses our DNS server and DNSSEC settings.
    // Settings exist without an application in tests, which have no proxies to speak of.
    HTTP::ProxyConfiguration proxy_configuration;
    if (Application::is_initialized())
        proxy_configuration = Application::request_server_options().proxy_configuration;
    auto resolves_hostnames = [](Optional<HTTP::Proxy> const& proxy) { return proxy.has_value() && proxy->resolves_hostnames(); };
    if (resolves_hostnames(proxy_configuration.http_proxy()) || resolves_hostnames(proxy_configuration.https_proxy())) {
        auto const& proxy = resolves_hostnames(proxy_configuration.https_proxy()) ? *proxy_configuration.https_proxy() : *proxy_configuration.http_proxy();

        JsonObject proxy_settings;
        proxy_settings.set("server"sv, MUST(proxy.host.contains(':') ? String::formatted("[{}]:{}", proxy.host, proxy.port) : String::formatted("{}:{}", proxy.host, proxy.port)));
        proxy_settings.set("resolvesAllHostnames"sv, resolves_hostnames(proxy_configuration.http_proxy()) && resolves_hostnames(proxy_configuration.https_proxy()));
        dns_settings.set("proxy"sv, move(proxy_settings));
    }

    settings.set(DNS_SETTINGS_KEY, move(dns_settings));

    JsonObject config_variables;
    for (auto const& variable : config_variable_definitions())
        config_variables.set(variable.name, m_config_variables[static_cast<size_t>(variable.id)]);
    settings.set(CONFIG_VARIABLES_KEY, move(config_variables));

    JsonArray new_tab_favorites;
    for (auto const& favorite : m_new_tab_favorites) {
        JsonObject object;
        object.set("url"sv, favorite.url);
        object.set("title"sv, favorite.title);
        new_tab_favorites.must_append(move(object));
    }
    settings.set(NEW_TAB_FAVORITES_KEY, move(new_tab_favorites));
    settings.set(NEW_TAB_PREFERENCES_KEY, m_new_tab_preferences);
    settings.set(BLOCKED_REQUESTS_TOTAL_KEY, m_blocked_requests_total);

    JsonArray banking_sites;
    for (auto const& site : m_banking_sites)
        banking_sites.must_append(site);
    settings.set(BANKING_SITES_KEY, move(banking_sites));
    settings.set(BANKING_WINDOW_HINT_KEY, m_banking_window_hint);
    settings.set(UNLOCK_WITH_SYSTEM_KEY, m_unlock_with_system);
    settings.set(MASTER_PASSWORD_OFFERED_KEY, m_master_password_offered);
    settings.set(FINGERPRINTING_PROTECTION_KEY, m_fingerprinting_protection);
    settings.set(WEBRTC_RELAY_ONLY_KEY, m_webrtc_relay_only);
    settings.set(SERVICE_WORKERS_KEY, m_service_workers_enabled);
    settings.set(IDENTIFY_AS_LADYBIRD_KEY, m_identifies_as_ladybird);
    JsonObject downloads;
    downloads.set(DOWNLOAD_DIRECTORY_KEY, m_download_directory);
    downloads.set(ASK_WHERE_TO_SAVE_KEY, m_ask_where_to_save_downloads);
    settings.set(DOWNLOADS_KEY, move(downloads));
    settings.set(CLEAR_ON_EXIT_KEY, clear_on_exit_to_json(m_clear_on_exit));
    settings.set(PASSWORD_LEAK_CHECK_KEY, m_password_leak_check);
    settings.set(OFFER_LOGINS_IN_PRIVATE_WINDOWS_KEY, m_offer_logins_in_private_windows);
    JsonArray banking_window_hint_dismissed;
    for (auto const& domain : m_banking_window_hint_dismissed)
        banking_window_hint_dismissed.must_append(domain);
    settings.set(BANKING_WINDOW_HINT_DISMISSED_KEY, move(banking_window_hint_dismissed));

    JsonArray applied_migrations;
    for (auto const& migration : m_applied_migrations)
        applied_migrations.must_append(migration);
    settings.set(APPLIED_MIGRATIONS_KEY, move(applied_migrations));

    return settings;
}

ErrorOr<void> Settings::complete_first_run()
{
    auto was_complete = m_first_run_complete;
    m_first_run_complete = true;
    auto result = write_json_file(m_settings_path, serialize_json());
    if (result.is_error()) {
        m_first_run_complete = was_complete;
        return result.release_error();
    }
    return {};
}

WindowSettings Settings::parse_window_settings(JsonValue const& settings)
{
    if (!settings.is_object())
        return {};

    WindowSettings window_settings;

    if (auto position = settings.as_object().get_object(WINDOW_POSITION_KEY); position.has_value()) {
        auto x = position->get_integer<i32>(WINDOW_X_KEY);
        auto y = position->get_integer<i32>(WINDOW_Y_KEY);
        if (x.has_value() && y.has_value())
            window_settings.position = Gfx::IntPoint { *x, *y };
    }

    if (auto size = settings.as_object().get_object(WINDOW_SIZE_KEY); size.has_value()) {
        auto width = size->get_integer<i32>(WINDOW_WIDTH_KEY);
        auto height = size->get_integer<i32>(WINDOW_HEIGHT_KEY);
        if (width.has_value() && height.has_value() && *width > 0 && *height > 0)
            window_settings.size = Gfx::IntSize { *width, *height };
    }

    if (auto maximized = settings.as_object().get_bool(WINDOW_MAXIMIZED_KEY); maximized.has_value())
        window_settings.maximized = *maximized;

    return window_settings;
}

void Settings::set_window_settings(WindowSettings window_settings)
{
    m_window_settings = move(window_settings);
    persist_settings();
}

URL::URL const& Settings::default_new_tab_page_url()
{
    return URL::about_newtab();
}

void Settings::set_new_tab_page_url(URL::URL new_tab_page_url)
{
    m_new_tab_page_url = move(new_tab_page_url);
    persist_settings();

    for (auto& observer : m_observers)
        observer.new_tab_page_url_changed();
}

String const& Settings::default_time_zone()
{
    static auto const time_zone = "Europe/Berlin"_string;
    return time_zone;
}

void Settings::set_time_zone(String time_zone)
{
    if (!is_valid_time_zone(time_zone))
        return;

    m_time_zone = move(time_zone);
    persist_settings();

    for (auto& observer : m_observers)
        observer.time_zone_changed();
}

void Settings::set_restore_previous_session(bool restore_previous_session)
{
    m_restore_previous_session = restore_previous_session;
    persist_settings();

    for (auto& observer : m_observers)
        observer.restore_previous_session_changed();
}

void Settings::add_new_tab_favorite(NewTabFavorite favorite)
{
    if (favorite.url.is_empty() || m_new_tab_favorites.size() >= maximum_new_tab_favorites || any_of(m_new_tab_favorites, [&](auto const& existing) { return existing.url == favorite.url; }))
        return;
    m_new_tab_favorites.append(move(favorite));
    persist_settings();
}

void Settings::move_new_tab_favorite(StringView url, size_t index)
{
    auto from = m_new_tab_favorites.find_first_index_if([&](auto const& favorite) { return favorite.url == url; });
    if (!from.has_value())
        return;
    index = min(index, m_new_tab_favorites.size() - 1);
    if (*from == index)
        return;
    auto favorite = m_new_tab_favorites.take(*from);
    m_new_tab_favorites.insert(index, move(favorite));
    persist_settings();
}

void Settings::edit_new_tab_favorite(StringView old_url, NewTabFavorite favorite)
{
    auto index = m_new_tab_favorites.find_first_index_if([&](auto const& existing) { return existing.url == old_url; });
    if (!index.has_value() || favorite.url.is_empty())
        return;
    if (favorite.url != old_url && any_of(m_new_tab_favorites, [&](auto const& existing) { return existing.url == favorite.url; }))
        return;
    m_new_tab_favorites[*index] = move(favorite);
    persist_settings();
}

void Settings::remove_new_tab_favorite(StringView url)
{
    if (m_new_tab_favorites.remove_first_matching([&](auto const& favorite) { return favorite.url == url; }))
        persist_settings();
}

void Settings::set_new_tab_preferences(JsonObject preferences)
{
    m_new_tab_preferences = move(preferences);
    persist_settings();
}

void Settings::add_blocked_requests(u64 count)
{
    if (count == 0)
        return;
    m_blocked_requests_total += count;
    persist_settings();
}

bool Settings::is_banking_url(URL::URL const& url) const
{
    if (url.scheme() != "https"sv || !url.host().has_value() || is_search_engine_page(url, m_custom_search_engines))
        return false;
    auto origin = url.origin().serialize();
    auto domain = url.host()->registrable_domain();
    return any_of(m_banking_sites, [&](auto const& entry) {
        if (entry.starts_with_bytes("https://"sv))
            return entry == origin;
        return domain.has_value() && entry == *domain;
    });
}

void Settings::add_banking_site(String site)
{
    if (site.is_empty() || m_banking_sites.contains_slow(site) || is_search_engine_site_entry(site))
        return;
    m_banking_sites.append(move(site));
    persist_settings();
}

void Settings::notify_secrets_lock_changed()
{
    for (auto& observer : m_observers)
        observer.secrets_locked_or_unlocked();
}

void Settings::set_unlock_with_system(bool enabled)
{
    m_unlock_with_system = enabled;
    persist_settings();
}

void Settings::set_master_password_offered(bool offered)
{
    m_master_password_offered = offered;
    persist_settings();
}

void Settings::set_fingerprinting_protection(bool enabled)
{
    m_fingerprinting_protection = enabled;
    persist_settings();
}

void Settings::set_webrtc_relay_only(bool enabled)
{
    m_webrtc_relay_only = enabled;
    persist_settings();
}

void Settings::set_service_workers_enabled(bool enabled)
{
    m_service_workers_enabled = enabled;
    persist_settings();
}

void Settings::set_identifies_as_ladybird(bool identifies)
{
    m_identifies_as_ladybird = identifies;
    persist_settings();
}

void Settings::set_download_directory(String directory)
{
    if (m_download_directory == directory)
        return;
    m_download_directory = move(directory);
    persist_settings();
}

void Settings::set_asks_where_to_save_downloads(bool asks)
{
    if (m_ask_where_to_save_downloads == asks)
        return;
    m_ask_where_to_save_downloads = asks;
    persist_settings();
}

void Settings::set_password_leak_check(bool enabled)
{
    m_password_leak_check = enabled;
    persist_settings();
}

void Settings::set_offer_logins_in_private_windows(bool offers)
{
    if (offers == m_offer_logins_in_private_windows)
        return;
    m_offer_logins_in_private_windows = offers;
    persist_settings();
}

bool ClearOnExitSettings::deletes_site_data_of(StringView site) const
{
    auto covers = [&](Vector<String> const& sites) {
        return any_of(sites, [&](String const& entry) {
            auto domain = entry.bytes_as_string_view();
            return site == domain || (site.length() > domain.length() && site.ends_with(domain) && site[site.length() - domain.length() - 1] == '.');
        });
    };
    if (covers(delete_sites))
        return true;
    return site_data && !covers(keep_sites);
}

void Settings::set_clear_on_exit(ClearOnExitSettings clear_on_exit)
{
    m_clear_on_exit = clear_on_exit_from_json(clear_on_exit_to_json(clear_on_exit));
    persist_settings();
    for (auto& observer : m_observers)
        observer.clear_on_exit_changed();
}

Settings::SiteClearOnExit Settings::site_clear_on_exit(StringView site) const
{
    auto domain = clear_on_exit_site(site);
    if (!domain.has_value())
        return SiteClearOnExit::Default;
    if (m_clear_on_exit.delete_sites.contains_slow(*domain))
        return SiteClearOnExit::Delete;
    if (m_clear_on_exit.keep_sites.contains_slow(*domain))
        return SiteClearOnExit::Keep;
    return SiteClearOnExit::Default;
}

void Settings::set_site_clear_on_exit(StringView site, SiteClearOnExit choice)
{
    auto domain = clear_on_exit_site(site);
    if (!domain.has_value())
        return;
    m_clear_on_exit.delete_sites.remove_all_matching([&](auto const& entry) { return entry == *domain; });
    m_clear_on_exit.keep_sites.remove_all_matching([&](auto const& entry) { return entry == *domain; });
    auto& list = choice == SiteClearOnExit::Delete ? m_clear_on_exit.delete_sites : m_clear_on_exit.keep_sites;
    if (choice != SiteClearOnExit::Default && list.size() < max_clear_on_exit_sites)
        list.append(domain.release_value());
    persist_settings();
    for (auto& observer : m_observers)
        observer.clear_on_exit_changed();
}

void Settings::set_banking_window_hint(bool enabled)
{
    m_banking_window_hint = enabled;
    // Turning the hint on again asks on every bank once more.
    if (enabled)
        m_banking_window_hint_dismissed.clear();
    persist_settings();
}

void Settings::dismiss_banking_window_hint(String domain)
{
    if (domain.is_empty() || m_banking_window_hint_dismissed.contains_slow(domain))
        return;
    m_banking_window_hint_dismissed.append(move(domain));
    persist_settings();
}

void Settings::remove_banking_site(StringView site)
{
    if (!m_banking_sites.remove_first_matching([&](auto const& existing) { return existing == site; }))
        return;
    persist_settings();
}

Vector<String> Settings::parse_json_languages(JsonValue const& languages)
{
    if (!languages.is_array())
        return Web::default_preferred_languages();

    Vector<String> parsed_languages;
    parsed_languages.ensure_capacity(languages.as_array().size());

    languages.as_array().for_each([&](JsonValue const& language) {
        if (language.is_string() && Unicode::is_locale_available(language.as_string()))
            parsed_languages.append(language.as_string());
    });

    if (parsed_languages.is_empty())
        return Web::default_preferred_languages();

    return parsed_languages;
}

void Settings::set_languages(Vector<String> languages)
{
    m_languages = move(languages);
    persist_settings();

    for (auto& observer : m_observers)
        observer.languages_changed();
}

void Settings::set_translation_prefers_higher_quality(bool translation_prefers_higher_quality)
{
    m_translation_prefers_higher_quality = translation_prefers_higher_quality;
    persist_settings();
}

Appearance Settings::parse_appearance(JsonValue const& settings)
{
    if (!settings.is_object())
        return {};

    Appearance appearance;

    if (auto show_menu_bar = settings.as_object().get_bool(SHOW_MENU_BAR_KEY); show_menu_bar.has_value())
        appearance.show_menu_bar = *show_menu_bar;
    if (auto show_home_button = settings.as_object().get_bool(SHOW_HOME_BUTTON_KEY); show_home_button.has_value())
        appearance.show_home_button = *show_home_button;
    // NB: Only a web page or a page of the browser can be the home page.
    if (auto home_page = settings.as_object().get_string(HOME_PAGE_KEY); home_page.has_value() && !home_page->is_empty()) {
        if (auto url = URL::Parser::basic_parse(*home_page); url.has_value() && url->scheme().is_one_of("http"sv, "https"sv, "about"sv))
            appearance.home_page = url.release_value();
    }
    if (auto show_bookmarks_bar = settings.as_object().get_string(SHOW_BOOKMARKS_BAR_KEY); show_bookmarks_bar.has_value()) {
        if (auto parsed = bookmarks_bar_position_from_string(*show_bookmarks_bar); parsed.has_value())
            appearance.show_bookmarks_bar = *parsed;
    }
    if (auto interface_theme = settings.as_object().get_string(INTERFACE_THEME_KEY); interface_theme.has_value()) {
        if (auto parsed = theme_preference_from_string(*interface_theme); parsed.has_value())
            appearance.interface_theme = *parsed;
    }
    if (auto website_color_scheme = settings.as_object().get_string(WEBSITE_COLOR_SCHEME_KEY); website_color_scheme.has_value()) {
        if (auto parsed = theme_preference_from_string(*website_color_scheme); parsed.has_value())
            appearance.website_color_scheme = *parsed;
    }
    if (auto color_theme = settings.as_object().get_string(COLOR_THEME_KEY); color_theme.has_value()) {
        if (auto parsed = color_theme_from_string(*color_theme); parsed.has_value())
            appearance.color_theme = *parsed;
    }

    return appearance;
}

void Settings::set_appearance(Appearance appearance)
{
    m_appearance = appearance;
    persist_settings();

    for (auto& observer : m_observers)
        observer.appearance_changed();
}

void Settings::set_font_settings(FontSettings font_settings)
{
    if (m_font_settings == font_settings)
        return;
    m_font_settings = move(font_settings);
    persist_settings();

    for (auto& observer : m_observers)
        observer.font_settings_changed();
}

ContentSettings Settings::parse_content_settings(JsonValue const& settings)
{
    if (!settings.is_object())
        return {};

    ContentSettings content_settings;

    if (auto default_zoom_level_factor = settings.as_object().get_double_with_precision_loss(DEFAULT_ZOOM_LEVEL_FACTOR_KEY); default_zoom_level_factor.has_value())
        content_settings.default_zoom_level_factor = *default_zoom_level_factor;
    if (auto zoom_per_host = settings.as_object().get_object(ZOOM_PER_HOST_KEY); zoom_per_host.has_value()) {
        zoom_per_host->for_each_member([&](auto const& host, JsonValue const& value) {
            if (auto zoom_level = value.get_double_with_precision_loss(); zoom_level.has_value())
                content_settings.zoom_per_host.set(host, *zoom_level);
        });
    }
    if (auto enable_force_dark = settings.as_object().get_bool(ENABLE_FORCE_DARK_KEY); enable_force_dark.has_value())
        content_settings.enable_force_dark = *enable_force_dark;

    if (auto per_host = settings.as_object().get_object(FORCE_DARK_PER_HOST_KEY); per_host.has_value()) {
        per_host->for_each_member([&](auto const& host, JsonValue const& value) {
            if (!host.is_empty() && value.is_bool())
                content_settings.force_dark_per_host.set(host, value.as_bool());
        });
    }
    auto parse_per_host = [&](StringView key, HashMap<String, bool>& per_host) {
        if (auto object = settings.as_object().get_object(key); object.has_value()) {
            object->for_each_member([&](auto const& host, JsonValue const& value) {
                if (!host.is_empty() && value.is_bool())
                    per_host.set(host, value.as_bool());
            });
        }
    };
    parse_per_host(JAVASCRIPT_PER_HOST_KEY, content_settings.javascript_per_host);
    parse_per_host(COOKIES_PER_HOST_KEY, content_settings.cookies_per_host);
    parse_per_host(POP_UPS_PER_HOST_KEY, content_settings.pop_ups_per_host);
    if (auto block_pop_ups = settings.as_object().get_bool(BLOCK_POP_UPS_KEY); block_pop_ups.has_value())
        content_settings.block_pop_ups = *block_pop_ups;
    if (auto push_messages = settings.as_object().get_bool(PUSH_MESSAGES_KEY); push_messages.has_value())
        content_settings.push_messages_enabled = *push_messages;

    if (auto sites = settings.as_object().get_object(TRUSTED_INSECURE_SITES_KEY); sites.has_value()) {
        sites->for_each_member([&](auto const& site, JsonValue const& value) {
            if (!site.is_empty() && value.is_bool() && value.as_bool())
                content_settings.trusted_insecure_sites.set(site, true);
        });
    }

    if (auto certificates = settings.as_object().get_object(TRUSTED_CERTIFICATES_KEY); certificates.has_value()) {
        certificates->for_each_member([&](auto const& site, JsonValue const& value) {
            if (!site.is_empty() && value.is_string() && !value.as_string().is_empty())
                content_settings.trusted_certificates.set(site, value.as_string());
        });
    }

    return content_settings;
}

void Settings::set_content_settings(ContentSettings content_settings)
{
    m_content_settings = move(content_settings);
    persist_settings();

    for (auto& observer : m_observers)
        observer.content_settings_changed();
}

bool Settings::force_dark_for_host(StringView host) const
{
    if (host.is_empty())
        return m_content_settings.enable_force_dark;
    return m_content_settings.force_dark_per_host.get(host).value_or(m_content_settings.enable_force_dark);
}

void Settings::set_force_dark_for_host(String const& host, bool enabled)
{
    if (host.is_empty() || m_content_settings.force_dark_per_host.get(host) == enabled)
        return;
    m_content_settings.force_dark_per_host.set(host, enabled);
    persist_settings();
    for (auto& observer : m_observers)
        observer.content_settings_changed();
}

void Settings::set_host_permission(HostSetting setting, String const& host, bool allowed)
{
    auto* per_host = setting == HostSetting::JavaScript ? &m_content_settings.javascript_per_host
        : setting == HostSetting::Cookies              ? &m_content_settings.cookies_per_host
        : setting == HostSetting::PopUps               ? &m_content_settings.pop_ups_per_host
                                                       : nullptr;
    if (!per_host || host.is_empty() || per_host->get(host) == allowed)
        return;
    per_host->set(host, allowed);
    persist_settings();
    for (auto& observer : m_observers)
        observer.content_settings_changed();
}

// NB: A host's choice holds for the hosts below it too, as the cookies of a site go to its subdomains.
bool Settings::cookies_allowed_for_host(StringView host) const
{
    while (!host.is_empty()) {
        if (auto allowed = m_content_settings.cookies_per_host.get(host); allowed.has_value())
            return *allowed;
        auto dot = host.find('.');
        if (!dot.has_value())
            break;
        host = host.substring_view(*dot + 1);
    }
    return true;
}

String Settings::site_key(StringView host, u16 port)
{
    return MUST(String::formatted("{}:{}", host, port));
}

bool Settings::is_insecure_site_trusted(StringView site) const
{
    return m_content_settings.trusted_insecure_sites.get(site).value_or(false);
}

void Settings::set_insecure_site_trusted(String const& site, bool trusted)
{
    if (site.is_empty() || is_insecure_site_trusted(site) == trusted)
        return;
    if (trusted)
        m_content_settings.trusted_insecure_sites.set(site, true);
    else
        m_content_settings.trusted_insecure_sites.remove(site);
    persist_settings();
    for (auto& observer : m_observers)
        observer.content_settings_changed();
}

Optional<String> Settings::permanently_trusted_certificate(StringView site) const
{
    return m_content_settings.trusted_certificates.get(site).copy();
}

void Settings::set_permanently_trusted_certificate(String const& site, Optional<String> fingerprint)
{
    if (site.is_empty() || permanently_trusted_certificate(site) == fingerprint)
        return;
    if (fingerprint.has_value() && !fingerprint->is_empty())
        m_content_settings.trusted_certificates.set(site, fingerprint.release_value());
    else
        m_content_settings.trusted_certificates.remove(site);
    persist_settings();
    for (auto& observer : m_observers)
        observer.content_settings_changed();
}

void Settings::reset_host_setting(HostSetting setting, Optional<StringView> host)
{
    auto reset = [&](auto& overrides) {
        if (host.has_value())
            return overrides.remove(*host);
        if (overrides.is_empty())
            return false;
        overrides.clear();
        return true;
    };

    auto changed = [&]() {
        switch (setting) {
        case HostSetting::Zoom:
            return reset(m_content_settings.zoom_per_host);
        case HostSetting::ForceDark:
            return reset(m_content_settings.force_dark_per_host);
        case HostSetting::JavaScript:
            return reset(m_content_settings.javascript_per_host);
        case HostSetting::Cookies:
            return reset(m_content_settings.cookies_per_host);
        case HostSetting::PopUps:
            return reset(m_content_settings.pop_ups_per_host);
        }
        VERIFY_NOT_REACHED();
    }();
    if (!changed)
        return;

    persist_settings();

    for (auto& observer : m_observers)
        observer.content_settings_changed();
}

double Settings::zoom_for_host(StringView host) const
{
    auto default_zoom_level_factor = m_content_settings.default_zoom_level_factor;
    if (host.is_empty())
        return default_zoom_level_factor;
    return m_content_settings.zoom_per_host.get(host).value_or(default_zoom_level_factor);
}

void Settings::set_zoom_for_host(String const& host, double zoom_level)
{
    if (host.is_empty())
        return;

    if (zoom_level == m_content_settings.default_zoom_level_factor) {
        if (!m_content_settings.zoom_per_host.remove(host))
            return;
    } else {
        if (m_content_settings.zoom_per_host.get(host) == zoom_level)
            return;
        m_content_settings.zoom_per_host.set(host, zoom_level);
    }

    persist_settings();

    for (auto& observer : m_observers)
        observer.content_settings_changed();
}

static void sort_keep_active_sites(Vector<String>& sites)
{
    quick_sort(sites, [](auto const& a, auto const& b) { return a.bytes_as_string_view() < b.bytes_as_string_view(); });
}

TabSettings Settings::parse_tab_settings(JsonValue const& settings)
{
    if (!settings.is_object())
        return {};

    TabSettings tab_settings;

    if (auto vertical_tabs_enabled = settings.as_object().get_bool(VERTICAL_TABS_ENABLED_KEY); vertical_tabs_enabled.has_value())
        tab_settings.vertical_tabs_enabled = *vertical_tabs_enabled;
    if (auto vertical_tabs_expanded = settings.as_object().get_bool(VERTICAL_TABS_EXPANDED_KEY); vertical_tabs_expanded.has_value())
        tab_settings.vertical_tabs_expanded = *vertical_tabs_expanded;
    if (auto vertical_tabs_expand_on_hover = settings.as_object().get_bool(VERTICAL_TABS_EXPAND_ON_HOVER_KEY); vertical_tabs_expand_on_hover.has_value())
        tab_settings.vertical_tabs_expand_on_hover = *vertical_tabs_expand_on_hover;
    if (auto vertical_tabs_position = settings.as_object().get_string(VERTICAL_TABS_POSITION_KEY); vertical_tabs_position.has_value()) {
        if (auto parsed_position = vertical_tabs_position_from_string(*vertical_tabs_position); parsed_position.has_value())
            tab_settings.vertical_tabs_position = *parsed_position;
    }
    if (auto vertical_tabs_expanded_width = settings.as_object().get_integer<u16>(VERTICAL_TABS_EXPANDED_WIDTH_KEY); vertical_tabs_expanded_width.has_value())
        tab_settings.vertical_tabs_expanded_width = *vertical_tabs_expanded_width;
    if (auto everything_in_sidebar = settings.as_object().get_bool(EVERYTHING_IN_SIDEBAR_KEY); everything_in_sidebar.has_value())
        tab_settings.everything_in_sidebar = *everything_in_sidebar;
    if (auto minutes = settings.as_object().get_integer<u32>(DISCARD_HIDDEN_TABS_AFTER_MINUTES_KEY); minutes.has_value())
        tab_settings.memory_saver_mode = memory_saver_mode_from_minutes(*minutes);
    if (auto mode = settings.as_object().get_string(MEMORY_SAVER_MODE_KEY); mode.has_value()) {
        if (auto parsed_mode = memory_saver_mode_from_string(*mode); parsed_mode.has_value())
            tab_settings.memory_saver_mode = *parsed_mode;
    }
    tab_settings.discard_hidden_tabs_after_minutes = memory_saver_minutes_until_discarded(tab_settings.memory_saver_mode);
    if (auto tab_processes = settings.as_object().get_string(TAB_PROCESSES_KEY); tab_processes.has_value()) {
        if (auto parsed_tab_processes = tab_processes_from_string(*tab_processes); parsed_tab_processes.has_value())
            tab_settings.tab_processes = *parsed_tab_processes;
    }
    if (auto sites = settings.as_object().get_array(KEEP_ACTIVE_SITES_KEY); sites.has_value()) {
        for (auto const& site : sites->values()) {
            if (tab_settings.keep_active_sites.size() >= max_keep_active_sites)
                break;
            if (!site.is_string())
                continue;
            auto host = Web::canonical_content_blocking_host(site.as_string());
            if (host.has_value() && !tab_settings.keep_active_sites.contains_slow(*host))
                tab_settings.keep_active_sites.append(host.release_value());
        }
        sort_keep_active_sites(tab_settings.keep_active_sites);
    }

    return tab_settings;
}

bool Settings::is_kept_active(URL::URL const& url) const
{
    if (m_tab_settings.keep_active_sites.is_empty())
        return false;
    auto host = Web::content_blocking_site(url);
    if (!host.has_value())
        return false;
    // NB: A site covers its subdomains, so mail.example.com stays loaded for example.com, but notexample.com does not.
    auto host_view = host->bytes_as_string_view();
    return any_of(m_tab_settings.keep_active_sites, [&](auto const& site) {
        auto site_view = site.bytes_as_string_view();
        if (host_view == site_view)
            return true;
        return host_view.length() > site_view.length() && host_view.ends_with(site_view) && host_view[host_view.length() - site_view.length() - 1] == '.';
    });
}

ErrorOr<void> Settings::set_site_kept_active(StringView site, bool keep_active)
{
    auto host = Web::canonical_content_blocking_host(site);
    if (!host.has_value())
        return Error::from_string_literal("Invalid site hostname");

    auto& sites = m_tab_settings.keep_active_sites;
    if (keep_active) {
        if (sites.contains_slow(*host))
            return {};
        if (sites.size() >= max_keep_active_sites)
            return Error::from_string_literal("Too many sites");
        sites.append(host.release_value());
        sort_keep_active_sites(sites);
    } else if (!sites.remove_first_matching([&](auto const& existing) { return existing == *host; })) {
        return {};
    }

    persist_settings();
    for (auto& observer : m_observers)
        observer.tab_settings_changed();
    return {};
}

void Settings::set_tab_settings(TabSettings tab_settings)
{
    m_tab_settings = tab_settings;
    persist_settings();

    for (auto& observer : m_observers)
        observer.tab_settings_changed();
}

BrowsingBehavior Settings::parse_browsing_behavior(JsonValue const& settings)
{
    if (!settings.is_object())
        return {};

    BrowsingBehavior browsing_behavior;

    if (auto enable_autoscroll = settings.as_object().get_bool(ENABLE_AUTOSCROLL_KEY); enable_autoscroll.has_value())
        browsing_behavior.enable_autoscroll = *enable_autoscroll;
    if (auto enable_primary_paste = settings.as_object().get_bool(ENABLE_PRIMARY_PASTE_KEY); enable_primary_paste.has_value())
        browsing_behavior.enable_primary_paste = *enable_primary_paste;

    return browsing_behavior;
}

BrowsingBehavior Settings::browsing_behavior() const
{
    auto browsing_behavior = m_browsing_behavior;

    // Override browsing behaviors depending on what the system supports. We do this here, rather than persisting the
    // setting override, so that we don't persist unsupported behavior when headless mode is used.
    browsing_behavior.enable_primary_paste &= Application::the().supports_clipboard_type(Application::ClipboardType::Selection);

    return browsing_behavior;
}

void Settings::set_browsing_behavior(BrowsingBehavior browsing_behavior)
{
    m_browsing_behavior = browsing_behavior;
    persist_settings();

    for (auto& observer : m_observers)
        observer.browsing_behavior_changed();
}

void Settings::set_search_engine_settings(SearchEngineSettings search_engine_settings)
{
    m_search_engine_settings = move(search_engine_settings);

    persist_settings();

    for (auto& observer : m_observers)
        observer.search_engine_settings_changed();
}

Optional<SearchEngine> Settings::parse_custom_search_engine(JsonValue const& search_engine)
{

    auto validate_url = [](StringView url) {
        if (!url.contains("%s"sv))
            return false;

        auto parsed_url = URL::Parser::basic_parse(url);
        if (!parsed_url.has_value())
            return false;
        if (!parsed_url->scheme().is_one_of("http"sv, "https"sv))
            return false;

        return true;
    };

    if (!search_engine.is_object())
        return {};

    auto name = search_engine.as_object().get_string(SEARCH_ENGINE_NAME_KEY);
    if (!name.has_value())
        return {};

    auto url = search_engine.as_object().get_string(SEARCH_ENGINE_URL_KEY);
    if (!url.has_value() || !validate_url(*url))
        return {};

    auto suggestions_url = search_engine.as_object().get_string(SEARCH_SUGGESTIONS_URL_KEY).map([&](auto value) { return value; });
    if (suggestions_url.has_value() && suggestions_url->is_empty())
        suggestions_url.clear();
    if (suggestions_url.has_value() && !validate_url(*suggestions_url))
        return {};

    return SearchEngine {
        .name = name.release_value(),
        .query_url = url.release_value(),
        .suggestions_url = move(suggestions_url),
    };
}

void Settings::add_custom_search_engine(SearchEngine search_engine)
{
    if (find_search_engine_by_name(search_engine.name).has_value())
        return;

    m_custom_search_engines.append(move(search_engine));
    persist_settings();

    for (auto& observer : m_observers)
        observer.search_engine_settings_changed();
}

void Settings::remove_custom_search_engine(SearchEngine const& search_engine)
{
    auto reset_default_search_engine = m_search_engine_settings.engine.has_value() && m_search_engine_settings.engine->name == search_engine.name;
    if (reset_default_search_engine)
        m_search_engine_settings.engine.clear();

    m_custom_search_engines.remove_all_matching([&](auto const& engine) {
        return engine.name == search_engine.name;
    });

    persist_settings();

    for (auto& observer : m_observers)
        observer.search_engine_settings_changed();
}

Optional<SearchEngine> Settings::find_search_engine_by_name(StringView name) const
{
    auto comparator = [&](auto const& engine) { return engine.name == name; };

    if (auto result = find_value(builtin_search_engines(), comparator); result.has_value())
        return result.copy();
    if (auto result = find_value(m_custom_search_engines, comparator); result.has_value())
        return result.copy();

    return {};
}

void Settings::set_autoplay_policy(Web::HTML::AutoplayPolicy policy)
{
    m_autoplay.policy = policy;
    persist_settings();

    for (auto& observer : m_observers)
        observer.autoplay_settings_changed();
}

void Settings::add_autoplay_site_filter(String const& site_filter, Web::HTML::AutoplayPolicy policy)
{
    auto trimmed_site_filter = MUST(site_filter.trim_whitespace());
    if (trimmed_site_filter.is_empty())
        return;

    m_autoplay.site_filters.set(move(trimmed_site_filter), policy);
    persist_settings();

    for (auto& observer : m_observers)
        observer.autoplay_settings_changed();
}

void Settings::remove_autoplay_site_filter(String const& site_filter)
{
    m_autoplay.site_filters.remove(site_filter);
    persist_settings();

    for (auto& observer : m_observers)
        observer.autoplay_settings_changed();
}

void Settings::remove_all_autoplay_site_filters()
{
    m_autoplay.site_filters.clear();
    persist_settings();

    for (auto& observer : m_observers)
        observer.autoplay_settings_changed();
}

PermissionPolicy Settings::permission_policy(Web::Permissions::PermissionName name) const
{
    return m_permission_policies.get(name).value_or(PermissionPolicy::Ask);
}

void Settings::set_permission_policy(Web::Permissions::PermissionName name, PermissionPolicy policy)
{
    if (permission_policy(name) == policy)
        return;

    m_permission_policies.set(name, policy);
    persist_settings();

    for (auto& observer : m_observers)
        observer.permission_settings_changed(name);
}

HTTP::DiskCacheSettings Settings::disk_cache_settings() const
{
    return { .maximum_size = config_variable_as_integer<u64>(ConfigVariableID::MaximumDiskCacheSize) * MiB };
}

void Settings::set_blocks_pop_ups(bool blocks)
{
    if (m_content_settings.block_pop_ups == blocks)
        return;
    m_content_settings.block_pop_ups = blocks;
    persist_settings();
    for (auto& observer : m_observers)
        observer.content_settings_changed();
}

void Settings::set_push_messages_enabled(bool enabled)
{
    if (m_content_settings.push_messages_enabled == enabled)
        return;
    m_content_settings.push_messages_enabled = enabled;
    persist_settings();
    for (auto& observer : m_observers)
        observer.content_settings_changed();
}

bool Settings::blocks_pop_ups_for_host(String const& host) const
{
    if (!host.is_empty()) {
        if (auto allowed = m_content_settings.pop_ups_per_host.get(host); allowed.has_value())
            return !*allowed;
    }
    return m_content_settings.block_pop_ups;
}

void Settings::set_global_privacy_control(GlobalPrivacyControl global_privacy_control)
{
    m_global_privacy_control = global_privacy_control;
    persist_settings();

    for (auto& observer : m_observers)
        observer.global_privacy_control_changed();
}

void Settings::set_crash_report_sending(CrashReportSending crash_report_sending)
{
    m_crash_report_sending = crash_report_sending;
    persist_settings();

    for (auto& observer : m_observers)
        observer.crash_report_sending_changed();
}

DNSSettings Settings::parse_dns_settings(JsonValue const& dns_settings)
{
    if (!dns_settings.is_object())
        return SystemDNS {};

    auto const& dns_settings_object = dns_settings.as_object();

    if (auto mode = dns_settings_object.get_string("mode"sv); mode.has_value()) {
        if (*mode == "system"sv)
            return SystemDNS {};

        if (*mode == "custom"sv) {
            auto server = dns_settings_object.get_string("server"sv);
            auto port = dns_settings_object.get_u16("port"sv);
            auto type = dns_settings_object.get_string("type"sv);
            auto validate_dnssec_locally = dns_settings_object.get_bool("dnssec"sv);

            if (server.has_value() && port.has_value() && type.has_value()) {
                if (*type == "tls"sv)
                    return DNSOverTLS { .server_address = server->to_byte_string(), .port = *port, .validate_dnssec_locally = validate_dnssec_locally.value_or(false) };
                if (*type == "udp"sv)
                    return DNSOverUDP { .server_address = server->to_byte_string(), .port = *port, .validate_dnssec_locally = validate_dnssec_locally.value_or(false) };
                if (*type == "https"sv) {
                    // NB: The path goes into the request line, so it is a plain absolute path, nothing that could end it.
                    auto path = dns_settings_object.get_string("path"sv).value_or("/dns-query"_string).to_byte_string();
                    auto path_is_plain = path.starts_with('/') && all_of(path, [](char c) { return c > ' ' && c < 127; });
                    if (path_is_plain && !server->is_empty())
                        return DNSOverHTTPS { .server_address = server->to_byte_string(), .port = *port, .path = move(path), .validate_dnssec_locally = validate_dnssec_locally.value_or(false) };
                }
            }
        }
    }

    dbgln("Invalid DNS settings in parse_dns_settings, falling back to system DNS");
    return SystemDNS {};
}

void Settings::set_background_networking_enabled(bool enabled)
{
    if (m_background_networking_enabled == enabled)
        return;

    m_background_networking_enabled = enabled;
    persist_settings();

    for (auto& observer : m_observers)
        observer.background_networking_settings_changed();
}

void Settings::set_filter_list_updates_enabled(bool enabled)
{
    if (m_filter_list_updates_enabled == enabled)
        return;

    m_filter_list_updates_enabled = enabled;
    persist_settings();

    for (auto& observer : m_observers)
        observer.background_networking_settings_changed();
}

void Settings::notify_extensions_changed()
{
    for (auto& observer : m_observers)
        observer.extensions_changed();
}

void Settings::set_extension_updates_enabled(bool enabled)
{
    if (m_extension_updates_enabled == enabled)
        return;

    m_extension_updates_enabled = enabled;
    persist_settings();

    for (auto& observer : m_observers)
        observer.background_networking_settings_changed();
}

#if defined(LADYBIRD_HAS_UPDATE_CHECK)
void Settings::set_update_checks_enabled(bool enabled)
{
    if (m_update_checks_enabled == enabled)
        return;

    m_update_checks_enabled = enabled;
    persist_settings();

    for (auto& observer : m_observers)
        observer.background_networking_settings_changed();
}
#endif

Optional<ContentBlockerList const&> Settings::content_blocker_list(StringView identifier) const
{
    for (auto const& list : m_content_blocker_lists) {
        if (list.identifier == identifier)
            return list;
    }
    return {};
}

bool Settings::content_blocker_enabled_for_site(StringView site) const
{
    auto host = Web::canonical_content_blocking_host(site);
    return !host.has_value() || !m_content_blocker_disabled_sites.contains(*host);
}

ErrorOr<void> Settings::set_content_blocker_enabled_for_site(StringView site, bool enabled)
{
    auto host = Web::canonical_content_blocking_host(site);
    if (!host.has_value())
        return Error::from_string_literal("Invalid site hostname");

    auto changed = enabled
        ? m_content_blocker_disabled_sites.remove(*host)
        : m_content_blocker_disabled_sites.set(*host) == HashSetResult::InsertedNewEntry;
    if (!changed)
        return {};

    // FIXME: persist_settings should return an error so we can propagate to the UI.
    persist_settings();

    for (auto& observer : m_observers)
        observer.content_blocker_settings_changed();
    return {};
}

// An exception rule of the form @@||host^$domain=site.
static Optional<StringView> host_allowed_by_exception_rule(StringView line, StringView site)
{
    line = line.trim_whitespace();
    if (!line.starts_with("@@||"sv))
        return {};

    auto rest = line.substring_view(4);
    auto caret = rest.find("^$domain="sv);
    if (!caret.has_value() || *caret == 0)
        return {};
    if (rest.substring_view(*caret + 9) != site)
        return {};
    return rest.substring_view(0, *caret);
}

Vector<String> Settings::content_blocker_hosts_allowed_on_site(StringView site) const
{
    Vector<String> hosts;
    auto canonical_site = Web::canonical_content_blocking_host(site);
    if (!canonical_site.has_value())
        return hosts;

    m_custom_content_blocker_filters.bytes_as_string_view().for_each_split_view('\n', SplitBehavior::Nothing, [&](StringView line) {
        if (auto host = host_allowed_by_exception_rule(line, *canonical_site); host.has_value())
            hosts.append(MUST(String::from_utf8(*host)));
    });
    return hosts;
}

static bool is_valid_custom_content_blocker_filter(StringView rule)
{
    return !rule.is_empty() && !rule.contains('\n') && !rule.contains('\r') && !rule.starts_with('!');
}

ErrorOr<void> Settings::add_custom_content_blocker_filter(StringView rule)
{
    auto trimmed = TRY(String::from_utf8(rule.trim_whitespace()));
    return add_custom_content_blocker_filters({ &trimmed, 1 });
}

ErrorOr<void> Settings::add_custom_content_blocker_filters(ReadonlySpan<String> rules)
{
    Vector<StringView> new_rules;
    for (auto const& rule : rules) {
        auto trimmed = rule.bytes_as_string_view().trim_whitespace();
        if (!is_valid_custom_content_blocker_filter(trimmed))
            return Error::from_string_literal("Invalid filter");
        if (!new_rules.contains_slow(trimmed))
            new_rules.append(trimmed);
    }

    // NB: Every other line stays as the user wrote it, blank lines included.
    Vector<StringView> lines;
    m_custom_content_blocker_filters.bytes_as_string_view().for_each_split_view('\n', SplitBehavior::KeepEmpty, [&](StringView line) {
        new_rules.remove_all_matching([&](StringView rule) { return line.trim_whitespace() == rule; });
        lines.append(line);
    });
    if (new_rules.is_empty())
        return {};

    // NB: The rules go before a final empty line, which a filter list ending in a newline has.
    auto insert_at = !lines.is_empty() && lines.last().is_empty() ? lines.size() - 1 : lines.size();
    for (auto rule : new_rules)
        lines.insert(insert_at++, rule);
    set_custom_content_blocker_filters(TRY(String::join('\n', lines)));
    return {};
}

ErrorOr<void> Settings::remove_custom_content_blocker_filters(ReadonlySpan<String> rules)
{
    Vector<StringView> lines;
    bool removed = false;
    m_custom_content_blocker_filters.bytes_as_string_view().for_each_split_view('\n', SplitBehavior::KeepEmpty, [&](StringView line) {
        auto trimmed = line.trim_whitespace();
        if (!trimmed.is_empty() && any_of(rules, [&](auto const& rule) { return rule.bytes_as_string_view().trim_whitespace() == trimmed; })) {
            removed = true;
            return;
        }
        lines.append(line);
    });
    if (!removed)
        return {};
    set_custom_content_blocker_filters(TRY(String::join('\n', lines)));
    return {};
}

// A rule "a.example,b.example##selector" hides on the pages of those sites and their subdomains. Rules for every site,
// exceptions, scriptlets and HTML filters are not what "Element blockieren" writes, so they are left out.
static bool element_hiding_rule_applies_to_host(StringView line, StringView host)
{
    if (line.starts_with('!') || line.starts_with('['))
        return false;
    auto separator = line.find("##"sv);
    if (!separator.has_value() || *separator == 0)
        return false;
    auto domains = line.substring_view(0, *separator);
    auto selector = line.substring_view(*separator + 2);
    if (selector.is_empty() || selector.starts_with('+') || selector.starts_with('^'))
        return false;
    // NB: "#@#", "#?#" and "#$#" have other characters before the second "#", so they are not found as "##".
    if (domains.contains('#') || domains.contains('/') || domains.contains(' '))
        return false;

    bool applies = false;
    domains.for_each_split_view(',', SplitBehavior::Nothing, [&](StringView domain) {
        if (domain.starts_with('~'))
            return;
        if (host.equals_ignoring_ascii_case(domain)
            || (host.length() > domain.length() && host[host.length() - domain.length() - 1] == '.' && host.ends_with(domain, CaseSensitivity::CaseInsensitive)))
            applies = true;
    });
    return applies;
}

bool Settings::is_scroll_unlock_rule(StringView rule)
{
    auto separator = rule.find("##"sv);
    if (!separator.has_value())
        return false;
    auto selector = rule.substring_view(*separator + 2);
    return selector.starts_with("html:style("sv) || selector.starts_with("body:style("sv);
}

Vector<String> Settings::element_hiding_rules_for_host(StringView host) const
{
    Vector<String> rules;
    if (host.is_empty())
        return rules;
    m_custom_content_blocker_filters.bytes_as_string_view().for_each_split_view('\n', SplitBehavior::Nothing, [&](StringView line) {
        auto trimmed = line.trim_whitespace();
        if (!element_hiding_rule_applies_to_host(trimmed, host))
            return;
        auto rule = MUST(String::from_utf8(trimmed));
        if (!rules.contains_slow(rule))
            rules.append(move(rule));
    });
    return rules;
}

ErrorOr<void> Settings::set_content_blocker_host_allowed_on_site(StringView host, StringView site, bool allowed)
{
    auto canonical_host = Web::canonical_content_blocking_host(host);
    auto canonical_site = Web::canonical_content_blocking_host(site);
    if (!canonical_host.has_value() || !canonical_site.has_value())
        return Error::from_string_literal("Invalid hostname");

    // NB: Every other line stays as the user wrote it, blank lines included.
    Vector<StringView> lines;
    bool is_allowed = false;
    m_custom_content_blocker_filters.bytes_as_string_view().for_each_split_view('\n', SplitBehavior::KeepEmpty, [&](StringView line) {
        if (host_allowed_by_exception_rule(line, *canonical_site) == canonical_host->bytes_as_string_view()) {
            // NB: A rule written twice is dropped as a whole when the host is blocked again.
            if (!allowed || is_allowed)
                return;
            is_allowed = true;
        }
        lines.append(line);
    });

    auto rule = TRY(String::formatted("@@||{}^$domain={}", *canonical_host, *canonical_site));
    if (allowed && !is_allowed) {
        // NB: The rule goes before a final empty line, which a filter list ending in a newline has.
        if (!lines.is_empty() && lines.last().is_empty())
            lines.insert(lines.size() - 1, rule);
        else
            lines.append(rule);
    }

    auto new_filters = TRY(String::join('\n', lines));
    set_custom_content_blocker_filters(move(new_filters));
    return {};
}

void Settings::set_content_blocker_enabled(bool enabled)
{
    if (m_content_blocker_enabled == enabled)
        return;
    m_content_blocker_enabled = enabled;
    persist_settings();
    for (auto& observer : m_observers)
        observer.content_blocker_settings_changed();
}

void Settings::set_reject_cookie_banners(bool reject)
{
    if (m_reject_cookie_banners == reject)
        return;
    m_reject_cookie_banners = reject;
    persist_settings();
    for (auto& observer : m_observers)
        observer.content_blocker_settings_changed();
}

void Settings::set_content_blocker_list_enabled(StringView identifier, bool enabled)
{
    for (auto& list : m_content_blocker_lists) {
        if (list.identifier != identifier || list.enabled == enabled)
            continue;
        list.enabled = enabled;
        persist_settings();
        for (auto& observer : m_observers)
            observer.content_blocker_settings_changed();
        return;
    }
}

String Settings::add_content_blocker_list(String name, Optional<URL::URL> url)
{
    String identifier;
    do {
        identifier = MUST(String::formatted("list-{:016x}", get_random<u64>()));
    } while (content_blocker_list(identifier).has_value());
    m_content_blocker_lists.append({ identifier, move(name), move(url) });
    persist_settings();
    for (auto& observer : m_observers)
        observer.content_blocker_settings_changed();
    return identifier;
}

bool Settings::remove_content_blocker_list(StringView identifier)
{
    auto removed = m_content_blocker_lists.remove_all_matching([&](auto const& list) { return !list.built_in && list.identifier == identifier; });
    if (!removed)
        return false;
    persist_settings();
    for (auto& observer : m_observers)
        observer.content_blocker_settings_changed();
    return true;
}

void Settings::set_custom_content_blocker_filters(String filters)
{
    if (m_custom_content_blocker_filters == filters)
        return;
    m_custom_content_blocker_filters = move(filters);
    persist_settings();
    for (auto& observer : m_observers)
        observer.content_blocker_settings_changed();
}

void Settings::set_dns_settings(DNSSettings const& dns_settings, bool override_by_command_line)
{
    m_dns_settings = dns_settings;
    m_dns_override_by_command_line = override_by_command_line;

    if (!override_by_command_line)
        persist_settings();

    for (auto& observer : m_observers)
        observer.dns_settings_changed();
}

JsonValue const& Settings::config_variable(ConfigVariableID id) const
{
    return m_config_variables[static_cast<size_t>(id)];
}

bool Settings::config_variable_as_bool(ConfigVariableID id) const
{
    auto const& variable = config_variable_definition(id);
    VERIFY(variable.default_value.is_bool());

    auto value = config_variable(id).get_bool();
    VERIFY(value.has_value());
    return *value;
}

void Settings::set_config_variable(ConfigVariableID id, JsonValue value)
{
    auto const& variable = config_variable_definition(id);
    if (!config_variable_value_is_valid(variable, value))
        return;

    if (m_config_variables[static_cast<size_t>(id)].equals(value))
        return;

    m_config_variables[static_cast<size_t>(id)] = move(value);
    persist_settings();

    for (auto& observer : m_observers)
        observer.config_variable_changed(id);
}

void Settings::set_config_variable(StringView name, JsonValue const& value)
{
    auto id = config_variable_id_from_name(name);
    if (!id.has_value())
        return;

    set_config_variable(*id, value);
}

void Settings::persist_settings()
{
    auto settings = serialize_json();

    if (!m_settings_path.is_empty()) {
        if (auto result = write_json_file(m_settings_path, settings); result.is_error())
            warnln("Unable to persist Dumango Browser settings: {}", result.error());
    }

    if (on_persist)
        on_persist(settings);
}

void Settings::add_observer(Badge<SettingsObserver>, SettingsObserver& observer)
{
    m_observers.append(observer);
}

void Settings::remove_observer(Badge<SettingsObserver>, SettingsObserver& observer)
{
    auto was_removed = m_observers.remove_first_matching([&](auto const& candidate) {
        return &candidate == &observer;
    });
    VERIFY(was_removed);
}

SettingsObserver::SettingsObserver()
    : SettingsObserver(Application::settings())
{
}

SettingsObserver::SettingsObserver(Settings& settings)
    : m_settings(settings)
{
    m_settings->add_observer({}, *this);
}

SettingsObserver::~SettingsObserver()
{
    if (m_settings)
        m_settings->remove_observer({}, *this);
}

}
