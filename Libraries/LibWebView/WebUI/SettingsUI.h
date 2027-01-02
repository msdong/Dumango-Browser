/*
 * Copyright (c) 2025-2026, Tim Flynn <trflynn89@ladybird.org>
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <LibWebView/CertificateTransparency.h>

#include <AK/JsonObject.h>
#include <LibWebView/BrowserImport.h>
#include <LibWebView/CrashReportOutbox.h>
#include <LibWebView/Forward.h>
#include <LibWebView/PermissionManager.h>
#include <LibWebView/Settings.h>
#include <LibWebView/WebUI.h>

namespace WebView {

class SettingsUI;

// Tells a settings page of every change to the sites' permissions, whatever made it.
class SettingsUISitePermissionsObserver final : public PermissionManagerObserver {
public:
    AK_ALLOC_WITH_KMALLOC;

    explicit SettingsUISitePermissionsObserver(SettingsUI&);
    virtual ~SettingsUISitePermissionsObserver() override;

private:
    virtual void permissions_changed(PermissionManager const&) override;

    SettingsUI& m_settings_ui;
    WeakPtr<PermissionManager> m_manager;
};

class WEBVIEW_API SettingsUI final
    : public WebUI
    , public SettingsObserver
    , public CrashReportOutboxObserver {
    WEB_UI(SettingsUI);
    friend class SettingsUISitePermissionsObserver;

public:
    void default_browser_status_changed(Badge<Application>) { broadcast_settings_change(); }

private:
    virtual void register_interfaces() override;

    virtual void new_tab_page_url_changed() override { broadcast_settings_change(); }
    virtual void extensions_changed() override { load_extensions(); }
    virtual void time_zone_changed() override { broadcast_settings_change(); }
    virtual void restore_previous_session_changed() override { broadcast_settings_change(); }
    virtual void clear_on_exit_changed() override { broadcast_settings_change(); }
    virtual void languages_changed() override { broadcast_settings_change(); }
    virtual void appearance_changed() override { broadcast_settings_change(); }
    virtual void content_settings_changed() override { broadcast_settings_change(); }
    virtual void tab_settings_changed() override { broadcast_settings_change(); }
    virtual void browsing_behavior_changed() override { broadcast_settings_change(); }
    virtual void search_engine_settings_changed() override { broadcast_settings_change(); }
    virtual void autoplay_settings_changed() override { broadcast_settings_change(); }
    virtual void global_privacy_control_changed() override { broadcast_settings_change(); }
    virtual void crash_report_sending_changed() override { broadcast_settings_change(); }
    virtual void crash_reports_changed() override;
    virtual void dns_settings_changed() override { broadcast_settings_change(); }
    virtual void config_variable_changed(ConfigVariableID) override { broadcast_settings_change(); }
    virtual void permission_settings_changed(Web::Permissions::PermissionName) override { broadcast_settings_change(); }
    virtual void background_networking_settings_changed() override { broadcast_settings_change(); }
    virtual void content_blocker_settings_changed() override { broadcast_settings_change(); }

    void load_features();
    void send_download_settings(Optional<StringView> problem = {});

    JsonObject serialize_settings() const;
    void load_current_settings();
    void broadcast_settings_change();

    void complete_first_run(JsonValue const&);
    void make_default_browser(JsonValue const&);

    void set_new_tab_page_url(JsonValue const&);
    void set_restore_previous_session(JsonValue const&);
    void set_languages(JsonValue const&);
    void set_appearance(JsonValue const&);
    void set_font_settings(JsonValue const&);
    void load_font_families();
    void set_content_settings(JsonValue const&);
    void reset_host_setting(JsonValue const&);
    void set_tab_settings(JsonValue const&);
    void set_site_kept_active(JsonValue const&);
    void set_browsing_behavior(JsonValue const&);
    void set_config_variable(JsonValue const&);

    void load_available_engines();
    void set_search_engine_settings(JsonValue const&);
    void add_custom_search_engine(JsonValue const&);
    void remove_custom_search_engine(JsonValue const&);

    void load_forcibly_enabled_site_settings();
    void set_site_setting_policy(JsonValue const&);
    void add_site_setting_filter(JsonValue const&);
    void remove_site_setting_filter(JsonValue const&);
    void remove_all_site_setting_filters(JsonValue const&);

    OwnPtr<SettingsUISitePermissionsObserver> m_site_permissions_observer;

    void estimate_browsing_data_sizes(JsonValue const&);
    void clear_browsing_data(JsonValue const&);
    void check_password_leaks();
    void load_site_data();
    void load_passkeys();
    void load_addresses();
    void save_address(JsonValue const&);
    void delete_address(JsonValue const&);
    void load_passwords();
    void load_web_apps();
    void load_push_subscriptions();
    // In SettingsUIExtensions.cpp.
    void register_extension_interfaces();
    void load_extensions();
    enum class InstallStep : u8 {
        Inspect,
        Install,
    };
    void install_extension(JsonValue const&, InstallStep);
    // Shows what an archive's extension may do, or installs it; a file from the Chrome Web Store must be for that id.
    void install_extension_archive(ReadonlyBytes, InstallStep, bool replace, Optional<String> const& web_store_id = {});
    void inspect_web_store_extension(JsonValue const&);
    void install_web_store_extension(JsonValue const&);
    void check_extension_updates();
    void load_unpacked_extension();
    void reload_unpacked_extension(JsonValue const&);
    void load_import_sources();
    void load_site_settings(JsonValue const&);
    void send_certificate_transparency_status(Optional<CertificateTransparency::UpdateResult> = {});
    virtual void secrets_locked_or_unlocked() override;
    void set_site_setting(JsonValue const&);
    void reset_site_settings(JsonValue const&);
    void load_banking_sites();
    void load_profiles();
    void load_new_tab();
    void import_browser_data(JsonValue const&);
    void import_passwords_csv(JsonValue const&);
    void export_passwords(JsonValue const&);
    void import_password_export(JsonValue const&);
    void with_unlocked_passwords(Function<void(bool unlocked)>);
    struct SavedLogins {
        size_t imported { 0 };
        size_t skipped { 0 };
    };
    SavedLogins save_imported_logins(Vector<ImportedLogin>);
    void reveal_password(JsonValue const&);
    void copy_password(JsonValue const&);
    void delete_password(JsonValue const&);
    void edit_password(JsonValue const&);
    void rename_passkey(JsonValue const&);
    void allow_saving_passwords_on(JsonValue const&);
    void unlock_passwords(JsonValue const&);
    void set_master_password(JsonValue const&);
    void remove_master_password();
    void load_safe_browsing();
    void delete_passkey(JsonValue const&);
    void delete_site_data(JsonValue const&);
    void set_global_privacy_control(JsonValue const&);
    void set_crash_report_sending(JsonValue const&);

    void set_services_network_access_enabled(JsonValue const&);
    void set_filter_list_updates_enabled(JsonValue const&);
#if defined(LADYBIRD_HAS_UPDATE_CHECK)
    void set_update_checks_enabled(JsonValue const&);
    void set_update_check_interval(JsonValue const&);
    void load_update_status();
    void load_cameras();
    void set_preferred_camera(JsonValue const&);
    void load_own_location();
    void set_own_location(JsonValue const&);
#endif
    void update_content_blocker_lists(JsonValue const&);
    void set_content_blocker_enabled(JsonValue const&);
    void set_content_blocker_enabled_for_site(JsonValue const&);
    void set_content_blocker_list_enabled(JsonValue const&);
    void add_custom_content_blocker_subscription(JsonValue const&);
    void remove_content_blocker_list(JsonValue const&);
    void import_local_content_blocker_list(JsonValue const&);
    void set_custom_content_blocker_filters(JsonValue const&);
    void remove_custom_content_blocker_filters(JsonValue const&);
    void report_content_blocker_result(String operation, String message);

    void set_dns_settings(JsonValue const&);

    Optional<JsonObject> m_current_settings;
    // The file from the Chrome Web Store that waits for the user's yes.
    struct PendingWebStoreFile {
        String id;
        ByteBuffer crx;
    };
    Optional<PendingWebStoreFile> m_web_store_download;
    bool m_settings_change_scheduled { false };
};

}
