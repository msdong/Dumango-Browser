/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/Base64.h>
#include <AK/JsonArray.h>
#include <AK/JsonObject.h>
#include <LibURL/Parser.h>
#include <UI/Qt/Application.h>
#include <UI/Qt/BrowserWindow.h>
#include <UI/Qt/CertificateDetails.h>
#include <UI/Qt/ExtensionButtons.h>
#include <UI/Qt/RemoteView.h>
#include <UI/Qt/SiteSettingsPopover.h>
#include <UI/Qt/StringUtils.h>
#include <UI/Qt/Tab.h>
#include <UI/Qt/TabBar.h>
#include <UI/Qt/WindowToolbar.h>

#include <QApplication>
#include <QBuffer>
#include <QEventLoop>
#include <QMouseEvent>
#include <QPixmap>
#include <QTimer>

namespace Ladybird {

// The commands a WebDriver test runs on the browser's own interface, which no WebDriver command reaches. They are only
// reachable with the test hooks of a WebDriver session.

static Web::WebDriver::Error command_error(StringView message)
{
    return Web::WebDriver::Error::from_code(Web::WebDriver::ErrorCode::InvalidArgument, message);
}

static BrowserWindow* window_for_handle(String const& handle)
{
    for (auto* widget : QApplication::topLevelWidgets()) {
        auto* window = qobject_cast<BrowserWindow*>(widget);
        if (!window)
            continue;
        for (int index = 0; index < window->tab_count(); ++index) {
            auto* tab = window->tab_at(index);
            if (tab && tab->is_loaded() && tab->view().handle() == handle)
                return window;
        }
    }
    return nullptr;
}

static JsonObject tab_groups_state(BrowserWindow& window)
{
    auto& tabs = window.tab_widget();
    JsonArray tab_list;
    for (int index = 0; index < window.tab_count(); ++index) {
        auto* tab = window.tab_at(index);
        JsonObject entry;
        entry.set("pinned"sv, tab->is_pinned());
        if (auto id = tab->group_id(); id.has_value()) {
            if (auto group = tabs.tab_group(*id); group.has_value()) {
                JsonObject group_object;
                group_object.set("id"sv, static_cast<i64>(group->id));
                group_object.set("title"sv, ak_string_from_qstring(group->title));
                group_object.set("color"sv, static_cast<i64>(group->color));
                group_object.set("collapsed"sv, group->collapsed);
                entry.set("group"sv, move(group_object));
            }
        }
        tab_list.must_append(move(entry));
    }
    JsonObject state;
    state.set("tabs"sv, move(tab_list));
    state.set("current"sv, tabs.current_index());
    return state;
}

Web::WebDriver::Response Application::run_browser_ui_test_command(String const& window_handle, JsonValue const& payload)
{
    auto* window = window_for_handle(window_handle);
    if (!window)
        return Web::WebDriver::Error::from_code(Web::WebDriver::ErrorCode::NoSuchWindow, "Window not found"sv);
    if (!payload.is_object())
        return command_error("The command must be an object"sv);
    auto const& object = payload.as_object();
    auto command = object.get_string("command"sv);
    if (!command.has_value())
        return command_error("The command has no name"sv);

    auto tab_argument = [&](StringView key) -> Tab* {
        auto index = object.get_integer<i32>(key);
        if (!index.has_value() || *index < 0 || *index >= window->tab_count())
            return nullptr;
        return window->tab_at(*index);
    };
    auto group_argument = [&]() -> Optional<TabGroupId> {
        auto id = object.get_integer<i64>("group"sv);
        if (!id.has_value() || *id <= 0 || !window->tab_widget().tab_group(static_cast<TabGroupId>(*id)).has_value())
            return {};
        return static_cast<TabGroupId>(*id);
    };

    if (*command == "tab-groups"sv)
        return JsonValue { tab_groups_state(*window) };

    if (*command == "open-tab"sv) {
        auto url = URL::about_blank();
        if (auto requested = object.get_string("url"sv); requested.has_value()) {
            auto parsed = URL::Parser::basic_parse(*requested);
            if (!parsed.has_value())
                return command_error("The URL can't be parsed"sv);
            url = parsed.release_value();
        }
        window->new_tab_from_url(url, Web::HTML::ActivateTab::No, BrowserWindow::TabLocation::end());
        return JsonValue { tab_groups_state(*window) };
    }

    if (*command == "group-tab"sv) {
        auto* tab = tab_argument("index"sv);
        if (!tab)
            return command_error("No tab at that index"sv);
        if (auto id = group_argument(); id.has_value()) {
            window->add_tab_to_group(*tab, *id);
        } else {
            window->add_tab_to_new_group(*tab, BrowserWindow::OpenTabGroupEditor::No);
            if (auto id = tab->group_id(); id.has_value()) {
                if (auto group = window->tab_widget().mutable_tab_group(*id); group.has_value()) {
                    if (auto title = object.get_string("title"sv); title.has_value())
                        group->title = qstring_from_ak_string(*title);
                    if (auto color = object.get_integer<u8>("color"sv); color.has_value())
                        group->color = tab_group_color_from_number(*color);
                }
                window->tab_group_changed(*id);
            }
        }
        return JsonValue { tab_groups_state(*window) };
    }

    if (*command == "ungroup-tab"sv) {
        auto* tab = tab_argument("index"sv);
        if (!tab)
            return command_error("No tab at that index"sv);
        window->remove_tab_from_group(*tab);
        return JsonValue { tab_groups_state(*window) };
    }

    if (*command == "move-tab"sv) {
        auto from = object.get_integer<i32>("from"sv);
        auto to = object.get_integer<i32>("to"sv);
        if (!from.has_value() || !to.has_value())
            return command_error("A move needs from and to"sv);
        window->move_tab_to_window(*from, *window, *to);
        return JsonValue { tab_groups_state(*window) };
    }

    if (*command == "pin-tab"sv) {
        auto* tab = tab_argument("index"sv);
        if (!tab)
            return command_error("No tab at that index"sv);
        window->pin_tab(*tab);
        return JsonValue { tab_groups_state(*window) };
    }

    // The groups of the tabs, in order, as a session keeps them, given to the tabs as when the session is restored.
    if (*command == "restore-tab-groups"sv) {
        auto groups = object.get_array("tabs"sv);
        if (!groups.has_value() || groups->size() != static_cast<size_t>(window->tab_count()))
            return command_error("The groups must be given for every tab"sv);
        for (int index = 0; index < window->tab_count(); ++index) {
            if (auto id = window->tab_at(index)->group_id(); id.has_value())
                window->ungroup_tabs(*id);
        }
        Vector<RestoredSessionTab> restored;
        for (size_t index = 0; index < groups->size(); ++index) {
            RestoredSessionTab tab { .tab_id = 0, .url = URL::about_blank(), .pinned = window->tab_at(static_cast<int>(index))->is_pinned(), .group = {} };
            if (auto const& group = groups->at(index); group.is_object()) {
                tab.group = SessionTabGroup {
                    .key = group.as_object().get_integer<i64>("key"sv).value_or(0),
                    .title = group.as_object().get_string("title"sv).value_or({}),
                    .color = group.as_object().get_integer<u8>("color"sv).value_or(0),
                    .collapsed = group.as_object().get_bool("collapsed"sv).value_or(false),
                };
            }
            restored.append(move(tab));
        }
        window->restore_tab_groups(restored);
        return JsonValue { tab_groups_state(*window) };
    }

    // Vertical tabs, in the open sidebar or the collapsed one, or horizontal tabs.
    if (*command == "set-tab-layout"sv) {
        auto layout = object.get_string("layout"sv).value_or("horizontal"_string);
        auto tab_settings = Application::settings().tab_settings();
        tab_settings.vertical_tabs_enabled = layout != "horizontal"sv;
        tab_settings.vertical_tabs_expanded = layout != "vertical-collapsed"sv;
        Application::settings().set_tab_settings(tab_settings);
        return JsonValue { tab_groups_state(*window) };
    }

    // The buttons of extensions in the toolbar; with "press", the one of that extension is pressed. "popup-image" is a
    // picture of the popup a button opened.
    if (*command == "extension-buttons"sv) {
        auto* buttons = window->toolbar().extension_buttons();
        if (!buttons)
            return command_error("The window has no buttons of extensions"sv);
        if (auto id = object.get_string("press"sv); id.has_value() && !buttons->press(*id))
            return command_error("No button of that extension"sv);
        JsonObject result;
        result.set("buttons"sv, buttons->state());
        auto* popover = buttons->popover();
        result.set("popupOpen"sv, popover && popover->isVisible());
        if (popover && popover->isVisible() && object.get_bool("popupImage"sv).value_or(false)) {
            QByteArray png;
            QBuffer buffer(&png);
            buffer.open(QIODevice::WriteOnly);
            popover->grab().save(&buffer, "PNG");
            result.set("popupImage"sv, MUST(encode_base64({ png.constData(), static_cast<size_t>(png.size()) })));
        }
        return JsonValue { move(result) };
    }

    // A picture of the whole tab bar.
    if (*command == "tab-bar-image"sv) {
        QByteArray png;
        QBuffer buffer(&png);
        buffer.open(QIODevice::WriteOnly);
        window->tab_widget().tab_bar()->grab().save(&buffer, "PNG");
        JsonObject result;
        result.set("image"sv, MUST(encode_base64({ png.constData(), static_cast<size_t>(png.size()) })));
        return JsonValue { move(result) };
    }

    // What the address field and the site settings popover say of the current page's security, and the certificate the
    // page came with. With "trust", the popover's switch marks the site trusted, or no longer.
    if (*command == "site-security"sv) {
        auto* tab = window->current_tab();
        if (!tab)
            return command_error("No current tab"sv);
        auto& popover = tab->open_site_settings_popover_for_testing();
        if (auto trust = object.get_bool("trust"sv); trust.has_value())
            popover.set_site_trusted_for_testing(*trust);
        auto security = popover.security_state();
        QByteArray png;
        if (object.get_bool("image"sv).value_or(false)) {
            // NB: The popover fades in, so the picture waits until it has.
            QEventLoop loop;
            QTimer::singleShot(400, &loop, &QEventLoop::quit);
            loop.exec();
            QBuffer buffer(&png);
            buffer.open(QIODevice::WriteOnly);
            popover.grab().save(&buffer, "PNG");
        }
        popover.close();

        JsonArray permissions;
        for (auto const& row : popover.permission_rows_for_testing()) {
            JsonObject permission;
            permission.set("name"sv, Web::Permissions::to_string(row.name));
            permission.set("value"sv, ak_string_from_qstring(row.value));
            permission.set("enabled"sv, row.enabled);
            MUST(permissions.append(move(permission)));
        }

        JsonObject result;
        result.set("notSecureWarning"sv, tab->shows_not_secure_warning());
        result.set("permissions"sv, move(permissions));
        result.set("heading"sv, ak_string_from_qstring(security.heading));
        if (security.certificate_row.has_value())
            result.set("certificateRow"sv, ak_string_from_qstring(*security.certificate_row));
        if (security.trust_row.has_value()) {
            result.set("trustRow"sv, ak_string_from_qstring(*security.trust_row));
            result.set("trusted"sv, security.trusted);
        }
        if (auto const& certificate = tab->view().page_certificate(); certificate.has_value()) {
            JsonObject summary;
            summary.set("subject"sv, MUST(String::from_byte_string(certificate->subject_common_name)));
            summary.set("organization"sv, MUST(String::from_byte_string(certificate->subject_organization)));
            summary.set("issuer"sv, MUST(String::from_byte_string(certificate->issuer_common_name)));
            summary.set("notBefore"sv, certificate->not_before);
            summary.set("notAfter"sv, certificate->not_after);
            summary.set("fingerprint"sv, MUST(String::from_byte_string(certificate->fingerprint)));
            JsonArray names;
            for (auto const& name : certificate->names)
                names.must_append(MUST(String::from_byte_string(name)));
            summary.set("names"sv, move(names));
            summary.set("trustedByException"sv, certificate->trusted_by_exception);
            result.set("certificate"sv, move(summary));
        }
        // A picture of the certificate's details, as a click on the popover's certificate row shows them.
        if (object.get_bool("dialogImage"sv).value_or(false) && tab->view().page_certificate().has_value()) {
            CertificateDetails details(nullptr, *tab->view().page_certificate());
            details.setFixedWidth(312);
            details.show();
            QByteArray details_png;
            QBuffer buffer(&details_png);
            buffer.open(QIODevice::WriteOnly);
            details.grab().save(&buffer, "PNG");
            details.close();
            result.set("dialogImage"sv, MUST(encode_base64({ details_png.constData(), static_cast<size_t>(details_png.size()) })));
        }
        if (!png.isEmpty())
            result.set("image"sv, MUST(encode_base64({ png.constData(), static_cast<size_t>(png.size()) })));
        return JsonValue { move(result) };
    }

    // What "Element blockieren" hid on the current page's site. "hide" adds rules as the dialog does, "showAgain" takes the
    // site's rules out as the context menu does, "showRule" presses the row of one rule in the site settings, and "undo"
    // presses the button of the bar that follows each of them.
    if (*command == "element-hiding"sv) {
        auto* tab = window->current_tab();
        if (!tab)
            return command_error("No current tab"sv);
        auto& view = tab->view();
        auto host = MUST(String::from_utf8(view.url().serialized_host()));
        if (auto hide = object.get_array("hide"sv); hide.has_value()) {
            Vector<String> rules;
            hide->for_each([&](JsonValue const& value) {
                if (value.is_string())
                    rules.append(value.as_string());
            });
            if (Application::settings().add_custom_content_blocker_filters(rules).is_error())
                return command_error("The rules are not valid"sv);
            if (view.on_element_hiding_rules_changed)
                view.on_element_hiding_rules_changed(rules, true);
        }
        if (object.get_bool("showAgain"sv).value_or(false)) {
            auto rules = Application::settings().element_hiding_rules_for_host(host);
            MUST(Application::settings().remove_custom_content_blocker_filters(rules));
            if (view.on_element_hiding_rules_changed)
                view.on_element_hiding_rules_changed(rules, false);
        }
        auto& popover = tab->open_site_settings_popover_for_testing();
        if (auto rule = object.get_string("showRule"sv); rule.has_value())
            popover.show_hidden_element_for_testing(qstring_from_ak_string(*rule));
        if (object.get_bool("undo"sv).value_or(false) && !tab->press_element_hiding_bar_button_for_testing(QStringLiteral("Rückgängig")))
            return command_error("No bar to take back"sv);

        JsonObject result;
        JsonArray rules;
        for (auto const& rule : Application::settings().element_hiding_rules_for_host(host))
            rules.must_append(rule);
        result.set("rules"sv, move(rules));
        if (auto message = tab->element_hiding_bar_message_for_testing(); message.has_value())
            result.set("bar"sv, ak_string_from_qstring(*message));
        if (auto count = popover.hidden_elements_count_for_testing(); count.has_value())
            result.set("popoverCount"sv, ak_string_from_qstring(*count));
        JsonArray popover_rules;
        for (auto const& rule : popover.hidden_element_rules_for_testing())
            popover_rules.must_append(ak_string_from_qstring(rule));
        result.set("popoverRules"sv, move(popover_rules));
        popover.close();
        return JsonValue { move(result) };
    }

    if (*command == "activate-tab"sv) {
        auto index = object.get_integer<i32>("index"sv);
        if (!index.has_value() || *index < 0 || *index >= window->tab_count())
            return command_error("No tab at that index"sv);
        window->activate_tab(*index);
        return JsonValue { tab_groups_state(*window) };
    }

    auto id = group_argument();
    if (!id.has_value())
        return command_error("No such group"sv);

    if (*command == "collapse-group"sv) {
        window->set_tab_group_collapsed(*id, object.get_bool("collapsed"sv).value_or(true));
        return JsonValue { tab_groups_state(*window) };
    }
    if (*command == "new-tab-in-group"sv) {
        window->new_tab_in_group(*id);
        return JsonValue { tab_groups_state(*window) };
    }
    if (*command == "ungroup"sv) {
        window->ungroup_tabs(*id);
        return JsonValue { tab_groups_state(*window) };
    }
    if (*command == "close-group"sv) {
        window->close_tab_group(*id);
        return JsonValue { tab_groups_state(*window) };
    }

    // A click on the group's chip, as the tab strip gets it.
    if (*command == "click-group-label"sv) {
        auto* tab_bar = window->tab_widget().tab_bar();
        auto rect = tab_bar->tab_group_label_geometry(*id);
        if (rect.isEmpty())
            return command_error("The group shows no chip"sv);
        auto position = QPointF(rect.center());
        auto global_position = QPointF(tab_bar->mapToGlobal(rect.center()));
        QMouseEvent press(QEvent::MouseButtonPress, position, global_position, Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(tab_bar, &press);
        QMouseEvent release(QEvent::MouseButtonRelease, position, global_position, Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
        QApplication::sendEvent(tab_bar, &release);
        return JsonValue { tab_groups_state(*window) };
    }

    // A picture of the tab strip, to check how the group shows.
    if (*command == "group-label-image"sv) {
        auto* tab_bar = window->tab_widget().tab_bar();
        auto rect = tab_bar->tab_group_label_geometry(*id);
        if (rect.isEmpty())
            return command_error("The group shows no chip"sv);
        QByteArray png;
        QBuffer buffer(&png);
        buffer.open(QIODevice::WriteOnly);
        tab_bar->grab().save(&buffer, "PNG");
        JsonObject result;
        result.set("image"sv, MUST(encode_base64({ png.constData(), static_cast<size_t>(png.size()) })));
        result.set("x"sv, rect.x());
        result.set("y"sv, rect.y());
        result.set("width"sv, rect.width());
        result.set("height"sv, rect.height());
        return JsonValue { move(result) };
    }

    return command_error("Unknown browser interface command"sv);
}

}
