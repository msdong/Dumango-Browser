/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/LexicalPath.h>
#include <AK/ScopeGuard.h>
#include <LibCore/EventLoop.h>
#include <LibCore/StandardPaths.h>
#include <LibCore/System.h>
#include <LibFileSystem/FileSystem.h>
#include <LibTest/TestCase.h>
#include <LibURL/Parser.h>
#include <LibWebCommon/WebView/Utilities.h>
#include <LibWebView/Settings.h>
#include <UI/Qt/SiteSettingsPopover.h>

#include <QCheckBox>
#include <QCoreApplication>
#include <QMenu>
#include <QLineEdit>
#include <QPushButton>
#include <QScrollArea>
#include <QTimer>

static ByteString settings_path()
{
    return LexicalPath::join(Core::StandardPaths::tempfile_directory(), ByteString::formatted("test-site-popover-{}.json", Core::System::getpid())).string();
}

static void remove_settings()
{
    if (FileSystem::exists(settings_path()))
        MUST(FileSystem::remove(settings_path(), FileSystem::RecursionMode::Disallowed));
}

static Ladybird::SiteSettingsPopover::Site site_for(String host = "example.com"_string, bool is_private = false)
{
    return {
        .origin = URL::Origin { "https"_string, URL::Host { host }, {} },
        .host_for_settings = move(host),
        .is_private = is_private,
        .favicon = {},
        .content_blocking = {},
        .permissions = {},
        .certificate = {},
    };
}

static QCheckBox& force_dark_switch(Ladybird::SiteSettingsPopover& popover)
{
    for (auto* widget : popover.findChildren<QCheckBox*>()) {
        if (widget->accessibleName() == "Dunkelmodus für diese Website erzwingen")
            return *widget;
    }
    VERIFY_NOT_REACHED();
}

static QPushButton& reset_button(Ladybird::SiteSettingsPopover& popover)
{
    for (auto* widget : popover.findChildren<QPushButton*>()) {
        if (widget->text() == "Berechtigungen zurücksetzen")
            return *widget;
    }
    VERIFY_NOT_REACHED();
}

TEST_CASE(force_dark_switch_saves_explicit_choices_and_observes_changes)
{
    remove_settings();
    ScopeGuard cleanup { remove_settings };
    auto settings = WebView::Settings::create(settings_path());
    Ladybird::SiteSettingsPopover popover(nullptr, settings);
    popover.set_site(site_for());
    auto& toggle = force_dark_switch(popover);
    EXPECT(toggle.isEnabled());
    EXPECT(!toggle.isChecked());
    EXPECT(!reset_button(popover).isEnabled());
    toggle.click();
    EXPECT(settings.force_dark_for_host("example.com"sv));
    toggle.click();
    EXPECT_EQ(settings.content_settings().force_dark_per_host.get("example.com"sv), false);
    EXPECT(reset_button(popover).isEnabled());
    settings.set_force_dark_for_host("example.com"_string, true);
    EXPECT(toggle.isChecked());
    reset_button(popover).click();
    EXPECT(!toggle.isChecked());
    EXPECT(!settings.content_settings().force_dark_per_host.contains("example.com"sv));
    EXPECT(!reset_button(popover).isEnabled());
}

TEST_CASE(private_site_controls_apply_saved_choices_without_changing_them)
{
    remove_settings();
    ScopeGuard cleanup { remove_settings };
    auto settings = WebView::Settings::create(settings_path());
    settings.set_force_dark_for_host("example.com"_string, true);
    settings.add_autoplay_site_filter("https://example.com"_string, Web::HTML::AutoplayPolicy::AllowAudioAndVideo);
    Ladybird::SiteSettingsPopover popover(nullptr, settings);
    popover.set_site(site_for("example.com"_string, true));
    auto& toggle = force_dark_switch(popover);
    EXPECT(!toggle.isEnabled());
    EXPECT(toggle.isChecked());
    toggle.click();
    reset_button(popover).click();
    EXPECT_EQ(settings.content_settings().force_dark_per_host.get("example.com"sv), true);
}

TEST_CASE(blob_site_uses_the_default_without_changing_its_origin_host_override)
{
    remove_settings();
    ScopeGuard cleanup { remove_settings };
    auto settings = WebView::Settings::create(settings_path());
    settings.set_force_dark_for_host("example.com"_string, true);
    Ladybird::SiteSettingsPopover popover(nullptr, settings);
    popover.set_site(site_for());
    EXPECT(force_dark_switch(popover).isChecked());
    auto url = URL::Parser::basic_parse("blob:https://example.com/1234"sv).release_value();
    auto site = site_for();
    site.origin = url.origin();
    site.host_for_settings = WebView::host_for_settings(url);
    popover.set_site(move(site));
    auto& toggle = force_dark_switch(popover);
    EXPECT(!toggle.isEnabled());
    EXPECT(!toggle.isChecked());
    EXPECT(!reset_button(popover).isEnabled());
    toggle.click();
    EXPECT_EQ(settings.content_settings().force_dark_per_host.get("example.com"sv), true);

    settings.add_autoplay_site_filter("https://example.com"_string, Web::HTML::AutoplayPolicy::AllowAudioAndVideo);
    EXPECT(reset_button(popover).isEnabled());
    reset_button(popover).click();
    EXPECT(settings.autoplay_settings().site_filters.is_empty());
    EXPECT_EQ(settings.content_settings().force_dark_per_host.get("example.com"sv), true);

    auto content = settings.content_settings();
    content.enable_force_dark = true;
    settings.set_content_settings(move(content));
    EXPECT(toggle.isChecked());
    EXPECT(!toggle.isEnabled());
    EXPECT_EQ(settings.content_settings().force_dark_per_host.size(), 1u);
}

TEST_CASE(canceling_autoplay_does_not_reset_force_dark)
{
    remove_settings();
    ScopeGuard cleanup { remove_settings };
    auto settings = WebView::Settings::create(settings_path());
    settings.set_force_dark_for_host("example.com"_string, true);
    Core::EventLoop event_loop;
    Ladybird::SiteSettingsPopover popover(nullptr, settings);
    popover.set_site(site_for());
    popover.show();
    QPushButton* autoplay = nullptr;
    for (auto* button : popover.findChildren<QPushButton*>()) {
        if (button->objectName() == "LadybirdPopoverValueButton")
            autoplay = button;
    }
    VERIFY(autoplay);
    bool closed_menu = false;
    QTimer::singleShot(0, &popover, [&] {
        auto* menu = popover.findChild<QMenu*>();
        EXPECT(menu);
        if (!menu)
            return;
        closed_menu = true;
        menu->close();
    });
    autoplay->click();
    EXPECT(closed_menu);
    EXPECT_EQ(settings.content_settings().force_dark_per_host.get("example.com"sv), true);
    EXPECT(force_dark_switch(popover).isChecked());
}

TEST_CASE(links_are_shown_in_full)
{
    remove_settings();
    ScopeGuard cleanup { remove_settings };
    auto settings = WebView::Settings::create(settings_path());
    Ladybird::SiteSettingsPopover popover(nullptr, settings);
    popover.set_site(site_for());
    popover.show();
    QCoreApplication::processEvents();

    QPushButton* delete_site_data = nullptr;
    for (auto* link : popover.findChildren<QPushButton*>("LadybirdPopoverLink")) {
        if (link->text() == QStringLiteral("Website-Daten löschen…"))
            delete_site_data = link;
    }
    VERIFY(delete_site_data);

    // The links of the site's page, each given the width its text needs, and each on a row of its own.
    Vector<QPushButton*> links;
    for (auto* link : popover.findChildren<QPushButton*>("LadybirdPopoverLink")) {
        if (link->parentWidget() == delete_site_data->parentWidget())
            links.append(link);
    }
    // NB: Delete site data, report phishing, reset permissions and all site settings.
    EXPECT_EQ(links.size(), 4uz);
    for (size_t i = 0; i < links.size(); ++i) {
        // NB: A link narrower than it asks to be has its text cut off at both ends.
        EXPECT(links[i]->width() >= links[i]->sizeHint().width());
        for (size_t j = i + 1; j < links.size(); ++j)
            EXPECT(links[i]->y() != links[j]->y());
    }
}

TEST_CASE(a_long_list_of_blocked_hosts_scrolls_and_can_be_filtered)
{
    remove_settings();
    ScopeGuard cleanup { remove_settings };
    auto settings = WebView::Settings::create(settings_path());
    Ladybird::SiteSettingsPopover popover(nullptr, settings);
    auto site = site_for();
    site.content_blocking.site = "example.com"_string;
    site.content_blocking.state = WebView::ContentBlockingState::Enabled;
    for (size_t i = 0; i < 40; ++i)
        site.content_blocking.blocked_resources.append({ MUST(String::formatted("tracker{}.example.net", i)), "script"_string, 1 });
    site.content_blocking.blocked_request_count = 40;
    popover.set_site(move(site));

    QScrollArea* list = nullptr;
    for (auto* scroll_area : popover.findChildren<QScrollArea*>())
        list = scroll_area;
    VERIFY(list);
    // The list keeps to a height that leaves the popover on the screen, and scrolls the rest.
    EXPECT(list->height() < 40 * 26);
    EXPECT(list->widget()->sizeHint().height() >= 40 * 26);

    QLineEdit* filter = nullptr;
    for (auto* line_edit : popover.findChildren<QLineEdit*>()) {
        if (line_edit->accessibleName() == "Blockierte Hosts filtern")
            filter = line_edit;
    }
    VERIFY(filter);
    filter->setText("tracker3");
    int visible = 0;
    for (auto* button : list->widget()->findChildren<QPushButton*>()) {
        if (!button->parentWidget()->isHidden())
            ++visible;
    }
    // tracker3 and tracker30 to tracker39.
    EXPECT_EQ(visible, 11);
}
