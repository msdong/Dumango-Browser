/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/Function.h>
#include <AK/Optional.h>
#include <AK/String.h>
#include <AK/Vector.h>
#include <LibRequests/CertificateSummary.h>
#include <LibURL/Origin.h>
#include <LibWebCommon/Permissions/Permissions.h>
#include <LibWebView/ContentBlocking.h>
#include <LibWebView/PermissionManager.h>
#include <LibWebView/ViewImplementation.h>
#include <UI/Qt/Icon.h>
#include <UI/Qt/Popover.h>

class QFrame;
class QLabel;
class QLineEdit;
class QPushButton;
class QScrollArea;
class QToolButton;
class QVBoxLayout;

namespace Ladybird {

// What Ladybird knows about the site a page is from, and the settings that apply to it.
class SiteSettingsPopover final : public Popover
    , public WebView::SettingsObserver {
public:
    AK_ALLOC_WITH_KMALLOC;

    explicit SiteSettingsPopover(QWidget* parent, WebView::Settings&);

    struct Site {
        URL::Origin origin;
        String host_for_settings;
        bool is_private { false };
        QIcon favicon;
        WebView::ContentBlockingSnapshot content_blocking;
        Vector<WebView::SitePermissionRow> permissions;
        // The certificate the site presented, when its page came over a secure connection the browser saw made.
        Optional<Requests::CertificateSummary> certificate;
    };
    void set_site(Site);
    // A page that is not from a website, such as about:blank or a file, has no settings, so the popover says so
    // instead.
    void set_page_without_site(QString const& title, QString const& explanation, QIcon const& favicon);
    void set_content_blocking(WebView::ContentBlockingSnapshot const&);
    void set_permissions(Vector<WebView::SitePermissionRow> const&);
    void update_chrome_style(QPalette const&);

    // What the popover says of the connection's security, for tests.
    struct SecurityState {
        QString heading;
        Optional<QString> certificate_row;
        Optional<QString> trust_row;
        bool trusted { false };
    };
    SecurityState security_state() const;
    // Works the switch that trusts the site, as a click on it does.
    void set_site_trusted_for_testing(bool);
    // The permission rows the popover shows, for tests: the permission, the value its button shows, and whether the
    // button can be used.
    struct PermissionRowState {
        Web::Permissions::PermissionName name;
        QString value;
        bool enabled { false };
    };
    Vector<PermissionRowState> permission_rows_for_testing() const;
    // The count on the row of what the user hid on the site, if the row shows, and the rules listed with what was blocked.
    Optional<QString> hidden_elements_count_for_testing() const;
    Vector<QString> hidden_element_rules_for_testing() const;
    void show_hidden_element_for_testing(QString const& rule);

    Function<void(bool)> on_content_blocking_toggle;
    // Changes one of the site's permissions, to the decision given, or back to asking when there is none.
    Function<void(Web::Permissions::PermissionName, Optional<WebView::PermissionDecision>)> on_permission_change;
    Function<void()> on_reset_permissions;
    Function<void()> on_delete_site_data;
    Function<void()> on_report_phishing;
    Function<void()> on_open_all_site_settings;
    Function<void()> on_report_broken_site;
    Function<void()> on_open_filter_lists;
    // The user lets a blocked host through on the site, or blocks it there again.
    Function<void(String const& host, bool allowed)> on_blocked_host_allowance_change;
    // Rules of "Element blockieren" for the site that the user wants to take out, so that the elements show again.
    Function<void(Vector<String> const& rules)> on_show_hidden_elements;

private:
    virtual void content_settings_changed() override;
    virtual void autoplay_settings_changed() override { update_autoplay(); }

    void update_autoplay();
    void update_reset_link();
    void update_security();
    void update_icons();
    void show_blocked_resources(bool);
    void filter_blocked_resources();
    void show_certificate_details(bool);
    void show_all_settings(bool);
    void update_all_settings();
    void fit_to_page();

    struct PermissionRow {
        Web::Permissions::PermissionName name;
        QLabel* icon { nullptr };
        QPushButton* button { nullptr };
    };
    void add_permission_row(QWidget& container, WebView::SitePermissionRow const&, Vector<PermissionRow>& rows);
    void show_permission_menu(QPushButton&, Web::Permissions::PermissionName, Optional<WebView::PermissionDecision>, bool one_time_grant_is_live);

    struct ContentRow {
        WebView::HostSetting setting;
        QLabel* icon { nullptr };
        QPushButton* button { nullptr };
    };

    WebView::Settings& m_settings;
    String m_origin;
    String m_host;
    bool m_is_private { false };
    QLabel* m_force_dark_icon { nullptr };
    PopoverSwitch* m_force_dark_switch { nullptr };
    QWidget* m_site_page { nullptr };
    QWidget* m_blocked_page { nullptr };
    QWidget* m_no_site_page { nullptr };
    QLabel* m_no_site_favicon { nullptr };
    QLabel* m_no_site_title { nullptr };
    QLabel* m_no_site_explanation { nullptr };
    QLabel* m_favicon { nullptr };
    QLabel* m_host_label { nullptr };
    QLabel* m_security_label { nullptr };
    bool m_is_secure { false };
    // The site as host:port, which a mark of trust or a certificate trusted for good is kept for.
    String m_site_key;
    Optional<Requests::CertificateSummary> m_certificate;
    QFrame* m_security_section { nullptr };
    QPushButton* m_certificate_row { nullptr };
    QLabel* m_certificate_icon { nullptr };
    QLabel* m_certificate_label { nullptr };
    QLabel* m_certificate_detail { nullptr };
    QLabel* m_certificate_chevron { nullptr };
    QWidget* m_trust_row { nullptr };
    QLabel* m_trust_icon { nullptr };
    QLabel* m_trust_label { nullptr };
    PopoverSwitch* m_trust_switch { nullptr };
    QWidget* m_permission_rows { nullptr };
    Vector<PermissionRow> m_permissions;
    bool m_has_decided_permissions { false };
    QLabel* m_autoplay_icon { nullptr };
    QPushButton* m_autoplay_button { nullptr };
    QPushButton* m_reset_permissions_link { nullptr };
    QPushButton* m_delete_site_data_link { nullptr };
    QPushButton* m_report_phishing_link { nullptr };
    QLabel* m_content_blocking_icon { nullptr };
    PopoverSwitch* m_content_blocking_switch { nullptr };
    QPushButton* m_blocked_row { nullptr };
    QLabel* m_blocked_row_chevron { nullptr };
    QPushButton* m_hidden_row { nullptr };
    QLabel* m_hidden_count { nullptr };
    QLabel* m_hidden_row_chevron { nullptr };
    // The page's host as it is, which the rules of "Element blockieren" are matched against.
    String m_page_host;
    QToolButton* m_back_button { nullptr };
    QLabel* m_blocked_count { nullptr };
    QLabel* m_blocked_page_count { nullptr };
    QVBoxLayout* m_blocked_list { nullptr };
    QScrollArea* m_blocked_scroll { nullptr };
    QLineEdit* m_blocked_filter { nullptr };
    QWidget* m_certificate_page { nullptr };
    QToolButton* m_certificate_back_button { nullptr };
    QVBoxLayout* m_certificate_details { nullptr };
    // Every setting of the site at once, shown in place of the site like the certificate, so the user never has to
    // leave the page for the browser's settings to change one.
    QWidget* m_all_settings_page { nullptr };
    QToolButton* m_all_settings_back_button { nullptr };
    QLabel* m_all_settings_host { nullptr };
    Vector<PermissionRow> m_all_permissions;
    Vector<ContentRow> m_content_rows;
    Vector<WebView::SitePermissionRow> m_permission_state;
};

}
