/*
 * Copyright (c) 2025-2026, Tim Flynn <trflynn89@ladybird.org>
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/JsonObject.h>

#include <AK/Array.h>
#include <AK/HashMap.h>
#include <AK/HashTable.h>
#include <AK/JsonValue.h>
#include <AK/Optional.h>
#include <AK/WeakPtr.h>
#include <AK/Weakable.h>
#include <LibGfx/Point.h>
#include <LibGfx/Size.h>
#include <LibHTTP/Cache/DiskCacheSettings.h>
#include <LibURL/URL.h>
#include <LibWebCommon/HTML/AutoplayPolicy.h>
#include <LibWebCommon/Permissions/Permissions.h>
#include <LibWebCommon/WebView/BrowsingBehavior.h>
#include <LibWebView/FontSettings.h>
#include <LibWebView/Forward.h>
#include <LibWebView/Options.h>
#include <LibWebView/SearchEngine.h>

namespace WebView {

struct WindowSettings {
    Optional<Gfx::IntPoint> position;
    Gfx::IntSize size { 1200, 900 };
    bool maximized { false };
};

enum class ShowBookmarksBar : u8 {
    Always,
    Never,
    OnHover,
};

// Whether something follows the system's light or dark appearance, or always uses one of them.
enum class ThemePreference : u8 {
    System,
    Light,
    Dark,
};

// The colors of the browser's own tabs, toolbars and menus. Each theme is made from one or two base colors.
#define ENUMERATE_COLOR_THEMES(X) \
    X(Neutral, "neutral")         \
    X(Harbor, "harbor")           \
    X(Glacier, "glacier")         \
    X(Lagoon, "lagoon")           \
    X(Moss, "moss")               \
    X(Saffron, "saffron")         \
    X(Copper, "copper")           \
    X(Cherry, "cherry")           \
    X(Blossom, "blossom")         \
    X(Lavender, "lavender")

enum class ColorTheme : u8 {
#define __ENUMERATE_COLOR_THEME(name, string) name,
    ENUMERATE_COLOR_THEMES(__ENUMERATE_COLOR_THEME)
#undef __ENUMERATE_COLOR_THEME
};

struct Appearance {
    bool show_menu_bar { false };
    ShowBookmarksBar show_bookmarks_bar { ShowBookmarksBar::Always };
    ThemePreference interface_theme { ThemePreference::System };
    ThemePreference website_color_scheme { ThemePreference::System };
    ColorTheme color_theme { ColorTheme::Neutral };
    // The home button beside reload, and the page it opens: the new tab page unless the user chose another.
    bool show_home_button { true };
    Optional<URL::URL> home_page;
};

enum class HostSetting : u8 {
    Zoom,
    ForceDark,
    JavaScript,
    Cookies,
    PopUps,
};

struct ContentSettings {
    double default_zoom_level_factor { 1.0 };
    HashMap<String, double> zoom_per_host;

    bool enable_force_dark { false };
    HashMap<String, bool> force_dark_per_host;

    // Whether a host may run scripts, keep cookies and open pop-ups, where the user chose for it: scripts and
    // cookies are allowed everywhere else, pop-ups blocked.
    HashMap<String, bool> javascript_per_host;
    HashMap<String, bool> cookies_per_host;
    HashMap<String, bool> pop_ups_per_host;
    // Whether pop-ups that no click of the user opens are blocked where no choice for the host says otherwise.
    bool block_pop_ups { true };
    bool push_messages_enabled { true };

    // Sites, as host:port, the user marked trusted though their connection is not encrypted. Their warning is gone.
    HashMap<String, bool> trusted_insecure_sites;
    // Certificates the user trusts for good, by site as host:port, though nothing else vouches for them.
    HashMap<String, String> trusted_certificates;
};

// Which tabs may share a WebContent process. Sharing one uses less memory, but a crash then takes all its tabs down.
enum class TabProcesses : u8 {
    PerTab,
    PerOrigin,
    PerSite,
    PerTabWithoutSiteIsolation,
};

// How eagerly hidden tabs are unloaded to free memory, as the memory saver of other browsers offers it. Whatever the
// mode, a tab is unloaded when the system is about to run out of memory, as the system would otherwise end processes.
enum class MemorySaverMode : u8 {
    Off,
    // Tabs hidden for long are unloaded, and others only when memory is about to run out.
    Moderate,
    // Tabs hidden for a while are unloaded, and others once memory runs short.
    Balanced,
    // Tabs are unloaded soon after they are hidden, and at once when memory runs short.
    Maximum,
};

// The minutes a tab must stay hidden before a mode unloads it, zero when the mode keeps such tabs.
constexpr u32 memory_saver_minutes_until_discarded(MemorySaverMode mode)
{
    switch (mode) {
    case MemorySaverMode::Off:
        return 0;
    case MemorySaverMode::Moderate:
        return 240;
    case MemorySaverMode::Balanced:
        return 60;
    case MemorySaverMode::Maximum:
        return 15;
    }
    return 0;
}

enum class VerticalTabsPosition : u8 {
    Left,
    Right,
};

struct TabSettings {
    bool vertical_tabs_enabled { false };
    bool vertical_tabs_expanded { true };
    bool vertical_tabs_expand_on_hover { false };
    VerticalTabsPosition vertical_tabs_position { VerticalTabsPosition::Left };
    // With vertical tabs, the open sidebar also holds the navigation buttons, the address field and the toolbar's other
    // buttons, and there is no toolbar row. The sidebar is then always on the left.
    bool everything_in_sidebar { false };
    Optional<u16> vertical_tabs_expanded_width;
    // A tab that was hidden for this many minutes is discarded, unless it does something the user would notice. Zero
    // means that tabs are kept however long they are hidden.
    // NB: It follows the memory saver mode, and is still written for versions that only know the minutes.
    u32 discard_hidden_tabs_after_minutes { memory_saver_minutes_until_discarded(MemorySaverMode::Balanced) };
    MemorySaverMode memory_saver_mode { MemorySaverMode::Balanced };
    TabProcesses tab_processes { TabProcesses::PerOrigin };
    // The sites whose tabs stay loaded however long they are hidden, such as web apps the user keeps open. Each is a
    // host name that also covers its subdomains. Only when the system is about to run out of memory, and no other tab
    // can go, is one of their tabs unloaded.
    Vector<String> keep_active_sites;
};

// NB: The list is the user's own, but a settings file can be edited by hand, so it is held to a size the checks of each
//     tab can go through quickly.
static constexpr size_t max_keep_active_sites = 500;

// What the browser deletes when it quits. A run that ends otherwise, by a crash or a power cut, has it deleted at the
// next start, before any page loads. Each site is a registrable domain and covers its subdomains: those in
// delete_sites lose their cookies and site data on every quit, and those in keep_sites keep theirs although all other
// site data goes.
struct ClearOnExitSettings {
    bool site_data { false };
    bool cache { false };
    bool history { false };
    bool download_history { false };
    Vector<String> delete_sites;
    Vector<String> keep_sites;

    bool deletes_anything() const { return site_data || cache || history || download_history || !delete_sites.is_empty(); }
    // Whether the data of a site goes, given the site that holds it (a host or registrable domain).
    WEBVIEW_API bool deletes_site_data_of(StringView site) const;
};

static constexpr size_t max_clear_on_exit_sites = 500;

struct NewTabFavorite {
    String url;
    String title;
};

struct SearchEngineSettings {
    Optional<SearchEngine> engine;
    bool suggestions { false };
};

template<typename Policy, Policy default_policy>
struct SiteSetting {
    Policy policy { default_policy };
    OrderedHashMap<String, Policy> site_filters;
};

using AutoplaySiteSetting = SiteSetting<Web::HTML::AutoplayPolicy, Web::HTML::AutoplayPolicy::BlockAudioAndVideo>;

enum class PermissionPolicy : u8 {
    Ask,
    Block,
};

enum class GlobalPrivacyControl {
    No,
    Yes,
};

enum class CrashReportSending {
    AskMe,
    NeverSend,
};

WEBVIEW_API CrashReportSending crash_report_sending_from_string(StringView);
WEBVIEW_API StringView crash_report_sending_to_string(CrashReportSending);

struct ContentBlockerList {
    String identifier;
    String name;
    Optional<URL::URL> url;
    bool enabled { true };
    bool built_in { false };
    bool language_specific { false };
    String description {};
    // A list added after a profile was saved is enabled there when EasyList is, which it complements.
    bool follows_easy_list { false };
};

enum class ConfigVariableID : u8 {
    ShowWebContentProcessIDInTabTitle,
    ShowAdvancedDebugMenu,
    ShowTabPerformanceMonitor,
    ShowFeedbackButton,
    UseClientSideWindowDecorations,
    VerticalTabsHoverExpandDelay,
    VerticalTabsHoverExpandAnimationDuration,
    MaximumDiskCacheSize,
    MaximumConnectionsPerDownload,
    SplitDownloadsWithoutValidators,
    RestartStalledConnections,
    DisableHighDynamicRangeSurfaces,
    OfferToTrustSelfSignedCertificates,
    HttpsOnlyMode,
    LockSecretsAfterMinutes,
    PreferredCamera,
    OwnLocation,
#if defined(LADYBIRD_HAS_UPDATE_CHECK)
    UpdateCheckInterval,
#endif

    Count,
};

struct ConfigVariableDefinition {
    ConfigVariableID id;
    StringView name;
    StringView title;
    StringView description;
    JsonValue default_value;
    Optional<JsonValue::Type> array_element_type;
};

WEBVIEW_API ReadonlySpan<ConfigVariableDefinition> config_variable_definitions();
WEBVIEW_API ConfigVariableDefinition const& config_variable_definition(ConfigVariableID);
WEBVIEW_API Optional<ConfigVariableID> config_variable_id_from_name(StringView);

class WEBVIEW_API SettingsObserver {
public:
    explicit SettingsObserver();
    explicit SettingsObserver(Settings&);
    virtual ~SettingsObserver();

    virtual void new_tab_page_url_changed() { }
    virtual void restore_previous_session_changed() { }
    virtual void clear_on_exit_changed() { }
    virtual void time_zone_changed() { }
    virtual void languages_changed() { }
    virtual void appearance_changed() { }
    virtual void font_settings_changed() { }
    virtual void content_settings_changed() { }
    virtual void tab_settings_changed() { }
    virtual void browsing_behavior_changed() { }
    virtual void search_engine_settings_changed() { }
    virtual void autoplay_settings_changed() { }
    virtual void permission_settings_changed(Web::Permissions::PermissionName) { }
    virtual void global_privacy_control_changed() { }
    virtual void crash_report_sending_changed() { }
    virtual void dns_settings_changed() { }
    virtual void config_variable_changed(ConfigVariableID) { }
    virtual void background_networking_settings_changed() { }
    virtual void content_blocker_settings_changed() { }
    // Extensions were installed, removed, turned on or off or pinned, from anywhere.
    virtual void extensions_changed() { }
    // The passwords and passkeys locked or unlocked.
    virtual void secrets_locked_or_unlocked() { }

private:
    WeakPtr<Settings> m_settings;
};

// What the settings hold, which a Settings can start over from.
struct WEBVIEW_API SettingsData {
    bool m_first_run_complete { false };

    WindowSettings m_window_settings;

    URL::URL m_new_tab_page_url;
    bool m_restore_previous_session { false };
    String m_time_zone;
    Vector<String> m_languages;
    bool m_translation_prefers_higher_quality { false };

    Appearance m_appearance;
    FontSettings m_font_settings;
    ContentSettings m_content_settings;
    TabSettings m_tab_settings;
    BrowsingBehavior m_browsing_behavior;

    SearchEngineSettings m_search_engine_settings;
    Vector<SearchEngine> m_custom_search_engines;

    AutoplaySiteSetting m_autoplay;
    HashMap<Web::Permissions::PermissionName, PermissionPolicy> m_permission_policies;

    GlobalPrivacyControl m_global_privacy_control { GlobalPrivacyControl::Yes };
    CrashReportSending m_crash_report_sending { CrashReportSending::AskMe };

    bool m_background_networking_enabled { true };
    bool m_filter_list_updates_enabled { true };
    bool m_extension_updates_enabled { true };
#if defined(LADYBIRD_HAS_UPDATE_CHECK)
    bool m_update_checks_enabled { true };
#endif
    bool m_content_blocker_enabled { true };
    bool m_reject_cookie_banners { true };
    HashTable<String> m_content_blocker_disabled_sites;
    Vector<ContentBlockerList> m_content_blocker_lists;
    String m_custom_content_blocker_filters;

    DNSSettings m_dns_settings { SystemDNS() };

    Array<JsonValue, static_cast<size_t>(ConfigVariableID::Count)> m_config_variables {};

    // The one-time changes an update made to the settings of the profile, so that none is made twice.
    HashTable<String> m_applied_migrations;

    // The sites of the user's banks, as registrable domains, which the banking window keeps to.
    Vector<String> m_banking_sites;

    // Whether a normal window points the user to the banking window on the site of a bank, and the registrable domains
    // the user asked it not to for.
    bool m_banking_window_hint { true };
    bool m_unlock_with_system { false };
    bool m_master_password_offered { false };
    bool m_fingerprinting_protection { true };
    bool m_webrtc_relay_only { false };
    // Whether pages may use service workers, a preview the user turns on.
    bool m_service_workers_enabled { true };
    bool m_identifies_as_ladybird { false };
    Vector<String> m_banking_window_hint_dismissed;

    // Where downloads go: a folder the user chose, empty for the system's downloads folder, and whether every download
    // asks for its place first. The folder belongs to this device, so it is never synchronized.
    String m_download_directory;
    bool m_ask_where_to_save_downloads { false };

    ClearOnExitSettings m_clear_on_exit;

    // Whether saved passwords are checked against data breaches; see PasswordLeakCheck. Off until the user turns it on.
    bool m_password_leak_check { false };
    // Whether private windows offer the saved sign-ins and addresses when the user focuses a field.
    bool m_offer_logins_in_private_windows { true };

    // The new tab page: the sites the user pinned to it, and how many requests the content blocker stopped in all.
    Vector<NewTabFavorite> m_new_tab_favorites;
    u64 m_blocked_requests_total { 0 };

    // What the user chose on the new tab page: the parts it hides, the engine of its search field and the place of
    // its weather, which the page cannot keep itself.
    JsonObject m_new_tab_preferences;
};

class WEBVIEW_API Settings
    : public Weakable<Settings>
    , private SettingsData {
public:
    AK_ALLOC_WITH_KMALLOC;

    // The platform's languages stand in for the user's list until the settings file carries one.
    static Settings create(ByteString settings_path, Vector<String> platform_languages = {});

    // Settings that live in another process, and are never read from or written to a file here.
    static Settings create_from_json(JsonValue const&);
    enum class PersistChange {
        No,
        Yes,
    };
    void replace_with_json(JsonValue const&, PersistChange);

    // Called with the settings as they are, whenever they have changed.
    Function<void(JsonValue const&)> on_persist;

    JsonValue serialize_json() const;

    // What turns one set of serialized settings into another, by top-level key. A key that is gone has the value null.
    static JsonObject changes_between(JsonObject const& from, JsonObject const& to);
    static void apply_changes(JsonObject& settings, JsonObject const& changes);

    bool first_run_complete() const { return m_first_run_complete; }
    ErrorOr<void> complete_first_run();

    static WindowSettings parse_window_settings(JsonValue const&);
    WindowSettings const& window_settings() const { return m_window_settings; }
    void set_window_settings(WindowSettings);

    static URL::URL const& default_new_tab_page_url();
    URL::URL const& new_tab_page_url() const { return m_new_tab_page_url; }
    void set_new_tab_page_url(URL::URL);

    // Read only at launch, so a change applies at the next launch.
    bool restore_previous_session() const { return m_restore_previous_session; }
    void set_restore_previous_session(bool);

    // The time zone the pages see, as an IANA name, or "system" for the one of the system. It applies to tabs opened
    // after it changes.
    static String const& default_time_zone();
    String const& time_zone() const { return m_time_zone; }
    void set_time_zone(String);

    Vector<String> const& banking_sites() const { return m_banking_sites; }

    Vector<NewTabFavorite> const& new_tab_favorites() const { return m_new_tab_favorites; }
    void add_new_tab_favorite(NewTabFavorite);
    void remove_new_tab_favorite(StringView url);
    // NB: Like Brave, the new tab shows up to 12 favorites, in two rows of six.
    static constexpr size_t maximum_new_tab_favorites = 12;
    void move_new_tab_favorite(StringView url, size_t index);
    void edit_new_tab_favorite(StringView old_url, NewTabFavorite);
    u64 blocked_requests_total() const { return m_blocked_requests_total; }
    JsonObject const& new_tab_preferences() const { return m_new_tab_preferences; }
    void set_new_tab_preferences(JsonObject);
    void add_blocked_requests(u64);
    // Whether the URL belongs to one of the user's banks: an entry is the exact HTTPS origin the user confirmed, or, as
    // the first version kept them, a registrable domain.
    bool is_banking_url(URL::URL const&) const;
    void add_banking_site(String);
    void remove_banking_site(StringView);

    bool service_workers_enabled() const { return m_service_workers_enabled; }
    void set_service_workers_enabled(bool);

    // The folder the user chose for downloads, empty for the system's downloads folder. Only a folder the browser checked
    // is set here; see DownloadDirectory.h.
    String const& download_directory() const { return m_download_directory; }
    void set_download_directory(String);
    bool asks_where_to_save_downloads() const { return m_ask_where_to_save_downloads; }
    void set_asks_where_to_save_downloads(bool);

    bool password_leak_check() const { return m_password_leak_check; }
    void set_password_leak_check(bool);
    bool offer_logins_in_private_windows() const { return m_offer_logins_in_private_windows; }
    void set_offer_logins_in_private_windows(bool);

    ClearOnExitSettings const& clear_on_exit() const { return m_clear_on_exit; }
    void set_clear_on_exit(ClearOnExitSettings);
    // Sets what happens to the data of one site when the browser quits: deleted, kept, or as all sites (empty).
    enum class SiteClearOnExit : u8 {
        Default,
        Delete,
        Keep,
    };
    void set_site_clear_on_exit(StringView site, SiteClearOnExit);
    SiteClearOnExit site_clear_on_exit(StringView site) const;

    // Whether the User-Agent string names the browser as Ladybird, rather than reading as Chrome's.
    bool identifies_as_ladybird() const { return m_identifies_as_ladybird; }
    void set_identifies_as_ladybird(bool);
    bool fingerprinting_protection() const { return m_fingerprinting_protection; }
    void set_fingerprinting_protection(bool);
    bool webrtc_relay_only() const { return m_webrtc_relay_only; }
    void set_webrtc_relay_only(bool);
    // Whether the passwords open after the system confirms the user, with the key kept in the system keyring.
    bool unlock_with_system() const { return m_unlock_with_system; }
    void set_unlock_with_system(bool);
    // Whether the browser has once offered a master password, after the first password was saved without one.
    bool master_password_offered() const { return m_master_password_offered; }
    void set_master_password_offered(bool);
    void notify_secrets_lock_changed();
    bool banking_window_hint() const { return m_banking_window_hint; }
    void set_banking_window_hint(bool);
    Vector<String> const& banking_window_hint_dismissed() const { return m_banking_window_hint_dismissed; }
    void dismiss_banking_window_hint(String domain);

    static Vector<String> parse_json_languages(JsonValue const&);
    Vector<String> const& languages() const { return m_languages; }
    void set_languages(Vector<String>);

    // Whether pages are translated with the platform's higher-quality models, rather than its faster ones.
    bool translation_prefers_higher_quality() const { return m_translation_prefers_higher_quality; }
    void set_translation_prefers_higher_quality(bool);

    static Appearance parse_appearance(JsonValue const&);
    Appearance const& appearance() const { return m_appearance; }
    FontSettings const& font_settings() const { return m_font_settings; }
    void set_font_settings(FontSettings);
    void set_appearance(Appearance);

    static ContentSettings parse_content_settings(JsonValue const&);
    ContentSettings const& content_settings() const { return m_content_settings; }
    void set_content_settings(ContentSettings);

    bool force_dark_for_host(StringView host) const;
    void set_force_dark_for_host(String const& host, bool enabled);
    void set_host_permission(HostSetting, String const& host, bool allowed);
    bool cookies_allowed_for_host(StringView host) const;

    // A site is its host and port, as in "printer.example.local:8080".
    static String site_key(StringView host, u16 port);
    bool is_insecure_site_trusted(StringView site) const;
    void set_insecure_site_trusted(String const& site, bool trusted);
    Optional<String> permanently_trusted_certificate(StringView site) const;
    // Trusts the certificate with this fingerprint for good, or no longer trusts any certificate of the site.
    void set_permanently_trusted_certificate(String const& site, Optional<String> fingerprint);

    double zoom_for_host(StringView host) const;
    void set_zoom_for_host(String const& host, double zoom_level);

    // Omitting the host resets every override for this setting.
    void reset_host_setting(HostSetting, Optional<StringView> host = {});

    static TabSettings parse_tab_settings(JsonValue const&);
    TabSettings const& tab_settings() const { return m_tab_settings; }
    void set_tab_settings(TabSettings);
    // Whether the user asked for the tabs of the URL's site to stay loaded while hidden.
    bool is_kept_active(URL::URL const&) const;
    ErrorOr<void> set_site_kept_active(StringView site, bool keep_active);

    static BrowsingBehavior parse_browsing_behavior(JsonValue const&);
    BrowsingBehavior browsing_behavior() const;
    void set_browsing_behavior(BrowsingBehavior);

    SearchEngineSettings const& search_engine_settings() const { return m_search_engine_settings; }
    void set_search_engine_settings(SearchEngineSettings);
    Optional<SearchEngine> find_search_engine_by_name(StringView name) const;
    ReadonlySpan<SearchEngine> custom_search_engines() const { return m_custom_search_engines; }

    static Optional<SearchEngine> parse_custom_search_engine(JsonValue const&);
    void add_custom_search_engine(SearchEngine);
    void remove_custom_search_engine(SearchEngine const&);

    AutoplaySiteSetting const& autoplay_settings() const { return m_autoplay; }
    void set_autoplay_policy(Web::HTML::AutoplayPolicy);
    void add_autoplay_site_filter(String const&, Web::HTML::AutoplayPolicy);
    void remove_autoplay_site_filter(String const&);
    void remove_all_autoplay_site_filters();

    PermissionPolicy permission_policy(Web::Permissions::PermissionName) const;
    void set_permission_policy(Web::Permissions::PermissionName, PermissionPolicy);

    HTTP::DiskCacheSettings disk_cache_settings() const;

    GlobalPrivacyControl global_privacy_control() const { return m_global_privacy_control; }
    bool blocks_pop_ups() const { return m_content_settings.block_pop_ups; }
    bool push_messages_enabled() const { return m_content_settings.push_messages_enabled; }
    void set_push_messages_enabled(bool);
    void set_blocks_pop_ups(bool);
    // Whether pop-ups are blocked for the host, by the user's choice for it or else the setting for all sites.
    bool blocks_pop_ups_for_host(String const& host) const;
    void set_global_privacy_control(GlobalPrivacyControl);

    CrashReportSending crash_report_sending() const { return m_crash_report_sending; }
    void set_crash_report_sending(CrashReportSending);

    bool background_networking_enabled() const { return m_background_networking_enabled; }
    void set_background_networking_enabled(bool);
    bool filter_list_updates_enabled() const { return m_filter_list_updates_enabled; }
    bool automatic_filter_list_updates_allowed() const { return m_background_networking_enabled && m_filter_list_updates_enabled; }
    void set_filter_list_updates_enabled(bool);
    bool extension_updates_enabled() const { return m_extension_updates_enabled; }
    bool automatic_extension_updates_allowed() const { return m_background_networking_enabled && m_extension_updates_enabled; }
    void set_extension_updates_enabled(bool);
    void notify_extensions_changed();
#if defined(LADYBIRD_HAS_UPDATE_CHECK)
    bool update_checks_enabled() const { return m_update_checks_enabled; }
    bool automatic_update_checks_allowed() const { return m_background_networking_enabled && m_update_checks_enabled; }
    void set_update_checks_enabled(bool);
#endif

    bool content_blocker_enabled() const { return m_content_blocker_enabled; }
    void set_content_blocker_enabled(bool);
    // Whether cookie banners are answered with "reject all", on every site whose protection is not turned off.
    bool reject_cookie_banners() const { return m_reject_cookie_banners; }
    void set_reject_cookie_banners(bool);

    HashTable<String> const& content_blocker_disabled_sites() const { return m_content_blocker_disabled_sites; }
    bool content_blocker_enabled_for_site(StringView) const;
    ErrorOr<void> set_content_blocker_enabled_for_site(StringView, bool enabled);
    // A host the content blocker lets through on one site, kept as an exception rule among the custom filters, which the
    // user sees and can edit in the settings.
    Vector<String> content_blocker_hosts_allowed_on_site(StringView site) const;
    ErrorOr<void> set_content_blocker_host_allowed_on_site(StringView host, StringView site, bool allowed);

    Vector<ContentBlockerList> const& content_blocker_lists() const { return m_content_blocker_lists; }
    Optional<ContentBlockerList const&> content_blocker_list(StringView identifier) const;
    String add_content_blocker_list(String name, Optional<URL::URL> = {});
    void set_content_blocker_list_enabled(StringView identifier, bool);
    bool remove_content_blocker_list(StringView identifier);
    String const& custom_content_blocker_filters() const { return m_custom_content_blocker_filters; }
    void set_custom_content_blocker_filters(String);
    // Adds a cosmetic rule, such as one Block Element makes, to the user's own filters, unless it is there already.
    ErrorOr<void> add_custom_content_blocker_filter(StringView rule);
    ErrorOr<void> add_custom_content_blocker_filters(ReadonlySpan<String> rules);
    // Removes every line of the own filters that is one of the rules, whitespace around it aside.
    ErrorOr<void> remove_custom_content_blocker_filters(ReadonlySpan<String> rules);
    // The own rules that hide elements on pages of the host, as "Element blockieren" writes them, such as
    // "example.com##div.ad". A rule for a site also holds on its subdomains.
    Vector<String> element_hiding_rules_for_host(StringView host) const;
    // Whether such a rule only lets the page scroll again after a layer over it was hidden, rather than hide an element.
    static bool is_scroll_unlock_rule(StringView rule);

    static DNSSettings parse_dns_settings(JsonValue const&);
    DNSSettings const& dns_settings() const { return m_dns_settings; }
    void set_dns_settings(DNSSettings const&, bool override_by_command_line = false);

    JsonValue const& config_variable(ConfigVariableID) const;
    bool config_variable_as_bool(ConfigVariableID) const;
    void set_config_variable(ConfigVariableID, JsonValue);
    void set_config_variable(StringView name, JsonValue const&);

    template<Integral T>
    T config_variable_as_integer(ConfigVariableID id) const
    {
        auto const& variable = config_variable_definition(id);
        VERIFY(variable.default_value.is_number());

        auto value = config_variable(id).get_integer<T>();
        return value.value_or_lazy_evaluated([&] { return variable.default_value.get_integer<T>().value(); });
    }

    void add_observer(Badge<SettingsObserver>, SettingsObserver&);
    void remove_observer(Badge<SettingsObserver>, SettingsObserver&);

private:
    explicit Settings(ByteString settings_path);

    void reset_to_defaults();
    void enable_default_content_blocker_lists();
    void load_from_json(JsonValue const&);

    void persist_settings();

    ByteString m_settings_path;
    bool m_dns_override_by_command_line { false };

    Vector<SettingsObserver&> m_observers;
};

}
