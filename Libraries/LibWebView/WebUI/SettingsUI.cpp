/*
 * Copyright (c) 2025-2026, Tim Flynn <trflynn89@ladybird.org>
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/AllOf.h>
#include <AK/Base64.h>
#include <AK/JsonArray.h>
#include <AK/Platform.h>
#include <AK/CharacterTypes.h>
#include <AK/Utf16String.h>
#include <LibCore/BrowserVersion.h>
#if defined(LADYBIRD_HAS_UPDATE_CHECK)
#    include <LibWebView/UpdateCheck.h>
#endif
#include <LibCore/EventLoop.h>
#include <LibCore/GeolocationProvider.h>
#include <LibCore/Promise.h>
#include <LibCore/StandardPaths.h>
#include <LibCore/Timer.h>
#include <LibURL/Parser.h>
#include <LibWebCommon/HTML/AutoplayPolicy.h>
#include <LibWebCommon/Permissions/Permissions.h>
#include <LibWebCommon/Loader/ContentBlocking.h>
#include <LibWebView/AddressStore.h>
#include <LibWebView/Application.h>
#include <LibWebView/BrowserImport.h>
#include <LibWebView/BrowsingSession.h>
#include <LibWebView/CameraProvider.h>
#include <LibWebView/CrashReport.h>
#include <LibWebView/CrashReportStore.h>
#include <LibWebView/DefaultBrowser.h>
#include <LibWebView/DownloadDirectory.h>
#include <LibWebView/PermissionManager.h>
#include <LibWebView/SearchEngine.h>
#include <LibWebView/WebContentClient.h>
#include <LibWebView/NewTabServices.h>
#include <LibWebView/CertificateTransparency.h>
#include <LibWebView/PasswordExport.h>
#include <LibWebView/ExtensionHost.h>
#include <LibWebView/Extensions.h>
#include <LibWebView/PushService.h>
#include <LibWebView/RequestServerManager.h>
#include <LibWebView/WebApps.h>
#include <LibWebView/SyncService.h>
#include <LibWebView/PasswordLeakCheck.h>
#include <LibWebView/WebUI/SettingsUI.h>
#include <LibWebView/SystemKeystore.h>
#include <LibWebView/SystemAuthentication.h>
#include <LibWebView/ViewImplementation.h>

namespace WebView {

static StringView config_variable_type_to_string(JsonValue::Type type)
{
    switch (type) {
    case JsonValue::Type::Null:
        return "null"sv;
    case JsonValue::Type::Bool:
        return "boolean"sv;
    case JsonValue::Type::Number:
        return "number"sv;
    case JsonValue::Type::String:
        return "string"sv;
    case JsonValue::Type::Array:
        return "array"sv;
    case JsonValue::Type::Object:
        return "object"sv;
    }

    VERIFY_NOT_REACHED();
}

static bool should_show_config_variable(ConfigVariableID id)
{
    // NB: The Debug menu has the toggle for this one.
    if (id == ConfigVariableID::ShowTabPerformanceMonitor)
        return false;
    // NB: The camera row on the permissions tab chooses this one from the cameras that are plugged in.
    if (id == ConfigVariableID::PreferredCamera)
        return false;
    if (id == ConfigVariableID::ShowFeedbackButton)
        return !BROWSER_IS_FINAL_RELEASE;
    if (id == ConfigVariableID::UseClientSideWindowDecorations)
        return Application::the().supports_client_side_window_decorations();
    if (id == ConfigVariableID::VerticalTabsHoverExpandDelay || id == ConfigVariableID::VerticalTabsHoverExpandAnimationDuration)
        return Application::the().supports_vertical_tabs();
    return true;
}

SettingsUISitePermissionsObserver::SettingsUISitePermissionsObserver(SettingsUI& settings_ui)
    : m_settings_ui(settings_ui)
    , m_manager(*Application::default_session().permission_manager)
{
    m_manager->register_observer(*this);
}

// The settings page can outlive the browsing session at shutdown.
SettingsUISitePermissionsObserver::~SettingsUISitePermissionsObserver()
{
    if (auto* manager = m_manager.ptr())
        manager->unregister_observer(*this);
}

void SettingsUISitePermissionsObserver::permissions_changed(PermissionManager const&)
{
    m_settings_ui.broadcast_settings_change();
}

// A favorite without a name of its own is named after its host, without "www.".
static String favorite_name_for(URL::URL const& url)
{
    StringView view = url.serialized_host();
    if (view.starts_with("www."sv))
        view = view.substring_view(4);
    return MUST(String::from_utf8(view));
}

void SettingsUI::register_interfaces()
{
    m_site_permissions_observer = make<SettingsUISitePermissionsObserver>(*this);

    register_interface("loadFeatures"sv, [this](auto const&) {
        load_features();
    });
    register_interface("loadCurrentSettings"sv, [this](auto const&) {
        load_current_settings();
    });
    register_interface("refreshSettings"sv, [this](auto const&) {
        broadcast_settings_change();
    });
    register_interface("loadAvailableEngines"sv, [this](auto const&) {
        load_available_engines();
    });

    register_interface("loadNewTab"sv, [this](auto const&) {
        load_new_tab();
    });
    register_interface("addNewTabFavorite"sv, [this](auto const& data) {
        if (data.is_object()) {
            auto url = data.as_object().get_string("url"sv);
            auto title = data.as_object().get_string("title"sv);
            if (url.has_value()) {
                if (auto parsed = URL::Parser::basic_parse(*url); parsed.has_value() && parsed->scheme().is_one_of("http"sv, "https"sv)) {
                    auto name = title.has_value() && !title->is_empty() ? *title : favorite_name_for(*parsed);
                    Application::settings().add_new_tab_favorite({ parsed->serialize(), name });
                }
            }
        }
        load_new_tab();
    });
    // The new tab page asks for the logos of its favorites and for the weather; the answers come back one by one.
    register_interface("loadNewTabIcons"sv, [this](auto const& data) {
        if (!data.is_array())
            return;
        data.as_array().for_each([&](JsonValue const& value) {
            if (!value.is_string())
                return;
            auto url = URL::Parser::basic_parse(value.as_string());
            if (!url.has_value())
                return;
            NewTabServices::fetch_site_icon(*url, [self = NonnullRefPtr { *this }, site = value.as_string()](Optional<String> data_url) {
                if (!data_url.has_value())
                    return;
                JsonObject icon;
                icon.set("url"sv, site);
                icon.set("icon"sv, *data_url);
                self->async_send_message("newTabIcon"sv, move(icon));
            });
        });
    });
    // A link of the settings to a page on the web, such as where to get an API key, opens in a new tab beside them.
    register_interface("openLinkInNewTab"sv, [](auto const& data) {
        if (!data.is_string())
            return;
        if (auto url = URL::Parser::basic_parse(data.as_string()); url.has_value() && url->scheme() == "https"sv)
            Application::the().open_url_in_new_tab(*url, Web::HTML::ActivateTab::Yes);
    });
    // https://jitsi.github.io/handbook/docs/user-guide/user-guide-advanced: a room's password and lobby can only be set
    // by its moderator, which on meet.jit.si one becomes by signing in as the host. The call opens in a tab of its own;
    // once its user is the moderator, the browser sets the password and turns the lobby on, through lib-jitsi-meet's
    // JitsiConference.lock() and enableLobby(), which the page of meet.jit.si has as APP.conference._room. The password
    // goes nowhere else; the page checks again after every load of the tab, as signing in reloads it.
    register_interface("startCall"sv, [](auto const& data) {
        if (!data.is_object())
            return;
        auto url_string = data.as_object().get_string("url"sv);
        auto password = data.as_object().get_string("password"sv).value_or({});
        if (!url_string.has_value())
            return;
        auto url = URL::Parser::basic_parse(*url_string);
        if (!url.has_value() || url->scheme() != "https"sv || url->serialized_host() != "meet.jit.si"sv)
            return;
        if (password.bytes().size() > 128)
            return;
        auto view = Application::the().open_blank_new_tab(Web::HTML::ActivateTab::Yes);
        if (!view.has_value())
            return;
        if (!password.is_empty()) {
            auto room_path = url->serialize_path();
            StringBuilder script;
            script.append("(() => {\n"sv);
            script.append("    if (window.__dumangoCallPassword) return;\n"sv);
            script.append("    window.__dumangoCallPassword = true;\n"sv);
            script.appendff("    const password = {};\n", JsonValue { password }.serialized());
            script.append(R"~~~(    let busy = false;
    const timer = setInterval(() => {
        const room = window.APP && APP.conference && APP.conference._room;
        if (busy || !room || typeof room.isModerator !== "function" || !room.isModerator()) return;
        busy = true;
        Promise.resolve(room.lock(password))
            .then(() => (typeof room.enableLobby === "function" ? room.enableLobby() : undefined))
            .then(() => clearInterval(timer), () => (busy = false));
    }, 1000);
    setTimeout(() => clearInterval(timer), 4 * 60 * 60 * 1000);
})();
)~~~"sv);
            auto source = MUST(script.to_string());
            ViewImplementation::NavigationListener listener;
            listener.on_load_finish = [view_id = view->view_id(), source = move(source), room_path = move(room_path)](URL::URL const& loaded) {
                if (loaded.scheme() != "https"sv || loaded.serialized_host() != "meet.jit.si"sv || loaded.serialize_path() != room_path)
                    return;
                if (auto view = ViewImplementation::find_view_by_id(view_id); view.has_value())
                    view->run_javascript(source);
            };
            view->add_navigation_listener(move(listener));
        }
        view->load_from_browser_ui(*url);
    });
    // NB: Only what the page knows is kept, checked, as the page is web content of a kind.
    register_interface("setNewTabPreferences"sv, [](auto const& data) {
        if (!data.is_object())
            return;
        auto const& input = data.as_object();
        JsonObject preferences;
        if (auto hidden = input.get_array("hidden"sv); hidden.has_value()) {
            JsonArray parts;
            hidden->for_each([&](JsonValue const& part) {
                if (part.is_string() && part.as_string().bytes_as_string_view().is_one_of("call"sv, "clock-area"sv, "favorites"sv, "search-form"sv, "stats"sv, "weather"sv))
                    parts.must_append(part.as_string());
            });
            preferences.set("hidden"sv, move(parts));
        }
        if (auto engine = input.get_string("engine"sv); engine.has_value()) {
            for (auto const& candidate : builtin_search_engines()) {
                if (candidate.name == *engine)
                    preferences.set("engine"sv, *engine);
            }
        }
        if (auto place = input.get_object("weatherPlace"sv); place.has_value()) {
            auto name = place->get_string("name"sv);
            auto latitude = place->get_double_with_precision_loss("latitude"sv);
            auto longitude = place->get_double_with_precision_loss("longitude"sv);
            if (name.has_value() && name->bytes().size() <= 200 && latitude.has_value() && longitude.has_value() && *latitude >= -90 && *latitude <= 90 && *longitude >= -180 && *longitude <= 180) {
                JsonObject stored;
                stored.set("name"sv, *name);
                stored.set("latitude"sv, *latitude);
                stored.set("longitude"sv, *longitude);
                preferences.set("weatherPlace"sv, move(stored));
            }
        }
        if (auto tiles = input.get_string("tiles"sv); tiles.has_value() && tiles->bytes_as_string_view().is_one_of("favorites"sv, "frequent"sv))
            preferences.set("tiles"sv, *tiles);
        Application::settings().set_new_tab_preferences(move(preferences));
    });
    register_interface("searchWeatherPlaces"sv, [this](auto const& data) {
        if (!data.is_string())
            return;
        NewTabServices::search_places(data.as_string(), [self = NonnullRefPtr { *this }](JsonArray places) {
            self->async_send_message("weatherPlaces"sv, move(places));
        });
    });
    register_interface("loadWeather"sv, [this](auto const& data) {
        if (!data.is_object())
            return;
        auto latitude = data.as_object().get_double_with_precision_loss("latitude"sv);
        auto longitude = data.as_object().get_double_with_precision_loss("longitude"sv);
        if (!latitude.has_value() || !longitude.has_value())
            return;
        auto freshness = data.as_object().get_bool("fresh"sv).value_or(false) ? NewTabServices::WeatherFreshness::Fetch : NewTabServices::WeatherFreshness::MayBeCached;
        NewTabServices::fetch_weather(*latitude, *longitude, freshness, [self = NonnullRefPtr { *this }](Optional<JsonObject> weather) {
            if (weather.has_value()) {
                self->async_send_message("weather"sv, move(*weather));
            } else {
                JsonObject failure;
                failure.set("error"sv, true);
                self->async_send_message("weather"sv, move(failure));
            }
        });
    });
    register_interface("loadMostVisited"sv, [this](auto const&) {
        // A private window shows none of the pages visited outside it, and keeps no history of its own to count.
        if (has_client() && client().is_private() == IsPrivate::Yes) {
            async_send_message("mostVisited"sv, JsonArray {});
            return;
        }
        Application::the().request_most_visited_sites([self = NonnullRefPtr { *this }](Vector<NewTabFavorite> sites) {
            JsonArray list;
            for (auto const& site : sites) {
                JsonObject object;
                object.set("url"sv, site.url);
                object.set("title"sv, site.title);
                list.must_append(move(object));
            }
            self->async_send_message("mostVisited"sv, move(list));
        });
    });
    register_interface("moveNewTabFavorite"sv, [this](auto const& data) {
        if (data.is_object()) {
            auto url = data.as_object().get_string("url"sv);
            auto index = data.as_object().template get_integer<u32>("index"sv);
            if (url.has_value() && index.has_value())
                Application::settings().move_new_tab_favorite(*url, *index);
        }
        load_new_tab();
    });
    register_interface("editNewTabFavorite"sv, [this](auto const& data) {
        if (data.is_object()) {
            auto old_url = data.as_object().get_string("oldUrl"sv);
            auto url = data.as_object().get_string("url"sv);
            auto title = data.as_object().get_string("title"sv);
            if (old_url.has_value() && url.has_value()) {
                if (auto parsed = URL::Parser::basic_parse(*url); parsed.has_value() && parsed->scheme().is_one_of("http"sv, "https"sv)) {
                    auto name = title.has_value() && !title->is_empty() ? *title : favorite_name_for(*parsed);
                    Application::settings().edit_new_tab_favorite(*old_url, { parsed->serialize(), name });
                }
            }
        }
        load_new_tab();
    });
    register_interface("removeNewTabFavorite"sv, [this](auto const& data) {
        if (data.is_string())
            Application::settings().remove_new_tab_favorite(data.as_string());
        load_new_tab();
    });
    register_interface("searchFromNewTab"sv, [this](auto const& data) {
        // NB: The page may name one of the built-in engines for this search, as its engine menu chose; otherwise the
        //     browser's own engine is used, and without one the page leads to the settings to choose one.
        Optional<String> query;
        Optional<SearchEngine> engine = Application::settings().search_engine_settings().engine;
        if (data.is_string()) {
            query = data.as_string();
        } else if (data.is_object()) {
            if (auto text = data.as_object().get_string("query"sv); text.has_value())
                query = *text;
            if (auto name = data.as_object().get_string("engine"sv); name.has_value()) {
                for (auto const& candidate : builtin_search_engines()) {
                    if (candidate.name == *name)
                        engine = candidate;
                }
            }
        }
        if (!query.has_value())
            return;
        JsonObject result;
        if (engine.has_value())
            result.set("url"sv, engine->format_search_query_for_navigation(*query));
        async_send_message("newTabSearch"sv, move(result));
    });
    register_interface("loadProfiles"sv, [this](auto const&) {
        load_profiles();
    });
    register_interface("createProfile"sv, [this](auto const& data) {
        if (auto manager = Application::the().profile_manager(); manager.has_value() && data.is_object()) {
            auto name = data.as_object().get_string("name"sv);
            auto color = data.as_object().get_string("color"sv);
            if (name.has_value() && color.has_value()) {
                if (auto result = manager->create(*name, *color); result.is_error())
                    Application::the().display_error_dialog(ByteString::formatted("Das Profil konnte nicht angelegt werden: {}", result.error()));
            }
        }
        load_profiles();
    });
    register_interface("editProfile"sv, [this](auto const& data) {
        if (auto manager = Application::the().profile_manager(); manager.has_value() && data.is_object()) {
            auto id = data.as_object().get_string("id"sv);
            auto name = data.as_object().get_string("name"sv);
            auto color = data.as_object().get_string("color"sv);
            if (id.has_value() && name.has_value() && color.has_value())
                (void)manager->edit(*id, *name, *color);
        }
        load_profiles();
    });
    register_interface("openProfile"sv, [](auto const& data) {
        if (data.is_string() && Profile::is_valid_name(data.as_string()))
            Application::the().open_profile(data.as_string());
    });
    register_interface("deleteProfile"sv, [this](auto const& data) {
        if (auto manager = Application::the().profile_manager(); manager.has_value() && data.is_string()) {
            auto folders = manager->folders_to_delete(data.as_string());
            if (folders.is_error()) {
                Application::the().display_error_dialog(ByteString::formatted("Das Profil kann nicht gelöscht werden: {}", folders.error()));
            } else {
                Application::the().move_profile_folders_to_trash(folders.value());
                manager->forget(data.as_string());
            }
        }
        load_profiles();
    });
    register_interface("loadBankingSites"sv, [this](auto const&) {
        load_banking_sites();
    });
    register_interface("removeBankingSite"sv, [this](auto const& data) {
        if (data.is_string())
            Application::settings().remove_banking_site(data.as_string());
        load_banking_sites();
    });
    register_interface("setTabSettings"sv, [this](auto const& data) {
        set_tab_settings(data);
    });
    register_interface("setSiteKeptActive"sv, [this](auto const& data) {
        set_site_kept_active(data);
    });
    register_interface("setSearchEngineSettings"sv, [this](auto const& data) {
        set_search_engine_settings(data);
    });
    register_interface("setContentBlockerEnabled"sv, [this](auto const& data) {
        set_content_blocker_enabled(data);
    });
    register_interface("setRejectCookieBanners"sv, [](auto const& data) {
        if (data.is_bool())
            Application::settings().set_reject_cookie_banners(data.as_bool());
    });
    register_interface("setContentBlockerEnabledForSite"sv, [this](auto const& data) {
        set_content_blocker_enabled_for_site(data);
    });
    register_interface("setContentBlockerListEnabled"sv, [this](auto const& data) {
        set_content_blocker_list_enabled(data);
    });
    register_interface("setFilterListUpdatesEnabled"sv, [this](auto const& data) {
        set_filter_list_updates_enabled(data);
    });
#if defined(LADYBIRD_HAS_UPDATE_CHECK)
    register_interface("setUpdateChecksEnabled"sv, [this](auto const& data) {
        set_update_checks_enabled(data);
    });
    register_interface("setUpdateCheckInterval"sv, [this](auto const& data) {
        set_update_check_interval(data);
    });
    // The folder for downloads comes only from the browser's own folder dialog, never from the page, so a page shown
    // here cannot point downloads anywhere.
    register_interface("loadDownloadSettings"sv, [this](auto const&) {
        send_download_settings();
    });
    register_interface("chooseDownloadDirectory"sv, [this](auto const&) {
        Application::the().choose_download_folder(Application::the().download_directory(), [self = NonnullRefPtr { *this }](Optional<ByteString> folder) {
            if (!folder.has_value())
                return;
            if (auto result = Application::the().set_download_directory(*folder); result.is_error()) {
                auto problem = result.error().string_literal();
                self->send_download_settings(problem.is_empty() ? "Dieser Ordner kann nicht verwendet werden."sv : problem);
            } else {
                self->send_download_settings();
            }
        });
    });
    register_interface("resetDownloadDirectory"sv, [this](auto const&) {
        Application::the().reset_download_directory();
        send_download_settings();
    });
    register_interface("setAskWhereToSaveDownloads"sv, [this](auto const& data) {
        if (data.is_bool())
            Application::settings().set_asks_where_to_save_downloads(data.as_bool());
        send_download_settings();
    });
    register_interface("loadUpdateStatus"sv, [this](auto const&) {
        load_update_status();
    });
    register_interface("checkForUpdatesNow"sv, [](auto const&) {
        if (auto* update_checker = Application::the().update_checker())
            update_checker->check(UpdateCheckTrigger::UserInitiated);
    });
#endif
    // The sync with the profile's other devices.
    register_interface("loadSyncStatus"sv, [this](auto const&) {
        async_send_message("syncStatus"sv, Application::sync_service().status());
    });
    register_interface("setUpSync"sv, [this](auto const& data) {
        if (!data.is_object())
            return;
        Application::sync_service().set_up(data.as_object(), [self = NonnullRefPtr { *this }](Optional<String> error) {
            JsonObject result;
            result.set("ok"sv, !error.has_value());
            if (error.has_value())
                result.set("error"sv, *error);
            self->async_send_message("syncSetUpResult"sv, move(result));
            self->async_send_message("syncStatus"sv, Application::sync_service().status());
        });
        async_send_message("syncStatus"sv, Application::sync_service().status());
    });
    register_interface("changeSyncOptions"sv, [this](auto const& data) {
        if (data.is_object())
            Application::sync_service().change_options(data.as_object());
        async_send_message("syncStatus"sv, Application::sync_service().status());
    });
    register_interface("syncNow"sv, [this](auto const&) {
        Application::sync_service().sync_now();
        async_send_message("syncStatus"sv, Application::sync_service().status());
    });
    register_interface("turnOffSync"sv, [this](auto const&) {
        Application::sync_service().turn_off();
        async_send_message("syncStatus"sv, Application::sync_service().status());
    });
    register_interface("chooseSyncFolder"sv, [this](auto const&) {
        Application::the().choose_sync_folder([self = NonnullRefPtr { *this }](Optional<ByteString> folder) {
            if (folder.has_value())
                self->async_send_message("syncFolderChosen"sv, MUST(String::from_byte_string(*folder)));
        });
    });
    register_interface("setAppearance"sv, [this](auto const& data) {
        set_appearance(data);
    });
    register_interface("setFonts"sv, [this](auto const& data) {
        set_font_settings(data);
    });
    register_interface("loadFontFamilies"sv, [this](auto const&) {
        load_font_families();
    });
    register_interface("makeDefaultBrowser"sv, [this](auto const& data) {
        make_default_browser(data);
    });

    // NB: The welcome page offers to take data over from another browser too.
    register_interface("loadImportSources"sv, [this](auto const&) {
        load_import_sources();
    });
    register_interface("importBrowserData"sv, [this](auto const& data) {
        import_browser_data(data);
    });
    register_interface("importPasswordsCsv"sv, [this](auto const& data) {
        import_passwords_csv(data);
    });
    // The lists of sites show each site's favicon, which the browser looks up in the history it keeps: the settings ask
    // no website for one.
    register_interface("loadWebApps"sv, [this](auto const&) {
        load_web_apps();
    });
    register_interface("uninstallWebApp"sv, [this](auto const& data) {
        if (!data.is_string())
            return;
        auto id = data.as_string();
        if (!Application::web_app_store().uninstall(id).is_error())
            Application::the().did_uninstall_web_app(id);
        load_web_apps();
    });
    register_interface("loadExtensions"sv, [this](auto const&) {
        load_extensions();
    });
    register_interface("inspectExtension"sv, [this](auto const& data) {
        install_extension(data, InstallStep::Inspect);
    });
    register_interface("installExtension"sv, [this](auto const& data) {
        install_extension(data, InstallStep::Install);
    });
    register_interface("setExtensionEnabled"sv, [this](auto const& data) {
        if (!data.is_object())
            return;
        auto id = data.as_object().get_string("id"sv);
        auto enabled = data.as_object().get_bool("enabled"sv);
        if (id.has_value() && enabled.has_value())
            (void)Application::extension_store().set_enabled(*id, *enabled);
        load_extensions();
    });
    register_interface("uninstallExtension"sv, [this](auto const& data) {
        if (data.is_string() && !Application::extension_store().uninstall(data.as_string()).is_error())
            Application::extension_host().forget_extension(data.as_string());
        load_extensions();
    });
    register_interface("revokeExtensionGrants"sv, [this](auto const& data) {
        if (data.is_string())
            Application::extension_host().revoke_all_grants(data.as_string());
        load_extensions();
    });
    register_interface("loadPushSubscriptions"sv, [this](auto const&) {
        load_push_subscriptions();
    });
    register_interface("setPushMessagesEnabled"sv, [this](auto const& data) {
        if (!data.is_bool())
            return;
        Application::settings().set_push_messages_enabled(data.as_bool());
        Application::push_service().connections_allowed_changed();
        load_push_subscriptions();
    });
    register_interface("removePushSubscription"sv, [this](auto const& data) {
        if (!data.is_string())
            return;
        if (auto scope = URL::Parser::basic_parse(data.as_string()); scope.has_value())
            Application::push_service().unsubscribe(*scope);
        load_push_subscriptions();
    });
    register_interface("openWebApp"sv, [](auto const& data) {
        if (data.is_string() && Application::web_app_store().find(data.as_string()).has_value())
            Application::the().open_web_app(data.as_string());
    });
    register_interface("loadSiteFavicons"sv, [this](auto const& data) {
        if (!data.is_array())
            return;
        Vector<String> hosts;
        data.as_array().for_each([&](JsonValue const& value) {
            if (value.is_string() && !value.as_string().is_empty() && value.as_string().bytes().size() <= 253 && hosts.size() < 300)
                hosts.append(value.as_string().to_ascii_lowercase());
        });
        Application::the().favicons_for_hosts(move(hosts), [self = NonnullRefPtr { *this }](HashMap<String, ByteBuffer> favicons) {
            JsonObject result;
            for (auto const& [host, png] : favicons) {
                if (auto encoded = encode_base64(png); !encoded.is_error())
                    result.set(host, MUST(String::formatted("data:image/png;base64,{}", encoded.value())));
            }
            self->async_send_message("siteFavicons"sv, move(result));
        });
    });
    register_interface("exportPasswords"sv, [this](auto const& data) {
        export_passwords(data);
    });
    register_interface("importPasswordExport"sv, [this](auto const& data) {
        import_password_export(data);
    });

    if (host() == "welcome"sv) {
        register_interface("completeFirstRun"sv, [this](auto const& data) {
            complete_first_run(data);
        });
        return;
    }

    register_interface("loadCrashReportsWaiting"sv, [this](auto const&) {
        crash_reports_changed();
    });
    register_interface("showCrashReports"sv, [this](auto const&) {
        if (!CrashReport::is_supported()) {
            async_send_message("crashReportsStatus"sv, "Absturzberichte sind auf dieser Plattform noch nicht verfügbar."_string);
            return;
        }
        auto result = CrashReportStore::the().show_directory();
        async_send_message("crashReportsStatus"sv, result.is_error() ? "Der Ordner mit den Absturzberichten konnte nicht geöffnet werden."_string : String {});
    });

    register_interface("setServiceWorkers"sv, [](auto const& data) {
        if (data.is_bool())
            Application::settings().set_service_workers_enabled(data.as_bool());
    });
    register_interface("setIdentifyAsLadybird"sv, [](auto const& data) {
        if (!data.is_bool())
            return;
        Application::settings().set_identifies_as_ladybird(data.as_bool());
        Application::the().set_user_agent_string(MUST(String::from_utf8(Application::the().default_user_agent_for_settings())));
    });
    register_interface("setUnlockWithSystem"sv, [this](auto const& data) {
        if (!data.is_bool())
            return;
        // NB: What keeps the system from unlocking the passwords is said next to the switch, so that it does not just
        //     flip back without a word.
        Optional<StringView> reason;
        if (data.as_bool()) {
            if (Application::the().secrets_are_locked())
                reason = "Entsperre zuerst die Passwörter mit deinem Master-Passwort, dann lässt sich das einschalten."sv;
            else if (!SystemKeystore::is_available())
                reason = "Der Schlüsselbund des Systems antwortet nicht. Unter Linux braucht es einen laufenden Secret Service, etwa den GNOME-Schlüsselbund oder KWallet."sv;
            else if (!SystemAuthentication::is_available())
                reason = "Das System kann nicht nach deinem Fingerabdruck oder Kennwort fragen: polkit ist nicht erreichbar."sv;
        }
        auto result = reason.has_value() ? ErrorOr<void> { Error::from_string_literal("Unlocking with the system is not available") }
                                         : Application::the().set_unlock_with_system(data.as_bool());
        if (result.is_error() && !reason.has_value())
            reason = "Der Schlüsselbund hat den Schlüssel nicht angenommen. Ist er entsperrt? Sonst entsperre ihn einmal und versuche es erneut."sv;
        JsonObject answer;
        answer.set("ok"sv, !result.is_error());
        if (reason.has_value())
            answer.set("reason"sv, *reason);
        answer.set("enabled"sv, Application::settings().unlock_with_system());
        async_send_message("unlockWithSystem"sv, move(answer));
    });
    register_interface("setWebRTCRelayOnly"sv, [](auto const& data) {
        if (data.is_bool())
            Application::settings().set_webrtc_relay_only(data.as_bool());
    });
    register_interface("setFingerprintingProtection"sv, [](auto const& data) {
        if (data.is_bool())
            Application::settings().set_fingerprinting_protection(data.as_bool());
    });
    register_interface("setClearOnExit"sv, [](auto const& data) {
        if (!data.is_object())
            return;
        auto const& object = data.as_object();
        auto choice = Application::settings().clear_on_exit();
        choice.site_data = object.get_bool("siteData"sv).value_or(choice.site_data);
        choice.cache = object.get_bool("cache"sv).value_or(choice.cache);
        choice.history = object.get_bool("history"sv).value_or(choice.history);
        choice.download_history = object.get_bool("downloadHistory"sv).value_or(choice.download_history);
        Application::settings().set_clear_on_exit(move(choice));
    });
    register_interface("setSiteClearOnExit"sv, [](auto const& data) {
        if (!data.is_object())
            return;
        auto site = data.as_object().get_string("site"sv);
        auto value = data.as_object().get_string("value"sv).value_or("default"_string);
        if (!site.has_value())
            return;
        auto choice = value == "delete"sv ? Settings::SiteClearOnExit::Delete : value == "keep"sv ? Settings::SiteClearOnExit::Keep : Settings::SiteClearOnExit::Default;
        Application::settings().set_site_clear_on_exit(*site, choice);
    });
    register_interface("setBankingWindowHint"sv, [](auto const& data) {
        if (data.is_bool())
            Application::settings().set_banking_window_hint(data.as_bool());
    });
    register_interface("setTimeZone"sv, [](auto const& data) {
        if (data.is_string())
            Application::settings().set_time_zone(data.as_string());
    });
    register_interface("setNewTabPageURL"sv, [this](auto const& data) {
        set_new_tab_page_url(data);
    });
    register_interface("setRestorePreviousSession"sv, [this](auto const& data) {
        set_restore_previous_session(data);
    });
    register_interface("setLanguages"sv, [this](auto const& data) {
        set_languages(data);
    });
    register_interface("resetHostSetting"sv, [this](auto const& data) {
        reset_host_setting(data);
    });
    register_interface("setContentSettings"sv, [this](auto const& data) {
        set_content_settings(data);
    });
    register_interface("setBrowsingBehavior"sv, [this](auto const& data) {
        set_browsing_behavior(data);
    });
    register_interface("setConfigVariable"sv, [this](auto const& data) {
        set_config_variable(data);
    });
    register_interface("loadCameras"sv, [this](auto const&) {
        load_cameras();
    });
    register_interface("setPreferredCamera"sv, [this](auto const& data) {
        set_preferred_camera(data);
    });

    register_interface("addCustomSearchEngine"sv, [this](auto const& data) {
        add_custom_search_engine(data);
    });
    register_interface("removeCustomSearchEngine"sv, [this](auto const& data) {
        remove_custom_search_engine(data);
    });

    register_interface("loadForciblyEnabledSiteSettings"sv, [this](auto const&) {
        load_forcibly_enabled_site_settings();
    });
    register_interface("setSiteSettingPolicy"sv, [this](auto const& data) {
        set_site_setting_policy(data);
    });
    register_interface("addSiteSettingFilter"sv, [this](auto const& data) {
        add_site_setting_filter(data);
    });
    register_interface("removeSiteSettingFilter"sv, [this](auto const& data) {
        remove_site_setting_filter(data);
    });
    register_interface("removeAllSiteSettingFilters"sv, [this](auto const& data) {
        remove_all_site_setting_filters(data);
    });

    register_interface("estimateBrowsingDataSizes"sv, [this](auto const& data) {
        estimate_browsing_data_sizes(data);
    });
    register_interface("clearBrowsingData"sv, [this](auto const& data) {
        clear_browsing_data(data);
    });
    register_interface("loadSafeBrowsing"sv, [this](auto const&) {
        load_safe_browsing();
    });
    register_interface("setSafeBrowsingEnabled"sv, [this](auto const& data) {
        if (data.is_bool())
            Application::the().set_safe_browsing_enabled(data.as_bool());
        load_safe_browsing();
    });
    register_interface("setReputationCheckEnabled"sv, [this](auto const& data) {
        if (data.is_bool())
            Application::the().set_reputation_check_enabled(data.as_bool());
        load_safe_browsing();
    });
    register_interface("updateSafeBrowsingLists"sv, [this](auto const&) {
        Application::the().start_safe_browsing_update(true);
        load_safe_browsing();
    });
    register_interface("setGoogleSafeBrowsingKey"sv, [this](auto const& data) {
        if (data.is_string()) {
            auto key = MUST(data.as_string().trim_whitespace());
            // Google's API keys are letters, digits, '-' and '_'; anything else is a typo and must not reach a header.
            auto valid = key.bytes_as_string_view().length() <= 256 && all_of(key.bytes_as_string_view(), [](char c) { return is_ascii_alphanumeric(c) || c == '-' || c == '_'; });
            if (!valid) {
                async_send_message("googleSafeBrowsingKeyRejected"sv, JsonValue {});
                return;
            }
            Application::the().set_google_safe_browsing_key(key.is_empty() ? Optional<String> {} : Optional<String> { move(key) });
        } else if (data.is_null())
            Application::the().set_google_safe_browsing_key({});
        load_safe_browsing();
    });
    register_interface("forgetReportedPhishingHost"sv, [this](auto const& data) {
        if (data.is_string())
            Application::the().forget_reported_phishing_host(data.as_string());
        load_safe_browsing();
    });
    register_interface("loadCertificateTransparency"sv, [this](auto const&) {
        send_certificate_transparency_status();
    });
    register_interface("updateCertificateTransparency"sv, [this](auto const&) {
        if (!Application::the().has_profile())
            return;
        CertificateTransparency::update(Application::profile().paths().data, CertificateTransparency::Force::Yes, [self = NonnullRefPtr { *this }](CertificateTransparency::UpdateResult result) {
            self->send_certificate_transparency_status(result);
        });
    });
    register_interface("loadSiteSettings"sv, [this](auto const& data) {
        load_site_settings(data);
    });
    register_interface("setSiteSetting"sv, [this](auto const& data) {
        set_site_setting(data);
    });
    register_interface("resetSiteSettings"sv, [this](auto const& data) {
        reset_site_settings(data);
    });
    register_interface("loadPasswords"sv, [this](auto const&) {
        load_passwords();
    });
    register_interface("setOfferLoginsInPrivateWindows"sv, [](auto const& data) {
        if (data.is_bool())
            Application::settings().set_offer_logins_in_private_windows(data.as_bool());
    });
    register_interface("setPasswordLeakCheck"sv, [this](auto const& data) {
        if (!data.is_bool())
            return;
        Application::settings().set_password_leak_check(data.as_bool());
        // NB: Turning the check off forgets what it found as well.
        if (!data.as_bool())
            PasswordLeakCheck::the().forget();
        load_passwords();
    });
    register_interface("checkPasswordLeaks"sv, [this](auto const&) {
        check_password_leaks();
    });
    register_interface("revealPassword"sv, [this](auto const& data) {
        reveal_password(data);
    });
    register_interface("copyPassword"sv, [this](auto const& data) {
        copy_password(data);
    });
    register_interface("editPassword"sv, [this](auto const& data) {
        edit_password(data);
    });
    register_interface("renamePasskey"sv, [this](auto const& data) {
        rename_passkey(data);
    });
    register_interface("deletePassword"sv, [this](auto const& data) {
        delete_password(data);
    });
    register_interface("allowSavingPasswordsOn"sv, [this](auto const& data) {
        allow_saving_passwords_on(data);
    });
    register_interface("unlockPasswords"sv, [this](auto const& data) {
        unlock_passwords(data);
    });
    register_interface("setMasterPassword"sv, [this](auto const& data) {
        set_master_password(data);
    });
    register_interface("removeMasterPassword"sv, [this](auto const&) {
        remove_master_password();
    });
    register_interface("loadAddresses"sv, [this](auto const&) {
        load_addresses();
    });
    register_interface("saveAddress"sv, [this](auto const& data) {
        save_address(data);
    });
    register_interface("deleteAddress"sv, [this](auto const& data) {
        delete_address(data);
    });
    register_interface("loadPasskeys"sv, [this](auto const&) {
        load_passkeys();
    });
    register_interface("deletePasskey"sv, [this](auto const& data) {
        delete_passkey(data);
    });
    register_interface("loadSiteData"sv, [this](auto const&) {
        load_site_data();
    });
    register_interface("deleteSiteData"sv, [this](auto const& data) {
        delete_site_data(data);
    });
    register_interface("setGlobalPrivacyControl"sv, [this](auto const& data) {
        set_global_privacy_control(data);
    });
    register_interface("setBlockPopUps"sv, [](auto const& data) {
        if (data.is_bool())
            Application::settings().set_blocks_pop_ups(data.as_bool());
    });
    register_interface("setCrashReportSending"sv, [this](auto const& data) {
        set_crash_report_sending(data);
    });

    register_interface("setServicesNetworkAccessEnabled"sv, [this](auto const& data) {
        set_services_network_access_enabled(data);
    });
    register_interface("updateContentBlockerLists"sv, [this](auto const& data) {
        update_content_blocker_lists(data);
    });
    register_interface("addCustomContentBlockerSubscription"sv, [this](auto const& data) {
        add_custom_content_blocker_subscription(data);
    });
    register_interface("removeContentBlockerList"sv, [this](auto const& data) {
        remove_content_blocker_list(data);
    });
    register_interface("importLocalContentBlockerList"sv, [this](auto const& data) {
        import_local_content_blocker_list(data);
    });
    register_interface("setCustomContentBlockerFilters"sv, [this](auto const& data) {
        set_custom_content_blocker_filters(data);
    });
    register_interface("removeCustomContentBlockerFilters"sv, [this](auto const& data) {
        remove_custom_content_blocker_filters(data);
    });

    register_interface("setDNSSettings"sv, [this](auto const& data) {
        set_dns_settings(data);
    });
}

void SettingsUI::load_features()
{
    auto& application = Application::the();

    JsonObject features;
    features.set("menuBar"_string, application.supports_system_menu_bar());
    features.set("primaryPaste"_string, application.supports_clipboard_type(Application::ClipboardType::Selection));
    features.set("verticalTabs"_string, application.supports_vertical_tabs());
    features.set("geolocation"_string, Core::GeolocationProvider::is_available());
    features.set("bankingWindow"_string, !application.is_banking_profile());

    async_send_message("loadFeatures"sv, move(features));
}

JsonObject SettingsUI::serialize_settings() const
{
    auto settings_json = Application::settings().serialize_json();
    auto settings = move(settings_json.as_object());

    settings.set("defaultNewTabPageURL"sv, Settings::default_new_tab_page_url().serialize());
    settings.set("defaultTimeZone"sv, Settings::default_time_zone());

    switch (Application::the().default_browser().status()) {
    case DefaultBrowserStatus::Unknown:
        break;
    case DefaultBrowserStatus::Unavailable:
        settings.set("defaultBrowser"sv, "unavailable"_string);
        break;
    case DefaultBrowserStatus::NotDefault:
        settings.set("defaultBrowser"sv, "not-default"_string);
        break;
    case DefaultBrowserStatus::Default:
        settings.set("defaultBrowser"sv, "default"_string);
        break;
    }

    // The sites the user allowed or blocked, for each permission.
    JsonObject site_settings;
    site_settings.set("autoplay"sv, settings.get("autoplay"sv).value());
    for (auto name : Web::Permissions::PERMISSION_NAMES) {
        JsonArray sites;
        for (auto const& site : Application::default_session().permission_manager->site_decisions(name)) {
            JsonObject entry;
            entry.set("filter"sv, site.origin.serialize());
            switch (site.decision) {
            case PermissionDecision::Allow:
                entry.set("policy"sv, "allow"_string);
                break;
            case PermissionDecision::AllowOnce:
                entry.set("policy"sv, "allow-once"_string);
                break;
            case PermissionDecision::Block:
                entry.set("policy"sv, "block"_string);
                break;
            }
            sites.must_append(move(entry));
        }

        JsonObject setting;
        setting.set("policy"sv, Application::settings().permission_policy(name) == PermissionPolicy::Block ? "block"sv : "ask"sv);
        setting.set("siteFilters"sv, move(sites));
        site_settings.set(Web::Permissions::to_string(name), move(setting));
    }

    settings.set("siteSettings"sv, move(site_settings));

    JsonArray config_variables;
    for (auto const& variable : config_variable_definitions()) {
        if (!should_show_config_variable(variable.id))
            continue;

        JsonObject variable_object;
        variable_object.set("name"sv, variable.name);
        variable_object.set("title"sv, variable.title);
        variable_object.set("description"sv, variable.description);
        variable_object.set("type"sv, config_variable_type_to_string(variable.default_value.type()));
        if (variable.array_element_type.has_value())
            variable_object.set("elementType"sv, config_variable_type_to_string(*variable.array_element_type));
        variable_object.set("defaultValue"sv, variable.default_value);
        variable_object.set("value"sv, Application::settings().config_variable(variable.id));
        if (variable.id == ConfigVariableID::MaximumDiskCacheSize)
            variable_object.set("hint"sv, MUST(String::formatted("Derzeit gilt: {} MiB.", Application::request_server_manager().maximum_disk_cache_size() / MiB)));

        config_variables.must_append(move(variable_object));
    }

    settings.set("configVariableDefinitions"sv, move(config_variables));

    JsonArray lists;
    for (auto const& list : Application::settings().content_blocker_lists()) {
        JsonObject object;
        object.set("identifier"sv, list.identifier);
        object.set("name"sv, list.name);
        object.set("description"sv, list.description);
        object.set("url"sv, list.url.has_value() ? JsonValue(list.url->serialize()) : JsonValue {});
        object.set("builtIn"sv, list.built_in);
        object.set("languageSpecific"sv, list.language_specific);
        object.set("enabled"sv, list.enabled);
        auto updated = Application::the().content_blocker_list_last_updated_at(list.identifier);
        object.set("lastUpdatedAt"sv, updated.has_value() ? JsonValue(updated->milliseconds_since_epoch()) : JsonValue {});
        lists.must_append(move(object));
    }
    settings.set("contentBlockerLists"sv, move(lists));
    settings.set("contentBlockerListUpdateInProgress"sv, Application::the().content_blocker_list_update_in_progress());
    JsonArray run;
    for (auto const& status : Application::the().content_blocker_update_run()) {
        using State = Application::SafeBrowsingFeedStatus::State;
        JsonObject list;
        list.set("name"sv, status.name);
        list.set("state"sv, status.state == State::Waiting ? "waiting"sv : status.state == State::Loading ? "loading"sv : status.state == State::Updated ? "updated"sv : status.state == State::AlreadyCurrent ? "current"sv : "failed"sv);
        list.set("rules"sv, status.rules);
        if (status.updated_at.has_value())
            list.set("updatedAt"sv, status.updated_at->milliseconds_since_epoch());
        if (!status.error.is_empty())
            list.set("error"sv, status.error);
        run.must_append(move(list));
    }
    settings.set("contentBlockerUpdateRun"sv, move(run));

    return settings;
}

void SettingsUI::send_download_settings(Optional<StringView> problem)
{
    auto& application = Application::the();
    auto const& settings = Application::settings();
    auto display = [](ByteString const& directory) {
        return String::from_byte_string(download_directory_for_display(directory)).value_or({});
    };

    JsonObject status;
    status.set("directory"sv, display(application.download_directory()));
    status.set("defaultDirectory"sv, display(Core::StandardPaths::downloads_directory()));
    status.set("isDefault"sv, settings.download_directory().is_empty() || application.chosen_download_directory_is_unavailable());
    status.set("chosenUnavailable"sv, application.chosen_download_directory_is_unavailable());
    if (application.chosen_download_directory_is_unavailable())
        status.set("chosenDirectory"sv, display(settings.download_directory().to_byte_string()));
    status.set("askWhereToSave"sv, settings.asks_where_to_save_downloads());
    if (problem.has_value())
        status.set("problem"sv, *problem);
    async_send_message("downloadSettings"sv, move(status));
}

void SettingsUI::load_current_settings()
{
    m_current_settings = serialize_settings();
    async_send_message("loadSettings"sv, *m_current_settings);
}

void SettingsUI::broadcast_settings_change()
{
    if (!m_current_settings.has_value() || m_settings_change_scheduled)
        return;
    m_settings_change_scheduled = true;

    // Defer to allow the current handler to finish, including any downloads started after changing a setting.
    Core::deferred_invoke([weak_this = make_weak_ptr<SettingsUI>()] {
        auto* self = weak_this.ptr();
        if (!self)
            return;

        auto settings = self->serialize_settings();
        JsonObject changes;

        settings.for_each_member([&](auto const& name, auto const& value) {
            auto previous = self->m_current_settings->get(name);
            if (!previous.has_value() || !previous->equals(value))
                changes.set(name, value);
        });

        self->m_current_settings->for_each_member([&](auto const& name, auto const&) {
            if (!settings.has(name))
                changes.set(name, JsonValue {});
        });
        self->m_current_settings = move(settings);
        self->m_settings_change_scheduled = false;

        if (!changes.is_empty())
            self->async_send_message("loadSettings"sv, changes);
    });
}

void SettingsUI::complete_first_run(JsonValue const&)
{
    auto& settings = Application::settings();

    if (auto result = settings.complete_first_run(); result.is_error()) {
        async_send_message("firstRunError"sv, "Deine Einstellungen konnten nicht gespeichert werden. Bitte versuche es erneut."_string);
        return;
    }

    async_send_message("firstRunCompleted"sv, settings.new_tab_page_url().serialize());
}

void SettingsUI::make_default_browser(JsonValue const&)
{
    Application::the().default_browser().make_default([weak_this = make_weak_ptr<SettingsUI>()](MakeDefaultBrowserResult const& result) {
        auto self = weak_this.strong_ref();
        if (!self)
            return;

        if (!result.failed) {
            self->async_send_message("defaultBrowserResult"sv, JsonValue {});
            return;
        }

        auto failure = result.system_message.has_value()
            ? MUST(String::formatted("Dumango Browser konnte nicht als Standardbrowser festgelegt werden. Das System meldete: {}", *result.system_message))
            : "Dumango Browser konnte nicht als Standardbrowser festgelegt werden. Wähle ihn stattdessen in deinen Systemeinstellungen aus."_string;
        self->async_send_message("defaultBrowserResult"sv, move(failure));
    });
}

void SettingsUI::set_new_tab_page_url(JsonValue const& new_tab_page_url)
{
    if (!new_tab_page_url.is_string())
        return;

    auto parsed_new_tab_page_url = URL::Parser::basic_parse(new_tab_page_url.as_string());
    if (!parsed_new_tab_page_url.has_value())
        return;

    Application::settings().set_new_tab_page_url(parsed_new_tab_page_url.release_value());
}

void SettingsUI::set_restore_previous_session(JsonValue const& restore_previous_session)
{
    if (!restore_previous_session.is_bool())
        return;

    Application::settings().set_restore_previous_session(restore_previous_session.as_bool());
}

void SettingsUI::set_languages(JsonValue const& languages)
{
    auto parsed_languages = Settings::parse_json_languages(languages);
    Application::settings().set_languages(move(parsed_languages));
}

void SettingsUI::set_appearance(JsonValue const& appearance)
{
    auto parsed_appearance = Settings::parse_appearance(appearance);
    Application::settings().set_appearance(parsed_appearance);
}

void SettingsUI::set_font_settings(JsonValue const& font_settings)
{
    Application::settings().set_font_settings(FontSettings::parse(font_settings));
}

void SettingsUI::load_font_families()
{
    JsonArray families;
    for (auto const& family : installed_font_families())
        families.must_append(family);
    async_send_message("fontFamilies"sv, move(families));
}

void SettingsUI::set_content_settings(JsonValue const& content_settings)
{
    auto& settings = Application::settings();
    auto parsed_content_settings = Settings::parse_content_settings(content_settings);
    auto const& current_content_settings = settings.content_settings();

    // Host choices change through their own controls, independently of edits to the default.
    parsed_content_settings.zoom_per_host = current_content_settings.zoom_per_host;
    parsed_content_settings.force_dark_per_host = current_content_settings.force_dark_per_host;

    Application::settings().set_content_settings(move(parsed_content_settings));
}

void SettingsUI::reset_host_setting(JsonValue const& data)
{
    if (!data.is_object())
        return;

    auto setting = data.as_object().get_string("setting"sv);
    auto host = data.as_object().get_string("host"sv);
    if (data.as_object().has("host"sv) && !host.has_value())
        return;

    auto host_view = host.map([](auto const& value) { return value.bytes_as_string_view(); });

    if (setting == "zoom"sv)
        Application::settings().reset_host_setting(HostSetting::Zoom, host_view);
    else if (setting == "force-dark"sv)
        Application::settings().reset_host_setting(HostSetting::ForceDark, host_view);
}

void SettingsUI::set_tab_settings(JsonValue const& tab_settings)
{
    auto& settings = Application::settings();
    auto parsed_tab_settings = Settings::parse_tab_settings(tab_settings);
    auto const& current_tab_settings = settings.tab_settings();

    // Collapsed/expanded vertical tabs and their width are not controlled by the settings UI. Don't overwrite them.
    parsed_tab_settings.vertical_tabs_expanded = current_tab_settings.vertical_tabs_expanded;
    parsed_tab_settings.vertical_tabs_expanded_width = current_tab_settings.vertical_tabs_expanded_width;
    // NB: The sites kept active are added and removed one at a time, so a page that sends the other tab settings, such
    //     as the welcome page, never changes them.
    parsed_tab_settings.keep_active_sites = current_tab_settings.keep_active_sites;

    // NB: A sidebar layout picked on the welcome page opens expanded, so the choice shows in the window at once.
    if (host() == "welcome"sv && parsed_tab_settings.vertical_tabs_enabled)
        parsed_tab_settings.vertical_tabs_expanded = true;

    settings.set_tab_settings(parsed_tab_settings);
}

void SettingsUI::set_site_kept_active(JsonValue const& value)
{
    if (!value.is_object())
        return;
    auto site = value.as_object().get_string("site"sv);
    auto keep_active = value.as_object().get_bool("keepActive"sv);
    if (!site.has_value() || !keep_active.has_value())
        return;
    if (auto result = Application::settings().set_site_kept_active(*site, *keep_active); result.is_error())
        dbgln("Unable to change whether {} is kept active: {}", *site, result.error());
}

void SettingsUI::set_browsing_behavior(JsonValue const& browsing_behavior)
{
    auto parsed_browsing_behavior = Settings::parse_browsing_behavior(browsing_behavior);
    Application::settings().set_browsing_behavior(parsed_browsing_behavior);
}

void SettingsUI::set_config_variable(JsonValue const& variable)
{
    if (!variable.is_object())
        return;

    auto name = variable.as_object().get_string("name"sv);
    auto value = variable.as_object().get("value"sv);
    if (!name.has_value() || !value.has_value())
        return;

    Application::settings().set_config_variable(*name, *value);
}

void SettingsUI::load_available_engines()
{
    JsonArray search_engines;
    for (auto const& engine : WebView::builtin_search_engines()) {
        JsonObject object;
        object.set("name"sv, engine.name);
        object.set("supportsSuggestions"sv, engine.suggestions_url.has_value());
        search_engines.must_append(move(object));
    }

    JsonObject engines;
    engines.set("search"sv, move(search_engines));

    async_send_message("loadEngines"sv, move(engines));
}

void SettingsUI::set_search_engine_settings(JsonValue const& data)
{
    if (!data.is_object())
        return;

    auto engine = data.as_object().get("engine"sv);
    auto suggestions = data.as_object().get_bool("suggestions"sv);
    if (!engine.has_value() || (!engine->is_null() && !engine->is_string()) || !suggestions.has_value())
        return;

    auto& settings = Application::settings();
    SearchEngineSettings search_engine_settings;
    if (engine->is_string())
        search_engine_settings.engine = settings.find_search_engine_by_name(engine->as_string());
    search_engine_settings.suggestions = *suggestions;
    settings.set_search_engine_settings(move(search_engine_settings));
}

void SettingsUI::add_custom_search_engine(JsonValue const& search_engine)
{
    if (auto custom_engine = Settings::parse_custom_search_engine(search_engine); custom_engine.has_value())
        Application::settings().add_custom_search_engine(custom_engine.release_value());
}

void SettingsUI::remove_custom_search_engine(JsonValue const& search_engine)
{
    if (auto custom_engine = Settings::parse_custom_search_engine(search_engine); custom_engine.has_value())
        Application::settings().remove_custom_search_engine(*custom_engine);
}

void SettingsUI::load_forcibly_enabled_site_settings()
{
    JsonArray site_settings;

    if (Application::web_content_options().enable_autoplay == EnableAutoplay::Yes)
        site_settings.must_append("autoplay"sv);

    async_send_message("forciblyEnableSiteSettings"sv, move(site_settings));
}

void SettingsUI::set_site_setting_policy(JsonValue const& site_setting)
{
    if (!site_setting.is_object())
        return;

    auto setting = site_setting.as_object().get_string("setting"sv);
    auto policy = site_setting.as_object().get_string("policy"sv);
    if (!setting.has_value() || !policy.has_value() || !policy->is_ascii())
        return;

    if (*setting == "autoplay"sv) {
        auto policy_utf16 = Utf16View::from_ascii(*policy);
        if (auto parsed = Web::HTML::autoplay_policy_from_string(policy_utf16); parsed.has_value())
            Application::settings().set_autoplay_policy(*parsed);
    } else if (auto name = Web::Permissions::permission_name_from_string(*setting); name.has_value()) {
        if (*policy == "ask"sv)
            Application::settings().set_permission_policy(*name, PermissionPolicy::Ask);
        else if (*policy == "block"sv)
            Application::settings().set_permission_policy(*name, PermissionPolicy::Block);
    }
}

static Optional<URL::Origin> site_setting_origin(String const& filter)
{
    auto url = URL::Parser::basic_parse(filter.bytes_as_string_view().trim_whitespace());
    if (!url.has_value() || url->origin().is_opaque())
        return {};
    return url->origin();
}

void SettingsUI::add_site_setting_filter(JsonValue const& site_setting)
{
    if (!site_setting.is_object())
        return;

    auto setting = site_setting.as_object().get_string("setting"sv);
    auto filter = site_setting.as_object().get_string("filter"sv);
    auto policy = site_setting.as_object().get_string("policy"sv);
    if (!setting.has_value() || !filter.has_value() || !policy.has_value() || !policy->is_ascii())
        return;

    auto origin = site_setting_origin(*filter);
    if (!origin.has_value())
        return;

    if (*setting == "autoplay"sv) {
        auto policy_utf16 = Utf16String::from_utf8_without_validation(*policy);
        if (auto parsed = Web::HTML::autoplay_policy_from_string(policy_utf16.utf16_view()); parsed.has_value())
            Application::settings().add_autoplay_site_filter(origin->serialize(), *parsed);
    } else if (auto name = Web::Permissions::permission_name_from_string(*setting); name.has_value()) {
        PermissionDecision decision;
        if (*policy == "allow"sv)
            decision = PermissionDecision::Allow;
        else if (*policy == "block"sv)
            decision = PermissionDecision::Block;
        else
            return;

        Application::default_session().permission_manager->set_decision(*name, *origin, decision);
    }
}

void SettingsUI::remove_site_setting_filter(JsonValue const& site_setting)
{
    if (!site_setting.is_object())
        return;

    auto setting = site_setting.as_object().get_string("setting"sv);
    auto filter = site_setting.as_object().get_string("filter"sv);
    if (!setting.has_value() || !filter.has_value())
        return;

    auto origin = site_setting_origin(*filter);
    if (!origin.has_value())
        return;

    if (*setting == "autoplay"sv) {
        Application::settings().remove_autoplay_site_filter(origin->serialize());
    } else if (auto name = Web::Permissions::permission_name_from_string(*setting); name.has_value()) {
        Application::default_session().permission_manager->set_decision(*name, *origin, {});
    }
}

void SettingsUI::remove_all_site_setting_filters(JsonValue const& site_setting)
{
    if (!site_setting.is_object())
        return;

    auto setting = site_setting.as_object().get_string("setting"sv);
    if (!setting.has_value())
        return;

    if (*setting == "autoplay"sv) {
        Application::settings().remove_all_autoplay_site_filters();
    } else if (auto name = Web::Permissions::permission_name_from_string(*setting); name.has_value()) {
        auto& manager = *Application::default_session().permission_manager;

        for (auto const& site : manager.site_decisions(*name))
            manager.set_decision(*name, site.origin, {});
    }
}

void SettingsUI::estimate_browsing_data_sizes(JsonValue const& options)
{
    if (!options.is_object())
        return;

    auto& application = Application::the();

    auto since = [&]() {
        if (auto since = options.as_object().get_integer<i64>("since"sv); since.has_value())
            return UnixDateTime::from_milliseconds_since_epoch(*since);
        return UnixDateTime::earliest();
    }();

    application.estimate_browsing_data_size_accessed_since(since)
        ->when_resolved([weak_this = make_weak_ptr<SettingsUI>()](Application::BrowsingDataSizes const& sizes) {
            JsonObject result;

            result.set("cacheSizeSinceRequestedTime"sv, sizes.cache_size_since_requested_time);
            result.set("totalCacheSize"sv, sizes.total_cache_size);

            result.set("siteDataSizeSinceRequestedTime"sv, sizes.site_data_size_since_requested_time);
            result.set("totalSiteDataSize"sv, sizes.total_site_data_size);

            if (auto self = weak_this.strong_ref())
                self->async_send_message("estimatedBrowsingDataSizes"sv, move(result));
        })
        .when_rejected([](Error const& error) {
            dbgln("Failed to estimate browsing data sizes: {}", error);
        });
}

void SettingsUI::clear_browsing_data(JsonValue const& options)
{
    if (!options.is_object())
        return;

    Application::ClearBrowsingDataOptions clear_browsing_data_options;

    if (auto since = options.as_object().get_integer<i64>("since"sv); since.has_value())
        clear_browsing_data_options.since = UnixDateTime::from_milliseconds_since_epoch(*since);

    clear_browsing_data_options.delete_cached_files = options.as_object().get_bool("cachedFiles"sv).value_or(false)
        ? Application::ClearBrowsingDataOptions::Delete::Yes
        : Application::ClearBrowsingDataOptions::Delete::No;

    clear_browsing_data_options.delete_history = options.as_object().get_bool("history"sv).value_or(false)
        ? Application::ClearBrowsingDataOptions::Delete::Yes
        : Application::ClearBrowsingDataOptions::Delete::No;

    clear_browsing_data_options.delete_download_history = options.as_object().get_bool("downloadHistory"sv).value_or(false)
        ? Application::ClearBrowsingDataOptions::Delete::Yes
        : Application::ClearBrowsingDataOptions::Delete::No;

    clear_browsing_data_options.delete_site_data = options.as_object().get_bool("siteData"sv).value_or(false)
        ? Application::ClearBrowsingDataOptions::Delete::Yes
        : Application::ClearBrowsingDataOptions::Delete::No;

    auto& application = Application::the();

    application.clear_browsing_data(clear_browsing_data_options)
        ->when_resolved([weak_this = make_weak_ptr<SettingsUI>()](Empty) {
            if (auto self = weak_this.strong_ref())
                self->async_send_message("clearedBrowsingData"sv, {});
        })
        .when_rejected([](Error const& error) {
            dbgln("Failed to clear browser data: {}", error);
        });
}

void SettingsUI::load_site_data()
{
    JsonArray sites;

    for (auto const& usage : Application::the().site_data_usage()) {
        JsonObject site;
        site.set("site"sv, usage.site);
        site.set("cookies"sv, usage.cookies);
        site.set("cookieSize"sv, usage.cookie_size);
        site.set("storageAreas"sv, usage.storage_areas);
        site.set("storageSize"sv, usage.storage_size);
        if (usage.last_cookie_access_time.has_value())
            site.set("lastAccessed"sv, usage.last_cookie_access_time->milliseconds_since_epoch());
        sites.must_append(move(site));
    }

    async_send_message("siteData"sv, move(sites));
}

void SettingsUI::load_safe_browsing()
{
    auto& application = Application::the();
    JsonObject result;
    result.set("enabled"sv, application.safe_browsing_enabled());
    result.set("listed"sv, Application::safe_browsing().listed_count());
    result.set("updating"sv, application.safe_browsing_update_in_progress());
    result.set("google"sv, application.google_safe_browsing_enabled());
    // Only whether a key is there: the key itself never reaches the page.
    result.set("googleKeyStored"sv, application.has_google_safe_browsing_key());
    result.set("googleKeyKept"sv, application.google_safe_browsing_key_kept());
    if (auto last_update = application.safe_browsing_last_update(); last_update.has_value())
        result.set("lastUpdate"sv, last_update->milliseconds_since_epoch());
    if (auto oldest_update = application.safe_browsing_oldest_update(); oldest_update.has_value())
        result.set("oldestUpdate"sv, oldest_update->milliseconds_since_epoch());
    result.set("fromSnapshot"sv, application.safe_browsing_lists_from_snapshot());
    result.set("reputationCheck"sv, application.reputation_check_setting());
    JsonArray reported;
    for (auto const& host : application.reported_phishing_hosts())
        reported.must_append(host);
    result.set("reportedHosts"sv, move(reported));
    JsonArray run;
    for (auto const& status : application.safe_browsing_update_run()) {
        using State = Application::SafeBrowsingFeedStatus::State;
        JsonObject feed;
        feed.set("name"sv, MUST(String::from_utf8(status.name)));
        feed.set("state"sv, status.state == State::Waiting ? "waiting"sv : status.state == State::Loading ? "loading"sv : status.state == State::Updated ? "updated"sv : status.state == State::AlreadyCurrent ? "current"sv : "failed"sv);
        feed.set("entries"sv, status.entries);
        if (status.updated_at.has_value())
            feed.set("updatedAt"sv, status.updated_at->milliseconds_since_epoch());
        if (!status.error.is_empty())
            feed.set("error"sv, status.error);
        run.must_append(move(feed));
    }
    result.set("run"sv, move(run));
    async_send_message("safeBrowsing"sv, move(result));
}

static StringView protection_name(ProfileKey::Protection protection)
{
    switch (protection) {
    case ProfileKey::Protection::Memory:
        return "memory"sv;
    case ProfileKey::Protection::SystemKeystore:
        return "keystore"sv;
    case ProfileKey::Protection::File:
        return "file"sv;
    case ProfileKey::Protection::MasterPassword:
        return "master"sv;
    }
    VERIFY_NOT_REACHED();
}

// The site a settings page is about, from the origin the page was opened for.
struct SettingsSite {
    URL::URL url;
    URL::Origin origin;
    String serialized_origin;
    String host;
    Optional<String> blocking_site;
};

static Optional<SettingsSite> settings_site(JsonValue const& data)
{
    auto origin_string = data.is_string() ? Optional<String> { data.as_string() } : data.is_object() ? data.as_object().get_string("origin"sv).map([](auto const& value) { return String { value }; }) : Optional<String> {};
    if (!origin_string.has_value())
        return {};
    auto url = URL::Parser::basic_parse(*origin_string);
    if (!url.has_value() || !url->scheme().is_one_of("http"sv, "https"sv) || !url->host().has_value())
        return {};
    auto origin = url->origin();
    return SettingsSite {
        .url = *url,
        .origin = origin,
        .serialized_origin = origin.serialize(),
        .host = MUST(String::from_utf8(url->serialized_host())),
        .blocking_site = Web::content_blocking_site(*url),
    };
}

static StringView decision_name(Optional<PermissionDecision> decision)
{
    if (!decision.has_value())
        return "default"sv;
    return *decision == PermissionDecision::Block ? "block"sv : "allow"sv;
}

void SettingsUI::load_site_settings(JsonValue const& data)
{
    auto site = settings_site(data);
    if (!site.has_value())
        return;
    auto& settings = Application::settings();
    auto& permissions = *Application::default_session().permission_manager;

    JsonObject result;
    result.set("origin"sv, site->serialized_origin);
    result.set("host"sv, site->host);

    // What the site keeps on this device: cookies and storage of the site and the hosts below it.
    u64 size = 0;
    size_t cookies = 0;
    JsonArray usage_sites;
    for (auto const& usage : Application::the().site_data_usage()) {
        if (usage.site != site->host && !site->host.bytes_as_string_view().ends_with(ByteString::formatted(".{}", usage.site)) && usage.site != site->blocking_site)
            continue;
        size += usage.cookie_size + usage.storage_size;
        cookies += usage.cookies;
        usage_sites.must_append(usage.site);
    }
    JsonObject usage;
    usage.set("size"sv, size);
    usage.set("cookies"sv, cookies);
    usage.set("sites"sv, move(usage_sites));
    result.set("usage"sv, move(usage));

    JsonArray permission_rows;
    for (auto name : Web::Permissions::PERMISSION_NAMES) {
        JsonObject row;
        row.set("name"sv, Web::Permissions::to_string(name));
        row.set("value"sv, decision_name(permissions.decision(name, site->origin)));
        row.set("default"sv, permissions.global_default(name) == Web::Permissions::EffectiveState::Denied ? "block"sv : "ask"sv);
        permission_rows.must_append(move(row));
    }
    result.set("permissions"sv, move(permission_rows));

    auto const& autoplay = settings.autoplay_settings();
    auto autoplay_policy = autoplay.site_filters.get(site->serialized_origin);
    result.set("autoplay"sv, autoplay_policy.has_value() ? Web::HTML::autoplay_policy_to_string(*autoplay_policy).to_utf8_but_should_be_ported_to_utf16() : "default"_string);
    result.set("autoplayDefault"sv, Web::HTML::autoplay_policy_to_string(autoplay.policy).to_utf8_but_should_be_ported_to_utf16());

    auto const& content = settings.content_settings();
    auto force_dark = content.force_dark_per_host.get(site->host);
    result.set("forceDark"sv, force_dark.has_value() ? (*force_dark ? "allow"sv : "block"sv) : "default"sv);
    result.set("forceDarkDefault"sv, content.enable_force_dark ? "allow"sv : "block"sv);
    auto choice = [&](HashMap<String, bool> const& per_host) {
        auto allowed = per_host.get(site->host);
        return allowed.has_value() ? (*allowed ? "allow"sv : "block"sv) : "default"sv;
    };
    result.set("javascript"sv, choice(content.javascript_per_host));
    result.set("cookies"sv, choice(content.cookies_per_host));
    result.set("popUps"sv, choice(content.pop_ups_per_host));

    switch (settings.site_clear_on_exit(site->host)) {
    case Settings::SiteClearOnExit::Delete:
        result.set("clearOnExit"sv, "delete"sv);
        break;
    case Settings::SiteClearOnExit::Keep:
        result.set("clearOnExit"sv, "keep"sv);
        break;
    case Settings::SiteClearOnExit::Default:
        result.set("clearOnExit"sv, "default"sv);
        break;
    }
    result.set("clearOnExitDefault"sv, settings.clear_on_exit().site_data ? "delete"sv : "keep"sv);

    if (site->blocking_site.has_value()) {
        result.set("blockingSite"sv, *site->blocking_site);
        result.set("contentBlocking"sv, settings.content_blocker_enabled_for_site(*site->blocking_site) ? "default"sv : "block"sv);
    }

    async_send_message("siteSettings"sv, move(result));
}

void SettingsUI::set_site_setting(JsonValue const& data)
{
    auto site = settings_site(data);
    if (!site.has_value())
        return;
    auto const& object = data.as_object();
    auto setting = object.get_string("setting"sv).value_or({});
    auto value = object.get_string("value"sv).value_or("default"_string);
    auto& settings = Application::settings();

    if (setting == "autoplay"sv) {
        if (auto policy = Web::HTML::autoplay_policy_from_string(Utf16String::from_utf8(value)); policy.has_value())
            settings.add_autoplay_site_filter(site->serialized_origin, *policy);
        else
            settings.remove_autoplay_site_filter(site->serialized_origin);
    } else if (setting == "forceDark"sv) {
        if (value == "default"sv)
            settings.reset_host_setting(HostSetting::ForceDark, site->host);
        else
            settings.set_force_dark_for_host(site->host, value == "allow"sv);
    } else if (setting == "javascript"sv || setting == "cookies"sv || setting == "popUps"sv) {
        auto host_setting = setting == "javascript"sv ? HostSetting::JavaScript : setting == "cookies"sv ? HostSetting::Cookies : HostSetting::PopUps;
        if (value == "default"sv)
            settings.reset_host_setting(host_setting, site->host);
        else
            settings.set_host_permission(host_setting, site->host, value == "allow"sv);
    } else if (setting == "clearOnExit"sv) {
        auto choice = value == "delete"sv ? Settings::SiteClearOnExit::Delete : value == "keep"sv ? Settings::SiteClearOnExit::Keep : Settings::SiteClearOnExit::Default;
        settings.set_site_clear_on_exit(site->host, choice);
    } else if (setting == "contentBlocking"sv) {
        if (site->blocking_site.has_value())
            (void)settings.set_content_blocker_enabled_for_site(*site->blocking_site, value != "block"sv);
    } else if (auto name = Web::Permissions::permission_name_from_string(setting); name.has_value()) {
        Optional<PermissionDecision> decision;
        if (value == "allow"sv)
            decision = PermissionDecision::Allow;
        else if (value == "block"sv)
            decision = PermissionDecision::Block;
        Application::default_session().permission_manager->set_decision(*name, site->origin, decision);
    }
    load_site_settings(site->serialized_origin);
}

void SettingsUI::load_new_tab()
{
    auto const& settings = Application::settings();
    JsonObject result;
    if (auto const& engine = settings.search_engine_settings().engine; engine.has_value())
        result.set("engine"sv, engine->name);
    // The engines the page offers in its menu, each with the site its logo comes from.
    JsonArray engines;
    for (auto const& candidate : builtin_search_engines()) {
        JsonObject object;
        object.set("name"sv, candidate.name);
        if (auto url = URL::Parser::basic_parse(candidate.query_url); url.has_value())
            object.set("site"sv, url->origin().serialize());
        engines.must_append(move(object));
    }
    result.set("engines"sv, move(engines));
    result.set("preferences"sv, settings.new_tab_preferences());
    JsonArray favorites;
    for (auto const& favorite : settings.new_tab_favorites()) {
        JsonObject object;
        object.set("url"sv, favorite.url);
        object.set("title"sv, favorite.title);
        favorites.must_append(move(object));
    }
    result.set("favorites"sv, move(favorites));
    result.set("maxFavorites"sv, Settings::maximum_new_tab_favorites);
    result.set("blocked"sv, settings.blocked_requests_total());
    async_send_message("newTab"sv, move(result));
}

void SettingsUI::load_profiles()
{
    JsonObject result;
    JsonArray profiles;
    auto manager = Application::the().profile_manager();
    result.set("available"sv, manager.has_value());
    if (manager.has_value()) {
        for (auto const& entry : manager->profiles()) {
            JsonObject profile;
            profile.set("id"sv, MUST(String::from_byte_string(entry.id)));
            profile.set("name"sv, entry.name);
            profile.set("color"sv, entry.color);
            profile.set("size"sv, entry.size);
            profile.set("isDefault"sv, entry.is_default);
            profile.set("isBanking"sv, entry.is_banking);
            profile.set("isCurrent"sv, entry.is_current);
            profile.set("isRunning"sv, entry.is_running);
            profiles.must_append(move(profile));
        }
    }
    result.set("profiles"sv, move(profiles));
    async_send_message("profiles"sv, move(result));
}

void SettingsUI::load_banking_sites()
{
    JsonArray sites;
    for (auto const& site : Application::settings().banking_sites())
        sites.must_append(site);
    JsonObject result;
    result.set("banking"sv, Application::the().is_banking_profile());
    result.set("sites"sv, move(sites));
    async_send_message("bankingSites"sv, move(result));
}

void SettingsUI::reset_site_settings(JsonValue const& data)
{
    auto site = settings_site(data);
    if (!site.has_value())
        return;
    auto& settings = Application::settings();
    Application::default_session().permission_manager->reset_origin(site->origin);
    settings.remove_autoplay_site_filter(site->serialized_origin);
    settings.reset_host_setting(HostSetting::ForceDark, site->host);
    settings.reset_host_setting(HostSetting::Zoom, site->host);
    if (site->blocking_site.has_value())
        (void)settings.set_content_blocker_enabled_for_site(*site->blocking_site, true);
    load_site_settings(site->serialized_origin);
}

void SettingsUI::load_import_sources()
{
    JsonArray sources;
    for (auto const& source : find_import_sources()) {
        JsonObject object;
        object.set("id"sv, source.id);
        object.set("name"sv, source.name);
        // NB: The passwords of Firefox can be read directly everywhere, those of a Chromium-based browser except on
        //     macOS, where its keychain keeps them.
#if defined(AK_OS_MACOS)
        object.set("passwords"sv, source.kind == ImportBrowserKind::Firefox);
#else
        object.set("passwords"sv, true);
#endif
        sources.must_append(move(object));
    }
    async_send_message("importSources"sv, move(sources));
}

static size_t count_bookmarks(JsonArray const& items)
{
    size_t count = 0;
    items.for_each([&](JsonValue const& value) {
        if (!value.is_object())
            return;
        if (auto children = value.as_object().get_array("children"sv); children.has_value())
            count += count_bookmarks(*children);
        else
            ++count;
    });
    return count;
}

// NB: The master password is asked for in the tab of the settings, as anywhere else the passwords are needed.
void SettingsUI::with_unlocked_passwords(Function<void(bool unlocked)> on_done)
{
    if (!Application::password_store().profile_key().is_locked()) {
        on_done(true);
        return;
    }
    auto* page = has_client() ? client().page(page_id()) : nullptr;
    if (!page) {
        on_done(false);
        return;
    }
    page->with_unlocked_secrets(move(on_done));
}

void SettingsUI::import_browser_data(JsonValue const& data)
{
    if (!data.is_object())
        return;
    auto const& options = data.as_object();
    // The passwords come in only once the user unlocked them; the import then starts again.
    if (options.get_bool("passwords"sv).value_or(false) && Application::password_store().profile_key().is_locked()) {
        with_unlocked_passwords([self = NonnullRefPtr { *this }, data](bool unlocked) {
            if (unlocked) {
                self->import_browser_data(data);
                return;
            }
            JsonObject result;
            result.set("id"sv, data.as_object().get_string("id"sv).value_or({}));
            result.set("error"sv, "Die Passwörter sind gesperrt. Ohne Master-Passwort wurde nichts übernommen."sv);
            self->async_send_message("browserDataImported"sv, move(result));
        });
        return;
    }
    auto id = options.get_string("id"sv).value_or({});
    JsonObject result;
    result.set("id"sv, id);

    auto sources = find_import_sources();
    auto source = sources.first_matching([&](auto const& source) { return source.id == id; });
    if (!source.has_value()) {
        result.set("error"sv, "Der Browser wurde nicht gefunden."sv);
        async_send_message("browserDataImported"sv, move(result));
        return;
    }

    JsonArray bookmarks;
    if (options.get_bool("bookmarks"sv).value_or(false)) {
        if (auto read = read_imported_bookmarks(*source); !read.is_error())
            bookmarks = read.release_value();
        else
            result.set("bookmarksError"sv, MUST(String::formatted("{}", read.error())));
    }

    // NB: The most recent visits come over, oldest first, as the history counts them in the order they happened.
    static constexpr size_t maximum_visits = 20'000;
    JsonArray history;
    if (options.get_bool("history"sv).value_or(false)) {
        if (auto read = read_imported_history(*source, maximum_visits); !read.is_error()) {
            for (auto const& visit : read.value().in_reverse()) {
                JsonObject object;
                object.set("url"sv, visit.url);
                object.set("title"sv, visit.title);
                object.set("visitedAt"sv, visit.visited_at.milliseconds_since_epoch());
                history.must_append(move(object));
            }
        } else {
            result.set("historyError"sv, MUST(String::formatted("{}", read.error())));
        }
    }

    if (options.get_bool("passwords"sv).value_or(false)) {
        auto& store = Application::password_store();
        if (store.profile_key().is_locked()) {
            result.set("passwordsError"sv, "Die Passwörter sind gesperrt. Entsperre sie zuerst mit deinem Master-Passwort."sv);
        } else if (auto read = read_imported_logins(*source); read.is_error()) {
            result.set("passwordsError"sv, MUST(String::formatted("Die Passwörter von {} ließen sich nicht lesen.", source->name)));
        } else {
            auto saved = save_imported_logins(move(read.value().logins));
            result.set("passwords"sv, saved.imported);
            result.set("passwordsSkipped"sv, saved.skipped);
            result.set("passwordsUnreadable"sv, read.value().unreadable);
        }
    }

    result.set("bookmarks"sv, count_bookmarks(bookmarks));
    result.set("history"sv, history.size());
    Application::the().import_browser_data(MUST(String::formatted("Aus {} importiert", source->name)), bookmarks, history);
    async_send_message("browserDataImported"sv, move(result));
}

// NB: A saved sign-in stays as it is; only accounts the browser does not know yet are added, sealed as every other.
SettingsUI::SavedLogins SettingsUI::save_imported_logins(Vector<ImportedLogin> logins)
{
    auto& store = Application::password_store();
    SavedLogins saved;
    for (auto& login : logins) {
        auto would_save = store.would_save(login.origin, login.username, login.password);
        if (would_save.is_error() || would_save.value() != PasswordStore::SaveResult::Saved) {
            ++saved.skipped;
            continue;
        }
        if (store.save(move(login.origin), move(login.username), login.password).is_error())
            ++saved.skipped;
        else
            ++saved.imported;
    }
    return saved;
}

void SettingsUI::import_passwords_csv(JsonValue const& data)
{
    if (data.is_string() && Application::password_store().profile_key().is_locked()) {
        with_unlocked_passwords([self = NonnullRefPtr { *this }, data](bool unlocked) {
            if (unlocked) {
                self->import_passwords_csv(data);
                return;
            }
            JsonObject result;
            result.set("error"sv, "Die Passwörter sind gesperrt. Ohne Master-Passwort wurde nichts übernommen."sv);
            self->async_send_message("passwordsImported"sv, move(result));
        });
        return;
    }
    JsonObject result;
    auto& store = Application::password_store();
    if (!data.is_string()) {
        result.set("error"sv, "Die Datei konnte nicht gelesen werden."sv);
    } else if (store.profile_key().is_locked()) {
        result.set("error"sv, "Die Passwörter sind gesperrt. Entsperre sie zuerst mit deinem Master-Passwort."sv);
    } else if (auto logins = parse_password_csv(data.as_string()); logins.is_error()) {
        result.set("error"sv, "Die Datei ist keine Passwort-Exportdatei mit den Spalten url, username und password."sv);
    } else {
        auto saved = save_imported_logins(logins.release_value());
        result.set("imported"sv, saved.imported);
        result.set("skipped"sv, saved.skipped);
    }
    async_send_message("passwordsImported"sv, move(result));
    if (host() != "welcome"sv)
        load_passwords();
}

// The passwords leave the browser only encrypted, with a password of the file's own, and only once the user has shown
// they may read them: with the master password, where there is one.
void SettingsUI::export_passwords(JsonValue const& data)
{
    auto fail = [this](StringView error) {
        JsonObject result;
        result.set("error"sv, error);
        async_send_message("passwordsExported"sv, move(result));
    };
    if (!data.is_object())
        return fail("Das hat nicht geklappt. Bitte versuche es noch einmal."sv);
    // The format: the browser's own, Bitwarden's password-protected one, or CSV, which is not encrypted at all and so
    // has to be asked for knowingly.
    auto format = data.as_object().get_string("format"sv).value_or("dumango"_string);
    if (!format.is_one_of("dumango"sv, "bitwarden"sv, "csv"sv))
        return fail("Das hat nicht geklappt. Bitte versuche es noch einmal."sv);
    auto is_csv = format == "csv"sv;
    if (is_csv && data.as_object().get_bool("unencryptedConfirmed"sv) != true)
        return fail("Bitte bestätige, dass die CSV-Datei unverschlüsselt ist."sv);
    auto file_password = data.as_object().get_string("password"sv);
    if (!is_csv && (!file_password.has_value() || file_password->bytes().size() < minimum_password_export_password_length))
        return fail(ByteString::formatted("Das Passwort für die Datei braucht mindestens {} Zeichen.", minimum_password_export_password_length));

    auto& store = Application::password_store();
    if (store.profile_key().is_locked())
        return fail("Die Passwörter sind gesperrt. Entsperre sie zuerst mit deinem Master-Passwort."sv);
    if (Application::master_password().is_set()) {
        auto master_password = data.as_object().get_string("masterPassword"sv);
        auto confirmed = master_password.has_value() ? Application::master_password().unlock(*master_password) : ErrorOr<bool> { false };
        if (confirmed.is_error() || !confirmed.value())
            return fail("Das Master-Passwort war nicht richtig."sv);
    }

    Vector<ImportedLogin> logins;
    for (auto const& login : store.logins()) {
        auto password = store.password(login.id);
        if (password.is_error())
            continue;
        logins.append({ login.origin, login.username, password.release_value() });
    }
    if (logins.is_empty())
        return fail("Es gibt keine gespeicherten Passwörter zum Exportieren."sv);

    auto encrypted = is_csv ? ErrorOr<ByteBuffer> { password_export_csv(logins) }
        : format == "bitwarden"sv ? encrypt_bitwarden_export(logins, *file_password)
                                  : encrypt_password_export(logins, *file_password);
    if (encrypted.is_error())
        return fail("Die Datei ließ sich nicht verschlüsseln."sv);

    auto file_name = UnixDateTime::now().to_byte_string(is_csv ? "Passwoerter-%Y-%m-%d-UNVERSCHLUESSELT.csv"sv
            : format == "bitwarden"sv                         ? "Passwoerter-%Y-%m-%d-bitwarden.json"sv
                                                              : "Passwoerter-%Y-%m-%d.dumango-passwords"sv);
    auto count = logins.size();
    auto is_encrypted = !is_csv;
    Application::the().path_for_downloaded_file(file_name)->when_resolved([self = NonnullRefPtr { *this }, encrypted = encrypted.release_value(), count, is_encrypted](LexicalPath const& path) {
        // NB: The file is for its owner alone, though nothing in it is readable without its password.
        auto written = [&]() -> ErrorOr<void> {
            auto file = TRY(Core::File::open(path.string(), Core::File::OpenMode::Write | Core::File::OpenMode::Truncate, 0600));
            TRY(file->write_until_depleted(encrypted.bytes()));
            return {};
        }();
        JsonObject result;
        if (written.is_error()) {
            result.set("error"sv, "Die Datei ließ sich nicht speichern."sv);
        } else {
            result.set("count"sv, count);
            result.set("fileName"sv, path.basename());
            result.set("encrypted"sv, is_encrypted);
        }
        self->async_send_message("passwordsExported"sv, move(result));
    }).when_rejected([self = NonnullRefPtr { *this }](auto const&) {
        JsonObject result;
        result.set("cancelled"sv, true);
        self->async_send_message("passwordsExported"sv, move(result));
    });
}

void SettingsUI::import_password_export(JsonValue const& data)
{
    auto finish = [this](JsonObject result) {
        async_send_message("passwordExportImported"sv, move(result));
        if (host() != "welcome"sv)
            load_passwords();
    };
    JsonObject result;
    if (!data.is_object()) {
        result.set("error"sv, "Die Datei konnte nicht gelesen werden."sv);
        return finish(move(result));
    }
    auto contents = data.as_object().get_string("contents"sv);
    auto file_password = data.as_object().get_string("password"sv);
    if (!contents.has_value() || !file_password.has_value()) {
        result.set("error"sv, "Die Datei konnte nicht gelesen werden."sv);
        return finish(move(result));
    }
    if (Application::password_store().profile_key().is_locked()) {
        with_unlocked_passwords([self = NonnullRefPtr { *this }, data](bool unlocked) {
            if (unlocked) {
                self->import_password_export(data);
                return;
            }
            JsonObject result;
            result.set("error"sv, "Die Passwörter sind gesperrt. Ohne Master-Passwort wurde nichts übernommen."sv);
            self->async_send_message("passwordExportImported"sv, move(result));
        });
        return;
    }

    // NB: A password-protected export of Bitwarden opens as well.
    auto logins = is_bitwarden_export(contents->bytes()) ? decrypt_bitwarden_export(contents->bytes(), *file_password)
                                                          : decrypt_password_export(contents->bytes(), *file_password);
    if (logins.is_error()) {
        result.set("error"sv, logins.error() == PasswordExportError::WrongPassword
                ? "Das Passwort der Datei war nicht richtig."sv
                : "Die Datei ist weder eine Passwort-Sicherung von Dumango Browser noch ein passwortgeschützter Export von Bitwarden."sv);
        return finish(move(result));
    }
    auto saved = save_imported_logins(logins.release_value());
    result.set("imported"sv, saved.imported);
    result.set("skipped"sv, saved.skipped);
    finish(move(result));
}

// What an extension may do, in words, for the list and for the question before it is installed.
static JsonArray describe_extension_access(ExtensionManifest const& manifest)
{
    JsonArray access;
    Vector<String> hosts = manifest.host_permissions;
    for (auto const& script : manifest.content_scripts) {
        for (auto const& pattern : script.matches) {
            if (!hosts.contains_slow(pattern))
                hosts.append(pattern);
        }
    }
    auto all_sites = any_of(hosts, [](auto const& pattern) {
        return pattern == "<all_urls>"sv || pattern.bytes_as_string_view().starts_with("*://*/"sv) || pattern.bytes_as_string_view().starts_with("https://*/"sv) || pattern.bytes_as_string_view().starts_with("http://*/"sv);
    });
    if (all_sites)
        access.must_append("Inhalte aller Websites lesen und ändern"_string);
    else if (!hosts.is_empty())
        access.must_append(MUST(String::formatted("Inhalte dieser Websites lesen und ändern: {}", MUST(String::join(", "sv, hosts)))));
    auto has = [&](StringView permission) { return manifest.permissions.contains_slow(MUST(String::from_utf8(permission))); };
    if (has("tabs"sv))
        access.must_append("Adressen und Titel deiner Tabs sehen"_string);
    if (has("storage"sv) || has("unlimitedStorage"sv))
        access.must_append("Eigene Daten im Profil speichern"_string);
    if (has("clipboardWrite"sv) || has("clipboardRead"sv))
        access.must_append("Die Zwischenablage nutzen"_string);
    if (has("notifications"sv))
        access.must_append("Benachrichtigungen zeigen"_string);
    return access;
}

static JsonObject describe_extension(String const& id, ExtensionManifest const& manifest)
{
    JsonObject object;
    object.set("id"sv, id);
    object.set("name"sv, manifest.name);
    object.set("version"sv, manifest.version);
    object.set("description"sv, manifest.description);
    object.set("manifestVersion"sv, manifest.manifest_version);
    object.set("access"sv, describe_extension_access(manifest));
    object.set("hasPopup"sv, manifest.action_popup.has_value());
    object.set("hasOptions"sv, manifest.options_page.has_value());
    return object;
}

void SettingsUI::load_extensions()
{
    auto& store = Application::extension_store();
    JsonArray extensions;
    for (auto const& extension : store.extensions()) {
        auto object = describe_extension(extension.id, extension.manifest);
        object.set("enabled"sv, extension.enabled);
        // NB: The icon goes to the page as a data URL, if it is a small image.
        if (extension.manifest.icon.has_value()) {
            auto path = extension.manifest.icon->bytes_as_string_view();
            auto type = path.ends_with(".png"sv, CaseSensitivity::CaseInsensitive) ? "image/png"sv : path.ends_with(".svg"sv, CaseSensitivity::CaseInsensitive) ? "image/svg+xml"sv : ""sv;
            if (!type.is_empty()) {
                if (auto bytes = store.read_file(extension.id, path); !bytes.is_error() && bytes.value().size() <= 256 * KiB) {
                    if (auto encoded = encode_base64(bytes.value()); !encoded.is_error())
                        object.set("icon"sv, MUST(String::formatted("data:{};base64,{}", type, encoded.value())));
                }
            }
        }
        // NB: What the user granted later, which they can take back here.
        JsonArray granted;
        if (!extension.granted_host_permissions.is_empty())
            granted.must_append(MUST(String::formatted("Inhalte dieser Websites lesen und ändern: {}", MUST(String::join(", "sv, extension.granted_host_permissions)))));
        for (auto const& permission : extension.granted_permissions)
            granted.must_append(MUST(String::formatted("Berechtigung „{}“", permission)));
        object.set("granted"sv, move(granted));
        extensions.must_append(move(object));
    }
    async_send_message("extensions"sv, move(extensions));
}

void SettingsUI::install_extension(JsonValue const& data, InstallStep step)
{
    JsonObject result;
    auto fail = [&](StringView message) {
        result.set("error"sv, MUST(String::from_utf8(message)));
        async_send_message(step == InstallStep::Inspect ? "extensionInspected"sv : "extensionInstalled"sv, move(result));
    };
    if (!data.is_object())
        return;
    if (Application::the().is_banking_profile())
        return fail("Im Banking-Fenster laufen keine Erweiterungen."sv);
    auto encoded = data.as_object().get_string("data"sv);
    // NB: The page sends the file as base64; an extension of more than 32 MB is not one the browser takes.
    if (!encoded.has_value() || encoded->bytes().size() > 44 * MiB)
        return fail("Die Datei ist zu groß."sv);
    auto archive = decode_base64(encoded->bytes_as_string_view());
    if (archive.is_error())
        return fail("Die Datei konnte nicht gelesen werden."sv);
    if (step == InstallStep::Inspect) {
        auto files = read_extension_archive(archive.value());
        if (files.is_error())
            return fail("Die Datei ist keine gültige Erweiterung."sv);
        auto manifest = ExtensionManifest::parse(files.value());
        if (manifest.is_error())
            return fail("Das Manifest der Erweiterung ist ungültig oder wird nicht unterstützt."sv);
        result = describe_extension({}, manifest.value());
        // NB: An extension with the same name replaces the installed one and keeps its data, so the user is told which
        //     one, and must say so once more when installing.
        if (auto installed = Application::extension_store().find(extension_id_of(manifest.value())); installed.has_value()) {
            JsonObject replaces;
            replaces.set("name"sv, installed->manifest.name);
            replaces.set("version"sv, installed->manifest.version);
            replaces.set("access"sv, describe_extension_access(installed->manifest));
            result.set("replaces"sv, move(replaces));
        }
        async_send_message("extensionInspected"sv, move(result));
        return;
    }
    // NB: A page that skipped the question does not replace an installed extension.
    {
        auto files = read_extension_archive(archive.value());
        if (files.is_error())
            return fail("Die Datei ist keine gültige Erweiterung."sv);
        auto manifest = ExtensionManifest::parse(files.value());
        if (manifest.is_error())
            return fail("Die Datei ist keine gültige Erweiterung."sv);
        auto replaces = Application::extension_store().find(extension_id_of(manifest.value())).has_value();
        if (replaces && !data.as_object().get_bool("replace"sv).value_or(false))
            return fail("Die Erweiterung wurde nicht ersetzt."sv);
    }
    auto id = Application::extension_store().install(archive.value());
    if (id.is_error())
        return fail("Die Erweiterung konnte nicht installiert werden."sv);
    result.set("id"sv, id.value());
    Application::extension_host().did_install_extension(id.value());
    async_send_message("extensionInstalled"sv, move(result));
    load_extensions();
}

void SettingsUI::load_push_subscriptions()
{
    JsonArray subscriptions;
    for (auto const& subscription : Application::push_service().subscriptions()) {
        JsonObject object;
        object.set("scope"sv, subscription.scope.serialize());
        object.set("createdAt"sv, subscription.created_at.milliseconds_since_epoch());
        subscriptions.must_append(move(object));
    }
    JsonObject state;
    state.set("enabled"sv, Application::settings().push_messages_enabled());
    state.set("subscriptions"sv, move(subscriptions));
    async_send_message("pushSubscriptions"sv, move(state));
}

void SettingsUI::load_web_apps()
{
    JsonArray apps;
    for (auto const& app : Application::web_app_store().apps()) {
        JsonObject object;
        object.set("id"sv, app.id);
        object.set("name"sv, app.name);
        object.set("startUrl"sv, app.start_url.serialize());
        apps.must_append(move(object));
    }
    async_send_message("webApps"sv, move(apps));
}

void SettingsUI::load_passwords()
{
    auto& store = Application::password_store();
    JsonArray logins;
    for (auto const& login : store.logins()) {
        JsonObject object;
        object.set("id"sv, login.id);
        object.set("site"sv, login.origin);
        object.set("username"sv, login.username);
        object.set("changedAt"sv, login.changed_at.milliseconds_since_epoch());
        if (login.last_used_at.has_value())
            object.set("lastUsedAt"sv, login.last_used_at->milliseconds_since_epoch());
        // NB: A password changed since the check is not known to be found anymore.
        if (auto const& leaks = PasswordLeakCheck::the().last_result(); leaks.has_value() && login.changed_at <= leaks->finished_at) {
            if (auto count = leaks->leaked.get(login.id); count.has_value())
                object.set("leakCount"sv, *count);
        }
        logins.must_append(move(object));
    }
    JsonArray never_saved;
    for (auto const& origin : store.never_saved_origins())
        never_saved.must_append(origin);

    JsonObject result;
    result.set("logins"sv, move(logins));
    result.set("neverSaved"sv, move(never_saved));
    result.set("protection"sv, protection_name(store.profile_key().protection()));
    result.set("locked"sv, Application::the().secrets_are_locked());
    result.set("masterPasswordSet"sv, Application::master_password().is_set());
    result.set("minimumLength"sv, MasterPassword::minimum_length);
    result.set("systemUnlockAvailable"sv, SystemAuthentication::is_available() && SystemKeystore::is_available() && !Application::the().is_banking_profile());
    result.set("unlockWithSystem"sv, Application::settings().unlock_with_system());
    result.set("leakCheck"sv, Application::settings().password_leak_check());
    result.set("offerInPrivateWindows"sv, Application::settings().offer_logins_in_private_windows());
    result.set("leakCheckRunning"sv, PasswordLeakCheck::the().is_running());
    if (auto const& leaks = PasswordLeakCheck::the().last_result(); leaks.has_value()) {
        result.set("leakCheckedAt"sv, leaks->finished_at.milliseconds_since_epoch());
        result.set("leakCheckFailed"sv, leaks->failed);
        result.set("leakCheckChecked"sv, leaks->checked);
    }
    async_send_message("passwords"sv, move(result));
}

void SettingsUI::check_password_leaks()
{
    auto& check = PasswordLeakCheck::the();
    if (!Application::settings().password_leak_check() || Application::the().secrets_are_locked() || check.is_running())
        return;

    auto& store = Application::password_store();
    Vector<std::pair<String, String>> passwords;
    for (auto const& login : store.logins()) {
        auto password = store.password(login.id);
        if (password.is_error() || password.value().is_empty())
            continue;
        passwords.append({ login.id, password.release_value() });
    }

    auto weak_this = make_weak_ptr<SettingsUI>();
    check.start(
        move(passwords),
        [weak_this](size_t checked, size_t total) {
            if (auto* self = weak_this.ptr()) {
                JsonObject progress;
                progress.set("checked"sv, checked);
                progress.set("total"sv, total);
                self->async_send_message("passwordLeakProgress"sv, move(progress));
            }
        },
        [weak_this](PasswordLeakCheck::Result const&) {
            if (auto* self = weak_this.ptr())
                self->load_passwords();
        });
    load_passwords();
}

void SettingsUI::reveal_password(JsonValue const& id)
{
    if (!id.is_string())
        return;
    auto password = Application::password_store().password(id.as_string());
    if (password.is_error())
        return;
    JsonObject result;
    result.set("id"sv, id.as_string());
    result.set("password"sv, password.release_value());
    async_send_message("passwordRevealed"sv, move(result));
}

void SettingsUI::copy_password(JsonValue const& id)
{
    if (!id.is_string())
        return;
    auto password = Application::password_store().password(id.as_string());
    if (password.is_error())
        return;
    Application::the().set_clipboard_text(password.value());

    // NB: A password left on the clipboard would be pasted anywhere later, so it goes after a while unless the user
    //     copied something else.
    static RefPtr<Core::Timer> s_clear_timer;
    s_clear_timer = Core::Timer::create_single_shot(AK::Duration::from_seconds(45), [password = password.release_value()] {
        if (Application::the().clipboard_text() == Utf16String::from_utf8(password))
            Application::the().set_clipboard_text({});
        s_clear_timer = nullptr;
    });
    s_clear_timer->start();
    async_send_message("passwordCopied"sv, id);
}

void SettingsUI::edit_password(JsonValue const& data)
{
    if (!data.is_object())
        return;
    auto const& object = data.as_object();
    auto id = object.get_string("id"sv);
    auto username = object.get_string("username"sv).value_or({});
    auto password = object.get_string("password"sv).value_or({});
    JsonObject result;
    if (!id.has_value()) {
        result.set("ok"sv, false);
    } else if (auto edited = Application::password_store().edit(*id, username, password); edited.is_error()) {
        result.set("ok"sv, false);
        result.set("error"sv, StringView { edited.error().string_literal() } == "The site has a sign-in with that name already"sv
                ? "Für diese Website gibt es schon eine Anmeldung mit diesem Namen."sv
                : "Die Anmeldung konnte nicht geändert werden."sv);
    } else {
        result.set("ok"sv, true);
        result.set("id"sv, *id);
    }
    async_send_message("passwordEdited"sv, move(result));
    load_passwords();
}

void SettingsUI::rename_passkey(JsonValue const& data)
{
    if (!data.is_object())
        return;
    auto id = data.as_object().get_string("id"sv);
    auto name = data.as_object().get_string("name"sv);
    if (!id.has_value() || !name.has_value())
        return;
    if (auto credential_id = decode_base64url(*id); !credential_id.is_error())
        Application::passkey_store().rename(credential_id.value(), MUST(name->trim_whitespace()));
    load_passkeys();
}

void SettingsUI::delete_password(JsonValue const& id)
{
    if (id.is_string())
        Application::password_store().remove(id.as_string());
    load_passwords();
}

void SettingsUI::allow_saving_passwords_on(JsonValue const& origin)
{
    if (origin.is_string())
        Application::password_store().set_never_saved(origin.as_string(), false);
    load_passwords();
}

void SettingsUI::unlock_passwords(JsonValue const& password)
{
    JsonObject result;
    auto unlocked = password.is_string() ? Application::the().unlock_secrets(password.as_string()) : false;
    result.set("ok"sv, !unlocked.is_error() && unlocked.value());
    load_passwords();
    async_send_message("passwordsUnlocked"sv, move(result));
}

void SettingsUI::set_master_password(JsonValue const& password)
{
    JsonObject result;
    if (!password.is_string() || password.as_string().bytes().size() < MasterPassword::minimum_length) {
        result.set("ok"sv, false);
    } else if (auto set = Application::the().set_master_password(password.as_string()); set.is_error()) {
        warnln("Unable to set the master password: {}", set.error());
        result.set("ok"sv, false);
    } else {
        result.set("ok"sv, true);
    }
    async_send_message("masterPasswordChanged"sv, move(result));
    load_passwords();
}

void SettingsUI::remove_master_password()
{
    JsonObject result;
    auto removed = Application::the().remove_master_password();
    if (removed.is_error())
        warnln("Unable to remove the master password: {}", removed.error());
    result.set("ok"sv, !removed.is_error());
    async_send_message("masterPasswordChanged"sv, move(result));
    load_passwords();
}

void SettingsUI::load_addresses()
{
    auto const& key = Application::password_store().profile_key();
    JsonObject result;
    JsonArray addresses;
    result.set("locked"sv, key.is_locked());
    if (!key.is_locked()) {
        auto saved = Application::address_store().read(key);
        if (saved.is_error())
            warnln("Unable to read the saved addresses: {}", saved.error());
        for (auto const& address : saved.is_error() ? Vector<SavedAddress> {} : saved.release_value()) {
            JsonObject object;
            object.set("id"sv, address.id);
            object.set("name"sv, address.name);
            object.set("organization"sv, address.organization);
            object.set("street"sv, address.street);
            object.set("postalCode"sv, address.postal_code);
            object.set("city"sv, address.city);
            object.set("country"sv, address.country);
            object.set("email"sv, address.email);
            object.set("telephone"sv, address.telephone);
            addresses.must_append(move(object));
        }
    }
    result.set("addresses"sv, move(addresses));
    async_send_message("addresses"sv, move(result));
}

void SettingsUI::save_address(JsonValue const& data)
{
    JsonObject result;
    auto const& key = Application::password_store().profile_key();
    if (!data.is_object()) {
        result.set("error"sv, "Die Adresse ließ sich nicht speichern."sv);
    } else if (key.is_locked()) {
        result.set("error"sv, "Die Passwörter sind gesperrt. Entsperre sie zuerst mit deinem Master-Passwort."sv);
    } else {
        auto const& object = data.as_object();
        auto field = [&](StringView name) { return object.get_string(name).value_or({}); };
        SavedAddress address {
            .id = field("id"sv),
            .name = field("name"sv),
            .organization = field("organization"sv),
            .street = field("street"sv),
            .postal_code = field("postalCode"sv),
            .city = field("city"sv),
            .country = field("country"sv),
            .email = field("email"sv),
            .telephone = field("telephone"sv),
        };
        if (auto saved = Application::address_store().save(key, move(address)); saved.is_error()) {
            warnln("Unable to save the address: {}", saved.error());
            result.set("error"sv, "Die Adresse ließ sich nicht speichern."sv);
        } else {
            result.set("ok"sv, true);
        }
    }
    async_send_message("addressSaved"sv, move(result));
    load_addresses();
}

void SettingsUI::delete_address(JsonValue const& id)
{
    auto const& key = Application::password_store().profile_key();
    if (id.is_string() && !key.is_locked()) {
        if (auto removed = Application::address_store().remove(key, id.as_string()); removed.is_error())
            warnln("Unable to delete the address: {}", removed.error());
    }
    load_addresses();
}

void SettingsUI::load_passkeys()
{
    JsonArray passkeys;
    for (auto const& passkey : Application::passkey_store().passkeys()) {
        JsonObject object;
        object.set("id"sv, MUST(encode_base64url(passkey.credential_id, AK::OmitPadding::Yes)));
        object.set("site"sv, passkey.rp_id);
        object.set("userName"sv, passkey.user_name);
        object.set("displayName"sv, passkey.user_display_name);
        object.set("createdAt"sv, passkey.created_at.milliseconds_since_epoch());
        if (passkey.last_used_at.has_value())
            object.set("lastUsedAt"sv, passkey.last_used_at->milliseconds_since_epoch());
        passkeys.must_append(move(object));
    }

    JsonObject result;
    result.set("passkeys"sv, move(passkeys));
    result.set("protection"sv, protection_name(Application::passkey_store().profile_key().protection()));
    async_send_message("passkeys"sv, move(result));
}

void SettingsUI::delete_passkey(JsonValue const& id)
{
    if (!id.is_string())
        return;
    if (auto credential_id = decode_base64url(id.as_string()); !credential_id.is_error())
        Application::passkey_store().remove(credential_id.value());
    load_passkeys();
}

// Deletes the data of each listed site, then sends the list again.
void SettingsUI::delete_site_data(JsonValue const& sites)
{
    if (!sites.is_array())
        return;

    sites.as_array().for_each([&](JsonValue const& site) {
        if (site.is_string())
            Application::delete_site_data(Application::default_session(), site.as_string());
    });

    load_site_data();
}

void SettingsUI::set_global_privacy_control(JsonValue const& global_privacy_control)
{
    if (!global_privacy_control.is_bool())
        return;

    Application::settings().set_global_privacy_control(global_privacy_control.as_bool() ? GlobalPrivacyControl::Yes : GlobalPrivacyControl::No);
}

void SettingsUI::crash_reports_changed()
{
    if (has_client())
        async_send_message("crashReportsWaiting"sv, CrashReportOutbox::the().waiting_report_count());
}

void SettingsUI::set_crash_report_sending(JsonValue const& crash_report_sending)
{
    if (!crash_report_sending.is_string())
        return;

    auto sending = crash_report_sending_from_string(crash_report_sending.as_string());
    Application::settings().set_crash_report_sending(sending);

    if (sending == CrashReportSending::NeverSend)
        CrashReportOutbox::the().discard_all();
}

void SettingsUI::set_services_network_access_enabled(JsonValue const& enabled)
{
    if (!enabled.is_bool())
        return;

    Application::settings().set_background_networking_enabled(enabled.as_bool());
}

void SettingsUI::set_filter_list_updates_enabled(JsonValue const& enabled)
{
    if (!enabled.is_bool())
        return;

    Application::settings().set_filter_list_updates_enabled(enabled.as_bool());
}

#if defined(LADYBIRD_HAS_UPDATE_CHECK)
void SettingsUI::set_update_checks_enabled(JsonValue const& enabled)
{
    if (!enabled.is_bool())
        return;

    Application::settings().set_update_checks_enabled(enabled.as_bool());
}

// The choices of the settings page; 0 turns automatic checks off.
static constexpr u32 update_check_interval_choices[] = { 60, 4 * 60, 24 * 60, 2 * 24 * 60, 7 * 24 * 60 };

void SettingsUI::set_update_check_interval(JsonValue const& value)
{
    auto minutes = value.get_integer<u32>();
    if (!minutes.has_value())
        return;
    if (*minutes == 0) {
        Application::settings().set_update_checks_enabled(false);
    } else {
        if (!any_of(ReadonlySpan<u32> { update_check_interval_choices }, [&](auto choice) { return choice == *minutes; }))
            return;
        Application::settings().set_config_variable(ConfigVariableID::UpdateCheckInterval, JsonValue { *minutes });
        Application::settings().set_update_checks_enabled(true);
    }
    load_update_status();
}

// The preferred camera is kept as its system id and its name: the id finds it again where it is stable (Windows), the
// name where the system numbers cameras by the order they were plugged in (Linux).
void SettingsUI::load_cameras()
{
    Application::the().camera_provider().list_devices([weak_this = make_weak_ptr<SettingsUI>()](Vector<CameraDevice> devices) {
        auto self = weak_this.strong_ref();
        if (!self)
            return;
        auto preferred = preferred_camera_from_settings();
        JsonArray cameras;
        bool preferred_present = false;
        auto preferred_index = preferred.has_value() ? index_of_preferred_camera(*preferred, devices) : Optional<size_t> {};
        for (size_t i = 0; i < devices.size(); ++i) {
            auto const& device = devices[i];
            JsonObject camera;
            auto value = ByteString::formatted("{}\n{}", device.id, device.label);
            camera.set("value"sv, String::from_utf8_with_replacement_character(value));
            camera.set("label"sv, String::from_utf8_with_replacement_character(device.label));
            if (preferred_index == i) {
                preferred_present = true;
                camera.set("selected"sv, true);
            }
            cameras.must_append(move(camera));
        }
        JsonObject answer;
        answer.set("cameras"sv, move(cameras));
        if (preferred.has_value()) {
            answer.set("preferredLabel"sv, String::from_utf8_with_replacement_character(preferred->label));
            answer.set("preferredPresent"sv, preferred_present);
        }
        self->async_send_message("cameras"sv, move(answer));
    });
}

void SettingsUI::set_preferred_camera(JsonValue const& value)
{
    if (!value.is_string())
        return;
    auto const& string = value.as_string();
    if (!string.is_empty() && !string.contains('\n'))
        return;
    Application::settings().set_config_variable(ConfigVariableID::PreferredCamera, JsonValue { string });
    load_cameras();
}

void SettingsUI::load_update_status()
{
    auto& settings = Application::settings();
    JsonObject status;
    status.set("version"sv, BROWSER_VERSION ""sv);
    status.set("enabled"sv, settings.update_checks_enabled());
    status.set("servicesAllowed"sv, settings.automatic_update_checks_allowed() || !settings.update_checks_enabled());
    status.set("intervalMinutes"sv, settings.config_variable_as_integer<u32>(ConfigVariableID::UpdateCheckInterval));
    status.set("releaseBuild"sv, BROWSER_IS_RELEASE_BUILD != 0);
    if (auto* update_checker = Application::the().update_checker(); update_checker && update_checker->last_check_time().has_value())
        status.set("lastCheck"sv, update_checker->last_check_time()->milliseconds_since_epoch());
    async_send_message("updateStatus"sv, move(status));
}
#endif

void SettingsUI::update_content_blocker_lists(JsonValue const&)
{
    Application::the().update_content_blocker_lists({});
    broadcast_settings_change();
}

void SettingsUI::set_content_blocker_enabled(JsonValue const& enabled)
{
    if (!enabled.is_bool())
        return;

    Application::settings().set_content_blocker_enabled(enabled.as_bool());

    if (enabled.as_bool()) {
        for (auto const& list : Application::settings().content_blocker_lists()) {
            if (list.enabled)
                Application::the().download_content_blocker_list_if_needed({}, list.identifier);
        }
    }
}

void SettingsUI::set_content_blocker_enabled_for_site(JsonValue const& value)
{
    if (!value.is_object())
        return;

    auto site = value.as_object().get_string("site"sv);
    auto enabled = value.as_object().get_bool("enabled"sv);
    if (!site.has_value() || !enabled.has_value())
        return;

    if (auto result = Application::settings().set_content_blocker_enabled_for_site(*site, *enabled); result.is_error())
        dbgln("Unable to change content blocking for {}: {}", *site, result.error());
}

void SettingsUI::set_content_blocker_list_enabled(JsonValue const& value)
{
    if (!value.is_object())
        return;

    auto identifier = value.as_object().get_string("identifier"sv);
    auto enabled = value.as_object().get_bool("enabled"sv);
    if (!identifier.has_value() || !enabled.has_value())
        return;

    Application::settings().set_content_blocker_list_enabled(*identifier, *enabled);
    if (*enabled && Application::settings().content_blocker_enabled())
        Application::the().download_content_blocker_list_if_needed({}, *identifier);
}

void SettingsUI::add_custom_content_blocker_subscription(JsonValue const& value)
{
    if (!value.is_string())
        return;

    auto url = URL::Parser::basic_parse(value.as_string());
    if (!url.has_value() || !url->scheme().is_one_of("http"sv, "https"sv)) {
        report_content_blocker_result("subscription"_string, "Gib eine HTTP- oder HTTPS-URL ein."_string);
        return;
    }

    for (auto const& subscription : Application::settings().content_blocker_lists()) {
        if (!subscription.built_in && subscription.url == url) {
            report_content_blocker_result("subscription"_string, "Abonnement bereits hinzugefügt."_string);
            return;
        }
    }

    auto identifier = Application::settings().add_content_blocker_list(url->serialize(), url);
    Application::the().download_content_blocker_list_if_needed({}, identifier);
    report_content_blocker_result("subscription"_string, "Abonnement hinzugefügt."_string);
}

void SettingsUI::remove_content_blocker_list(JsonValue const& value)
{
    if (!value.is_string())
        return;

    Application::the().remove_content_blocker_list({}, value.as_string());
}

void SettingsUI::import_local_content_blocker_list(JsonValue const& value)
{
    if (!value.is_object())
        return;

    auto name = value.as_object().get_string("name"sv);
    auto contents = value.as_object().get_string("contents"sv);
    if (!name.has_value() || name->is_empty() || !contents.has_value())
        return;

    if (auto result = Application::the().import_local_content_blocker_list(*name, *contents); result.is_error())
        report_content_blocker_result("import"_string, MUST(String::formatted("Liste konnte nicht importiert werden: {}", result.error())));
    else
        report_content_blocker_result("import"_string, MUST(String::formatted("{} importiert.", *name)));
}

void SettingsUI::set_custom_content_blocker_filters(JsonValue const& value)
{
    if (!value.is_string() || value.as_string().bytes().size() > 4 * MiB)
        return;

    Application::settings().set_custom_content_blocker_filters(value.as_string());
}

// Own rules taken out one by one, such as the elements hidden with "Element blockieren", without touching the rest.
void SettingsUI::remove_custom_content_blocker_filters(JsonValue const& value)
{
    if (!value.is_array() || value.as_array().size() > 10'000)
        return;

    Vector<String> rules;
    for (size_t index = 0; index < value.as_array().size(); ++index) {
        auto const& rule = value.as_array().at(index);
        if (!rule.is_string() || rule.as_string().bytes().size() > 64 * KiB)
            return;
        rules.append(rule.as_string());
    }
    (void)Application::settings().remove_custom_content_blocker_filters(rules);
}

void SettingsUI::report_content_blocker_result(String operation, String message)
{
    JsonObject result;
    result.set("operation"sv, move(operation));
    result.set("message"sv, move(message));
    async_send_message("contentBlockerResult"sv, result);
}

void SettingsUI::set_dns_settings(JsonValue const& dns_settings)
{
    Application::settings().set_dns_settings(Settings::parse_dns_settings(dns_settings));
}


// Whether the Certificate Transparency check runs, with the date of its log list.
void SettingsUI::send_certificate_transparency_status(Optional<CertificateTransparency::UpdateResult> result)
{
    auto data_directory = Application::the().has_profile() ? Application::profile().paths().data : ByteString {};
    auto log_list = CertificateTransparency::newest_log_list(data_directory);
    JsonObject status;
    status.set("current"sv, log_list.has_value() && CertificateTransparency::is_current(*log_list));
    if (log_list.has_value())
        status.set("date"sv, log_list->date.seconds_since_epoch() * 1000);
    if (result.has_value()) {
        using Kind = CertificateTransparency::UpdateResult::Kind;
        status.set("result"sv, result->kind == Kind::Updated ? "updated"sv : result->kind == Kind::Failed ? "failed"sv : "current"sv);
        if (!result->reason.is_empty())
            status.set("reason"sv, MUST(String::from_utf8(result->reason)));
    }
    async_send_message("certificateTransparency"sv, move(status));
}


// NB: A page showing the passwords hears at once when they lock, so it hides what it showed of them.
void SettingsUI::secrets_locked_or_unlocked()
{
    load_passwords();
    load_passkeys();
}

}
