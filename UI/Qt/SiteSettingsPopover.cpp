/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <UI/Qt/CertificateDetails.h>
#include <UI/Qt/ChromeStyle.h>
#include <UI/Qt/Icon.h>
#include <UI/Qt/SiteSettingsPopover.h>
#include <UI/Qt/StringUtils.h>
#include <UI/Qt/Theme.h>

#include <QDateTime>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QMenu>
#include <QPushButton>
#include <QScreen>
#include <QScrollArea>
#include <QScrollBar>
#include <QSignalBlocker>
#include <QStyle>
#include <QToolButton>
#include <QVBoxLayout>

namespace Ladybird {

static constexpr int POPOVER_WIDTH = 344;
static constexpr int ROW_HEIGHT = 36;
static constexpr int BLOCKED_RESOURCE_ROW_HEIGHT = 26;
static constexpr int CERTIFICATE_ROW_HEIGHT = 44;
static constexpr int BLOCKED_RESOURCES_VISIBLE_ROWS = 10;
static constexpr size_t BLOCKED_RESOURCES_WITHOUT_FILTER = 8;
// NB: The heading of a page without a site leaves its text the card's width less the card's border, the page's and the
//     heading's side margins, and the favicon and the space after it.
static constexpr int NO_SITE_TITLE_WIDTH = POPOVER_WIDTH - 2 * 1 - 2 * 6 - 2 * 10 - 28 - 10;

// A group of rows on a softly filled, rounded card, which sets the popover's sections apart without lines.
static QFrame* create_card(QWidget& parent, QVBoxLayout& page_layout)
{
    auto* card = new QFrame(&parent);
    card->setObjectName("LadybirdPopoverCard");
    auto* card_layout = new QVBoxLayout(card);
    card_layout->setContentsMargins(0, 4, 0, 4);
    card_layout->setSpacing(0);
    page_layout.addSpacing(8);
    page_layout.addWidget(card);
    return card;
}

static void add_separator(QWidget& parent, QVBoxLayout& layout, int top_margin, int bottom_margin)
{
    layout.addSpacing(top_margin);
    auto* separator = new QFrame(&parent);
    separator->setObjectName("LadybirdPopoverSeparator");
    separator->setFixedHeight(1);
    auto* row = new QHBoxLayout;
    row->setContentsMargins(10, 0, 10, 0);
    row->addWidget(separator);
    layout.addLayout(row);
    layout.addSpacing(bottom_margin);
}

static QLabel* create_icon(QWidget& parent)
{
    auto* label = new QLabel(&parent);
    label->setFixedSize(16, 16);
    return label;
}

// A page's favicon for the heading of the popover, or a globe for a page without one.
static QPixmap heading_favicon_pixmap(QIcon const& favicon, qreal device_pixel_ratio)
{
    auto const& icon = favicon.isNull() ? create_chrome_icon(ChromeIcon::Globe, Theme::panel().muted) : favicon;
    return icon.pixmap(QSize(16, 16), device_pixel_ratio);
}

static QPushButton* create_link(QWidget& parent, QString const& text)
{
    auto* link = new QPushButton(text, &parent);
    link->setObjectName("LadybirdPopoverLink");
    link->setCursor(Qt::PointingHandCursor);
    // NB: The platform style lays out a push button by a frame of its own rather than by the button, which would
    //     make it overlap its neighbors.
    link->setAttribute(Qt::WA_LayoutUsesWidgetRect);
    return link;
}

// The popover shows the site, and the settings that apply to it. Its content blocking leads on to what was blocked on
// the page, shown in place of the site until the popover goes back to it.
static QString autoplay_policy_name(Web::HTML::AutoplayPolicy policy)
{
    switch (policy) {
    case Web::HTML::AutoplayPolicy::AllowAudioAndVideo:
        return QStringLiteral("Erlauben");
    case Web::HTML::AutoplayPolicy::BlockAudio:
        return QStringLiteral("Ton blockieren");
    case Web::HTML::AutoplayPolicy::BlockAudioAndVideo:
        return QStringLiteral("Blockieren");
    case Web::HTML::AutoplayPolicy::Ask:
        return QStringLiteral("Fragen");
    }
    VERIFY_NOT_REACHED();
}

static QString permission_label(Web::Permissions::PermissionName name)
{
    switch (name) {
    case Web::Permissions::PermissionName::Geolocation:
        return QStringLiteral("Standort");
    case Web::Permissions::PermissionName::Microphone:
        return QStringLiteral("Mikrofon");
    case Web::Permissions::PermissionName::Notifications:
        return QStringLiteral("Benachrichtigungen");
    case Web::Permissions::PermissionName::Camera:
        return QStringLiteral("Kamera");
    case Web::Permissions::PermissionName::StorageAccess:
        return QStringLiteral("Cookies eingebetteter Seiten");
    }
    VERIFY_NOT_REACHED();
}

static ChromeIcon permission_icon(Web::Permissions::PermissionName name)
{
    switch (name) {
    case Web::Permissions::PermissionName::Geolocation:
        return ChromeIcon::Location;
    case Web::Permissions::PermissionName::Microphone:
        return ChromeIcon::Microphone;
    case Web::Permissions::PermissionName::Notifications:
        return ChromeIcon::Notifications;
    case Web::Permissions::PermissionName::Camera:
        return ChromeIcon::Camera;
    case Web::Permissions::PermissionName::StorageAccess:
        return ChromeIcon::Globe;
    }
    VERIFY_NOT_REACHED();
}

// Each permission has the softly saturated color of its prompt, so the rows can be told apart at a glance.
static QColor permission_color(Web::Permissions::PermissionName name)
{
    switch (name) {
    case Web::Permissions::PermissionName::Geolocation:
        return QColor(0x1e, 0x9e, 0x5a);
    case Web::Permissions::PermissionName::Microphone:
        return QColor(0xe0, 0x5a, 0x2b);
    case Web::Permissions::PermissionName::Notifications:
        return QColor(0x7c, 0x4d, 0xdb);
    case Web::Permissions::PermissionName::Camera:
        return QColor(0x0f, 0x92, 0x8c);
    case Web::Permissions::PermissionName::StorageAccess:
        return QColor(0xb0, 0x6a, 0x1e);
    }
    VERIFY_NOT_REACHED();
}

static QString content_setting_label(WebView::HostSetting setting)
{
    switch (setting) {
    case WebView::HostSetting::JavaScript:
        return QStringLiteral("JavaScript");
    case WebView::HostSetting::Cookies:
        return QStringLiteral("Cookies");
    case WebView::HostSetting::PopUps:
        return QStringLiteral("Pop-ups");
    default:
        break;
    }
    VERIFY_NOT_REACHED();
}

static ChromeIcon content_setting_icon(WebView::HostSetting setting)
{
    switch (setting) {
    case WebView::HostSetting::JavaScript:
        return ChromeIcon::Document;
    case WebView::HostSetting::Cookies:
        return ChromeIcon::Globe;
    case WebView::HostSetting::PopUps:
        return ChromeIcon::PopUpBlocked;
    default:
        break;
    }
    VERIFY_NOT_REACHED();
}

static QColor content_setting_color(WebView::HostSetting setting)
{
    switch (setting) {
    case WebView::HostSetting::JavaScript:
        return QColor(0x25, 0x6e, 0xf4);
    case WebView::HostSetting::Cookies:
        return QColor(0xc2, 0x7c, 0x0e);
    case WebView::HostSetting::PopUps:
        return QColor(0xc8, 0x3e, 0x8a);
    default:
        break;
    }
    VERIFY_NOT_REACHED();
}

static HashMap<String, bool> const& content_setting_per_host(WebView::ContentSettings const& content, WebView::HostSetting setting)
{
    if (setting == WebView::HostSetting::JavaScript)
        return content.javascript_per_host;
    if (setting == WebView::HostSetting::Cookies)
        return content.cookies_per_host;
    return content.pop_ups_per_host;
}

// Scripts and cookies are allowed where the user chose nothing for a site, pop-ups blocked unless that is turned off.
static bool content_setting_default(WebView::ContentSettings const& content, WebView::HostSetting setting)
{
    if (setting == WebView::HostSetting::PopUps)
        return !content.block_pop_ups;
    return true;
}

// The value a permission row shows for the site's decision; a site with none is asked.
static QString permission_decision_name(Optional<WebView::PermissionDecision> decision)
{
    if (!decision.has_value())
        return QStringLiteral("Fragen");
    switch (*decision) {
    case WebView::PermissionDecision::Allow:
        return QStringLiteral("Erlauben");
    case WebView::PermissionDecision::AllowOnce:
        return QStringLiteral("Dieses Mal erlauben");
    case WebView::PermissionDecision::Block:
        return QStringLiteral("Blockieren");
    }
    VERIFY_NOT_REACHED();
}

static QPushButton* create_value_button(QWidget& parent)
{
    auto* button = new QPushButton(&parent);
    button->setObjectName("LadybirdPopoverValueButton");
    button->setCursor(Qt::PointingHandCursor);
    button->setAttribute(Qt::WA_LayoutUsesWidgetRect);
    // NB: The chevron follows the value.
    button->setLayoutDirection(Qt::RightToLeft);
    button->setIconSize({ 12, 12 });
    return button;
}

SiteSettingsPopover::SiteSettingsPopover(QWidget* parent, WebView::Settings& settings)
    : Popover(parent)
    , WebView::SettingsObserver(settings)
    , m_settings(settings)
{
    setAccessibleName("Website-Einstellungen");
    card().setObjectName("LadybirdSiteSettingsPopover");
    card().setFixedWidth(POPOVER_WIDTH);

    auto* pages = new QVBoxLayout(&card());
    pages->setContentsMargins(0, 0, 0, 0);
    pages->setSpacing(0);

    // The site.
    m_site_page = new QWidget(&card());
    auto* layout = new QVBoxLayout(m_site_page);
    layout->setContentsMargins(10, 14, 10, 10);
    layout->setSpacing(0);

    auto* heading = new QHBoxLayout;
    heading->setContentsMargins(4, 0, 4, 0);
    heading->setSpacing(12);
    m_favicon = new QLabel(m_site_page);
    m_favicon->setFixedSize(38, 38);
    m_favicon->setAlignment(Qt::AlignCenter);
    m_favicon->setObjectName("LadybirdSiteSettingsFavicon");
    heading->addWidget(m_favicon);
    auto* heading_text = new QVBoxLayout;
    heading_text->setSpacing(4);
    m_host_label = new QLabel(m_site_page);
    m_host_label->setObjectName("LadybirdSiteSettingsHost");
    m_host_label->setTextFormat(Qt::PlainText);
    heading_text->addWidget(m_host_label);
    m_security_label = new QLabel(m_site_page);
    m_security_label->setObjectName("LadybirdSiteSettingsSecurity");
    m_security_label->setTextFormat(Qt::PlainText);
    // NB: The pill stays on one line; a wrapping label would take the narrowest width it could and break short text.
    m_security_label->setWordWrap(false);
    m_security_label->setMinimumHeight(18);
    // NB: The state of the connection reads as a small pill, green when it is secure.
    auto* security_row = new QHBoxLayout;
    security_row->setContentsMargins(0, 0, 0, 0);
    security_row->addWidget(m_security_label);
    security_row->addStretch(1);
    heading_text->addLayout(security_row);
    heading->addLayout(heading_text, 1);
    layout->addLayout(heading);
    layout->addSpacing(6);

    // How the connection to the site is secured: the certificate of a secure one, which leads on to its details, and
    // whether the user trusts a site that nothing else vouches for.
    m_security_section = create_card(*m_site_page, *layout);
    auto* security_layout = static_cast<QVBoxLayout*>(m_security_section->layout());

    m_certificate_row = new QPushButton(m_security_section);
    m_certificate_row->setObjectName("LadybirdPopoverRow");
    m_certificate_row->setFixedHeight(CERTIFICATE_ROW_HEIGHT);
    m_certificate_row->setAttribute(Qt::WA_LayoutUsesWidgetRect);
    auto* certificate_row_layout = new QHBoxLayout(m_certificate_row);
    certificate_row_layout->setContentsMargins(10, 0, 10, 0);
    certificate_row_layout->setSpacing(10);
    m_certificate_icon = create_icon(*m_certificate_row);
    m_certificate_icon->setAttribute(Qt::WA_TransparentForMouseEvents);
    certificate_row_layout->addWidget(m_certificate_icon);
    auto* certificate_text = new QVBoxLayout;
    certificate_text->setSpacing(1);
    m_certificate_label = new QLabel(m_certificate_row);
    m_certificate_label->setAttribute(Qt::WA_TransparentForMouseEvents);
    certificate_text->addWidget(m_certificate_label);
    // Who vouches for the site, and until when.
    m_certificate_detail = new QLabel(m_certificate_row);
    m_certificate_detail->setObjectName("LadybirdSiteSettingsDetail");
    m_certificate_detail->setAttribute(Qt::WA_TransparentForMouseEvents);
    certificate_text->addWidget(m_certificate_detail);
    certificate_row_layout->addLayout(certificate_text, 1);
    m_certificate_chevron = new QLabel(m_certificate_row);
    m_certificate_chevron->setFixedSize(12, 12);
    m_certificate_chevron->setAttribute(Qt::WA_TransparentForMouseEvents);
    certificate_row_layout->addWidget(m_certificate_chevron);
    QObject::connect(m_certificate_row, &QPushButton::clicked, this, [this] { show_certificate_details(true); });
    security_layout->addWidget(m_certificate_row);

    m_trust_row = new QWidget(m_security_section);
    auto* trust_row_layout = new QHBoxLayout(m_trust_row);
    trust_row_layout->setContentsMargins(10, 0, 10, 0);
    trust_row_layout->setSpacing(10);
    m_trust_icon = create_icon(*m_trust_row);
    trust_row_layout->addWidget(m_trust_icon);
    m_trust_label = new QLabel(m_trust_row);
    m_trust_label->setFixedHeight(ROW_HEIGHT);
    trust_row_layout->addWidget(m_trust_label, 1);
    m_trust_switch = new PopoverSwitch(m_trust_row);
    QObject::connect(m_trust_switch, &QCheckBox::toggled, this, [this](bool trusted) {
        if (m_is_private || m_site_key.is_empty())
            return;
        if (!m_is_secure) {
            m_settings.set_insecure_site_trusted(m_site_key, trusted);
        } else if (m_certificate.has_value() && m_certificate->trusted_by_exception) {
            Optional<String> fingerprint;
            if (trusted)
                fingerprint = MUST(String::from_byte_string(m_certificate->fingerprint));
            m_settings.set_permanently_trusted_certificate(m_site_key, AK::move(fingerprint));
        }
    });
    trust_row_layout->addWidget(m_trust_switch);
    security_layout->addWidget(m_trust_row);

    // Protection: whether content blocking is on for the site, and what it blocked on the page.
    auto* protection_card = create_card(*m_site_page, *layout);
    auto* protection_layout = static_cast<QVBoxLayout*>(protection_card->layout());

    // The site's settings: the permissions the user decided for the site, or the page asked for, which are made for
    // each site shown, autoplay and the dark mode.
    auto* settings_card = create_card(*m_site_page, *layout);
    auto* settings_layout = static_cast<QVBoxLayout*>(settings_card->layout());
    m_permission_rows = new QWidget(settings_card);
    auto* permission_rows_layout = new QVBoxLayout(m_permission_rows);
    permission_rows_layout->setContentsMargins(0, 0, 0, 0);
    permission_rows_layout->setSpacing(0);
    settings_layout->addWidget(m_permission_rows);

    // Whether media may play on its own.
    auto* autoplay_row = new QHBoxLayout;
    autoplay_row->setContentsMargins(10, 0, 10, 0);
    autoplay_row->setSpacing(10);
    m_autoplay_icon = create_icon(*m_site_page);
    autoplay_row->addWidget(m_autoplay_icon);
    auto* autoplay_label = new QLabel("Autoplay", m_site_page);
    autoplay_label->setFixedHeight(ROW_HEIGHT);
    autoplay_row->addWidget(autoplay_label, 1);
    m_autoplay_button = create_value_button(*m_site_page);
    QObject::connect(m_autoplay_button, &QPushButton::clicked, this, [this] {
        auto const& autoplay = m_settings.autoplay_settings();
        auto site_policy = autoplay.site_filters.get(m_origin);
        QMenu menu(this);

        for (auto policy : { Web::HTML::AutoplayPolicy::AllowAudioAndVideo, Web::HTML::AutoplayPolicy::BlockAudio, Web::HTML::AutoplayPolicy::BlockAudioAndVideo }) {
            auto* action = menu.addAction(autoplay_policy_name(policy));
            action->setData(static_cast<int>(policy));
            action->setCheckable(true);
            action->setChecked(site_policy == policy);
        }

        auto* use_default = menu.addAction(qformatted("Standard ({})", autoplay_policy_name(autoplay.policy)));
        use_default->setCheckable(true);
        use_default->setChecked(!site_policy.has_value());

        auto* chosen = menu.exec(m_autoplay_button->mapToGlobal(QPoint(0, m_autoplay_button->height())));
        if (chosen == use_default)
            m_settings.remove_autoplay_site_filter(m_origin);
        else if (chosen)
            m_settings.add_autoplay_site_filter(m_origin, static_cast<Web::HTML::AutoplayPolicy>(chosen->data().toInt()));

        update_autoplay();
    });
    autoplay_row->addWidget(m_autoplay_button);
    settings_layout->addLayout(autoplay_row);

    // Whether pages on the site are darkened, overriding the default for every site.
    auto* force_dark_row = new QHBoxLayout;
    force_dark_row->setContentsMargins(10, 0, 10, 0);
    force_dark_row->setSpacing(10);
    m_force_dark_icon = create_icon(*m_site_page);
    force_dark_row->addWidget(m_force_dark_icon);
    auto* force_dark_label = new QLabel("Dunkelmodus erzwingen", m_site_page);
    force_dark_label->setFixedHeight(ROW_HEIGHT);
    force_dark_row->addWidget(force_dark_label, 1);
    m_force_dark_switch = new PopoverSwitch(m_site_page);
    m_force_dark_switch->setAccessibleName("Dunkelmodus für diese Website erzwingen");
    QObject::connect(m_force_dark_switch, &QCheckBox::toggled, this, [this](bool enabled) {
        if (!m_is_private && !m_host.is_empty())
            m_settings.set_force_dark_for_host(m_host, enabled);
    });
    force_dark_row->addWidget(m_force_dark_switch);
    settings_layout->addLayout(force_dark_row);

    // Whether content blocking is on for the site, and what it blocked on the page.
    auto* blocking_row = new QHBoxLayout;
    blocking_row->setContentsMargins(10, 0, 10, 0);
    blocking_row->setSpacing(10);
    m_content_blocking_icon = create_icon(*m_site_page);
    blocking_row->addWidget(m_content_blocking_icon);
    auto* blocking_label = new QLabel("Inhaltsblocker", m_site_page);
    blocking_label->setFixedHeight(ROW_HEIGHT);
    blocking_row->addWidget(blocking_label, 1);
    m_content_blocking_switch = new PopoverSwitch(m_site_page);
    m_content_blocking_switch->setAccessibleName("Inhaltsblocker für diese Website");
    QObject::connect(m_content_blocking_switch, &QCheckBox::toggled, this, [this](bool enabled) {
        if (on_content_blocking_toggle)
            on_content_blocking_toggle(enabled);
    });
    blocking_row->addWidget(m_content_blocking_switch);
    protection_layout->addLayout(blocking_row);

    m_blocked_row = new QPushButton(m_site_page);
    m_blocked_row->setObjectName("LadybirdPopoverRow");
    m_blocked_row->setAccessibleName("Auf dieser Seite blockiert");
    m_blocked_row->setFixedHeight(ROW_HEIGHT);
    m_blocked_row->setAttribute(Qt::WA_LayoutUsesWidgetRect);
    auto* blocked_row_layout = new QHBoxLayout(m_blocked_row);
    blocked_row_layout->setContentsMargins(10, 0, 10, 0);
    blocked_row_layout->setSpacing(10);
    // NB: A box layout puts no spacing after a spacer, so this spacer covers the icon and its spacing in the rows above.
    blocked_row_layout->addSpacing(26);
    auto* blocked_label = new QLabel("Auf dieser Seite blockiert", m_blocked_row);
    blocked_label->setAttribute(Qt::WA_TransparentForMouseEvents);
    blocked_row_layout->addWidget(blocked_label, 1);
    m_blocked_count = new QLabel(m_blocked_row);
    m_blocked_count->setObjectName("LadybirdPopoverBadge");
    m_blocked_count->setFixedHeight(18);
    m_blocked_count->setAlignment(Qt::AlignCenter);
    m_blocked_count->setAttribute(Qt::WA_TransparentForMouseEvents);
    blocked_row_layout->addWidget(m_blocked_count);
    m_blocked_row_chevron = new QLabel(m_blocked_row);
    m_blocked_row_chevron->setFixedSize(12, 12);
    m_blocked_row_chevron->setAttribute(Qt::WA_TransparentForMouseEvents);
    blocked_row_layout->addWidget(m_blocked_row_chevron);
    QObject::connect(m_blocked_row, &QPushButton::clicked, this, [this] { show_blocked_resources(true); });
    protection_layout->addWidget(m_blocked_row);

    // What the user hid on the site with "Element blockieren", listed with what was blocked, where it can be shown again.
    m_hidden_row = new QPushButton(m_site_page);
    m_hidden_row->setObjectName("LadybirdPopoverRow");
    m_hidden_row->setAccessibleName("Von dir ausgeblendete Elemente");
    m_hidden_row->setFixedHeight(ROW_HEIGHT);
    m_hidden_row->setAttribute(Qt::WA_LayoutUsesWidgetRect);
    auto* hidden_row_layout = new QHBoxLayout(m_hidden_row);
    hidden_row_layout->setContentsMargins(10, 0, 10, 0);
    hidden_row_layout->setSpacing(10);
    hidden_row_layout->addSpacing(26);
    auto* hidden_label = new QLabel("Von dir ausgeblendet", m_hidden_row);
    hidden_label->setAttribute(Qt::WA_TransparentForMouseEvents);
    hidden_row_layout->addWidget(hidden_label, 1);
    m_hidden_count = new QLabel(m_hidden_row);
    m_hidden_count->setObjectName("LadybirdPopoverBadge");
    m_hidden_count->setFixedHeight(18);
    m_hidden_count->setAlignment(Qt::AlignCenter);
    m_hidden_count->setAttribute(Qt::WA_TransparentForMouseEvents);
    hidden_row_layout->addWidget(m_hidden_count);
    m_hidden_row_chevron = new QLabel(m_hidden_row);
    m_hidden_row_chevron->setFixedSize(12, 12);
    m_hidden_row_chevron->setAttribute(Qt::WA_TransparentForMouseEvents);
    hidden_row_layout->addWidget(m_hidden_row_chevron);
    QObject::connect(m_hidden_row, &QPushButton::clicked, this, [this] { show_blocked_resources(true); });
    protection_layout->addWidget(m_hidden_row);
    m_hidden_row->hide();

    // The actions for the site, as soft tiles two by two.
    auto* links = new QGridLayout;
    links->setContentsMargins(0, 0, 0, 0);
    links->setSpacing(6);
    int link_count = 0;
    auto add_link_row = [&](QPushButton& link) {
        link.setObjectName("LadybirdPopoverAction");
        link.setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        links->addWidget(&link, link_count / 2, link_count % 2);
        ++link_count;
    };

    // What the site stored, cookies included, is deleted for all of its pages, after the user confirms it.
    m_delete_site_data_link = create_link(*m_site_page, "Daten löschen…");
    m_delete_site_data_link->setAccessibleName("Cookies und gespeicherte Daten dieser Website löschen");
    QObject::connect(m_delete_site_data_link, &QPushButton::clicked, this, [this] {
        close();
        if (on_delete_site_data)
            on_delete_site_data();
    });
    add_link_row(*m_delete_site_data_link);

    // A page that tries to steal passwords or payment data can be reported, which blocks it on this device at once.
    m_report_phishing_link = create_link(*m_site_page, "Phishing melden…");
    m_report_phishing_link->setAccessibleName("Diese Website als Phishing melden und sperren");
    QObject::connect(m_report_phishing_link, &QPushButton::clicked, this, [this] {
        close();
        if (on_report_phishing)
            on_report_phishing();
    });
    add_link_row(*m_report_phishing_link);

    // What can be set for the site is reset to the defaults.
    m_reset_permissions_link = create_link(*m_site_page, "Zurücksetzen");
    m_reset_permissions_link->setAccessibleName("Berechtigungen zurücksetzen");
    m_reset_permissions_link->setToolTip("Berechtigungen und Einstellungen dieser Website zurücksetzen");
    QObject::connect(m_reset_permissions_link, &QPushButton::clicked, this, [this] {
        m_settings.remove_autoplay_site_filter(m_origin);
        if (!m_is_private)
            m_settings.reset_host_setting(WebView::HostSetting::ForceDark, m_host);
        update_autoplay();
        if (on_reset_permissions)
            on_reset_permissions();
    });
    add_link_row(*m_reset_permissions_link);
    // Every setting of the site opens right here, in place of the site, rather than in the browser's settings.
    auto* site_settings_link = create_link(*m_site_page, "Alle Einstellungen");
    site_settings_link->setObjectName("LadybirdSiteSettingsAllSettings");
    site_settings_link->setAccessibleName("Alle Einstellungen dieser Website");
    QObject::connect(site_settings_link, &QPushButton::clicked, this, [this] { show_all_settings(true); });
    add_link_row(*site_settings_link);
    layout->addSpacing(10);
    layout->addLayout(links);
    pages->addWidget(m_site_page);

    // What was blocked on the page.
    m_blocked_page = new QWidget(&card());
    auto* blocked_layout = new QVBoxLayout(m_blocked_page);
    blocked_layout->setContentsMargins(6, 8, 6, 8);
    blocked_layout->setSpacing(0);

    auto* blocked_heading = new QHBoxLayout;
    blocked_heading->setContentsMargins(4, 0, 10, 0);
    blocked_heading->setSpacing(4);
    m_back_button = new QToolButton(m_blocked_page);
    m_back_button->setObjectName("LadybirdPopoverIconButton");
    m_back_button->setAccessibleName("Zurück zu den Website-Einstellungen");
    m_back_button->setFixedSize(28, 28);
    m_back_button->setIconSize({ 14, 14 });
    QObject::connect(m_back_button, &QToolButton::clicked, this, [this] { show_blocked_resources(false); });
    blocked_heading->addWidget(m_back_button);
    auto* blocked_title = new QLabel("Auf dieser Seite blockiert", m_blocked_page);
    blocked_title->setObjectName("LadybirdSiteSettingsHost");
    blocked_title->setFixedHeight(32);
    blocked_heading->addWidget(blocked_title, 1);
    m_blocked_page_count = new QLabel(m_blocked_page);
    m_blocked_page_count->setObjectName("LadybirdSiteSettingsDetail");
    blocked_heading->addWidget(m_blocked_page_count);
    blocked_layout->addLayout(blocked_heading);
    blocked_layout->addSpacing(6);

    add_separator(*m_blocked_page, *blocked_layout, 0, 6);

    // A long list scrolls within the popover, and a filter finds a host in it.
    m_blocked_filter = new QLineEdit(m_blocked_page);
    m_blocked_filter->setObjectName("LadybirdBlockedFilter");
    m_blocked_filter->setPlaceholderText("Hosts filtern");
    m_blocked_filter->setAccessibleName("Blockierte Hosts filtern");
    m_blocked_filter->setClearButtonEnabled(true);
    m_blocked_filter->setFixedHeight(28);
    QObject::connect(m_blocked_filter, &QLineEdit::textChanged, this, [this] { filter_blocked_resources(); });
    auto* filter_layout = new QHBoxLayout;
    filter_layout->setContentsMargins(10, 0, 10, 6);
    filter_layout->addWidget(m_blocked_filter);
    blocked_layout->addLayout(filter_layout);

    m_blocked_scroll = new QScrollArea(m_blocked_page);
    m_blocked_scroll->setFrameShape(QFrame::NoFrame);
    m_blocked_scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_blocked_scroll->setWidgetResizable(true);
    m_blocked_scroll->viewport()->setAutoFillBackground(false);
    auto* blocked_list_widget = new QWidget(m_blocked_scroll);
    blocked_list_widget->setAutoFillBackground(false);
    m_blocked_list = new QVBoxLayout(blocked_list_widget);
    m_blocked_list->setContentsMargins(10, 0, 10, 0);
    m_blocked_list->setSpacing(0);
    m_blocked_list->setSizeConstraint(QLayout::SetMinAndMaxSize);
    m_blocked_scroll->setWidget(blocked_list_widget);
    blocked_layout->addWidget(m_blocked_scroll);

    add_separator(*m_blocked_page, *blocked_layout, 8, 6);

    auto* blocked_links = new QHBoxLayout;
    blocked_links->setContentsMargins(4, 2, 4, 0);
    auto* report_link = create_link(*m_blocked_page, "Fehlerhafte Website melden");
    QObject::connect(report_link, &QPushButton::clicked, this, [this] {
        close();
        if (on_report_broken_site)
            on_report_broken_site();
    });
    blocked_links->addWidget(report_link);
    blocked_links->addStretch(1);
    auto* filter_lists_link = create_link(*m_blocked_page, "Filterlisten");
    QObject::connect(filter_lists_link, &QPushButton::clicked, this, [this] {
        close();
        if (on_open_filter_lists)
            on_open_filter_lists();
    });
    blocked_links->addWidget(filter_lists_link);
    blocked_layout->addLayout(blocked_links);
    pages->addWidget(m_blocked_page);
    m_blocked_page->hide();

    // The certificate's details, shown in place of the site like what was blocked. NB: They stay in the popover rather
    //     than open a window of their own, which a desktop would announce as a window asking for attention.
    m_certificate_page = new QWidget(&card());
    auto* certificate_layout = new QVBoxLayout(m_certificate_page);
    certificate_layout->setContentsMargins(6, 8, 6, 10);
    certificate_layout->setSpacing(0);

    auto* certificate_heading = new QHBoxLayout;
    certificate_heading->setContentsMargins(4, 0, 10, 0);
    certificate_heading->setSpacing(4);
    m_certificate_back_button = new QToolButton(m_certificate_page);
    m_certificate_back_button->setObjectName("LadybirdPopoverIconButton");
    m_certificate_back_button->setAccessibleName("Zurück zu den Website-Einstellungen");
    m_certificate_back_button->setFixedSize(28, 28);
    m_certificate_back_button->setIconSize({ 14, 14 });
    QObject::connect(m_certificate_back_button, &QToolButton::clicked, this, [this] { show_certificate_details(false); });
    certificate_heading->addWidget(m_certificate_back_button);
    auto* certificate_title = new QLabel("Zertifikat", m_certificate_page);
    certificate_title->setObjectName("LadybirdSiteSettingsHost");
    certificate_title->setFixedHeight(32);
    certificate_heading->addWidget(certificate_title, 1);
    certificate_layout->addLayout(certificate_heading);
    certificate_layout->addSpacing(6);

    m_certificate_details = new QVBoxLayout;
    m_certificate_details->setContentsMargins(10, 0, 10, 0);
    certificate_layout->addLayout(m_certificate_details);
    pages->addWidget(m_certificate_page);
    m_certificate_page->hide();

    // Every setting of the site: its permissions, all of them rather than only those decided or asked for, and what it
    // may run, keep and open. A change applies at once; scripts, cookies and pop-ups with the next load of the page.
    m_all_settings_page = new QWidget(&card());
    auto* all_layout = new QVBoxLayout(m_all_settings_page);
    all_layout->setContentsMargins(10, 8, 10, 10);
    all_layout->setSpacing(0);

    auto* all_heading = new QHBoxLayout;
    all_heading->setContentsMargins(0, 0, 4, 0);
    all_heading->setSpacing(4);
    m_all_settings_back_button = new QToolButton(m_all_settings_page);
    m_all_settings_back_button->setObjectName("LadybirdPopoverIconButton");
    m_all_settings_back_button->setAccessibleName("Zurück zu den Website-Einstellungen");
    m_all_settings_back_button->setFixedSize(28, 28);
    m_all_settings_back_button->setIconSize({ 14, 14 });
    QObject::connect(m_all_settings_back_button, &QToolButton::clicked, this, [this] { show_all_settings(false); });
    all_heading->addWidget(m_all_settings_back_button, 0, Qt::AlignTop);
    auto* all_title_layout = new QVBoxLayout;
    all_title_layout->setSpacing(0);
    auto* all_title = new QLabel("Website-Einstellungen", m_all_settings_page);
    all_title->setObjectName("LadybirdSiteSettingsHost");
    all_title_layout->addWidget(all_title);
    m_all_settings_host = new QLabel(m_all_settings_page);
    m_all_settings_host->setObjectName("LadybirdSiteSettingsDetail");
    m_all_settings_host->setTextFormat(Qt::PlainText);
    all_title_layout->addWidget(m_all_settings_host);
    all_heading->addLayout(all_title_layout, 1);
    all_layout->addLayout(all_heading);

    auto add_section_title = [&](QString const& text) {
        auto* label = new QLabel(text, m_all_settings_page);
        label->setObjectName("LadybirdSiteSettingsDetail");
        label->setContentsMargins(10, 10, 10, 0);
        all_layout->addWidget(label);
    };

    add_section_title(QStringLiteral("Berechtigungen"));
    auto* all_permissions_card = create_card(*m_all_settings_page, *all_layout);
    for (auto name : Web::Permissions::PERMISSION_NAMES) {
        auto* row = new QWidget(all_permissions_card);
        row->setFixedHeight(ROW_HEIGHT);
        auto* row_layout = new QHBoxLayout(row);
        row_layout->setContentsMargins(10, 0, 10, 0);
        row_layout->setSpacing(10);
        auto* icon = create_icon(*row);
        row_layout->addWidget(icon);
        auto* label = new QLabel(permission_label(name), row);
        label->setFixedHeight(ROW_HEIGHT);
        row_layout->addWidget(label, 1);
        auto* button = create_value_button(*row);
        button->setProperty("permission", qstring_from_ak_string(Web::Permissions::to_string(name)));
        button->setAccessibleName(permission_label(name));
        QObject::connect(button, &QPushButton::clicked, this, [this, button, name] {
            auto state = m_permission_state.first_matching([&](auto const& permission) { return permission.name == name; });
            if (!state.has_value())
                return;
            show_permission_menu(*button, name, state->decision, state->one_time_grant_is_live);
        });
        row_layout->addWidget(button);
        all_permissions_card->layout()->addWidget(row);
        m_all_permissions.append({ .name = name, .icon = icon, .button = button });
    }

    add_section_title(QStringLiteral("Inhalte"));
    auto* content_card = create_card(*m_all_settings_page, *all_layout);
    for (auto setting : { WebView::HostSetting::JavaScript, WebView::HostSetting::Cookies, WebView::HostSetting::PopUps }) {
        auto* row = new QWidget(content_card);
        row->setFixedHeight(ROW_HEIGHT);
        row->setToolTip(setting == WebView::HostSetting::PopUps ? QStringLiteral("Pop-ups und Weiterleitungen") : QString {});
        auto* row_layout = new QHBoxLayout(row);
        row_layout->setContentsMargins(10, 0, 10, 0);
        row_layout->setSpacing(10);
        auto* icon = create_icon(*row);
        row_layout->addWidget(icon);
        auto* label = new QLabel(content_setting_label(setting), row);
        label->setFixedHeight(ROW_HEIGHT);
        row_layout->addWidget(label, 1);
        auto* button = create_value_button(*row);
        button->setAccessibleName(content_setting_label(setting));
        QObject::connect(button, &QPushButton::clicked, this, [this, button, setting] {
            if (m_host.is_empty())
                return;
            auto const& content = m_settings.content_settings();
            auto chosen_for_site = content_setting_per_host(content, setting).get(m_host).copy();
            auto default_allows = content_setting_default(content, setting);

            QMenu menu(this);
            auto* default_action = menu.addAction(QStringLiteral("Standard (%1)").arg(default_allows ? QStringLiteral("Erlauben") : QStringLiteral("Blockieren")));
            auto* allow_action = menu.addAction(QStringLiteral("Erlauben"));
            auto* block_action = menu.addAction(QStringLiteral("Blockieren"));
            for (auto* action : { default_action, allow_action, block_action })
                action->setCheckable(true);
            default_action->setChecked(!chosen_for_site.has_value());
            allow_action->setChecked(chosen_for_site == true);
            block_action->setChecked(chosen_for_site == false);

            auto* chosen = menu.exec(button->mapToGlobal(QPoint(0, button->height())));
            if (chosen == default_action)
                m_settings.reset_host_setting(setting, m_host.bytes_as_string_view());
            else if (chosen == allow_action)
                m_settings.set_host_permission(setting, m_host, true);
            else if (chosen == block_action)
                m_settings.set_host_permission(setting, m_host, false);
        });
        row_layout->addWidget(button);
        content_card->layout()->addWidget(row);
        m_content_rows.append({ .setting = setting, .icon = icon, .button = button });
    }

    auto* all_hint = new QLabel(QStringLiteral("Änderungen an Standort, Mikrofon, Kamera und Benachrichtigungen gelten sofort, die übrigen nach dem Neuladen der Seite."), m_all_settings_page);
    all_hint->setObjectName("LadybirdSiteSettingsDetail");
    all_hint->setWordWrap(true);
    all_hint->setContentsMargins(10, 10, 10, 0);
    // NB: A wrapped label is only as tall as its lines at the width it gets, so it gets that width from the start.
    all_hint->setFixedWidth(POPOVER_WIDTH - 2 * 1 - 2 * 10);
    all_hint->ensurePolished();
    all_layout->addWidget(all_hint);

    add_separator(*m_all_settings_page, *all_layout, 10, 2);
    auto* all_links = new QHBoxLayout;
    all_links->setContentsMargins(4, 0, 4, 0);
    all_links->addStretch(1);
    auto* every_site_link = create_link(*m_all_settings_page, "Alle Websites verwalten");
    every_site_link->setAccessibleName("Berechtigungen aller Websites in den Einstellungen verwalten");
    QObject::connect(every_site_link, &QPushButton::clicked, this, [this] {
        close();
        if (on_open_all_site_settings)
            on_open_all_site_settings();
    });
    all_links->addWidget(every_site_link);
    all_layout->addLayout(all_links);
    pages->addWidget(m_all_settings_page);
    m_all_settings_page->hide();

    // A page that is not from a website.
    m_no_site_page = new QWidget(&card());
    auto* no_site_layout = new QVBoxLayout(m_no_site_page);
    no_site_layout->setContentsMargins(6, 14, 6, 8);
    no_site_layout->setSpacing(0);

    auto* no_site_heading = new QHBoxLayout;
    no_site_heading->setContentsMargins(10, 0, 10, 0);
    no_site_heading->setSpacing(10);
    m_no_site_favicon = new QLabel(m_no_site_page);
    m_no_site_favicon->setFixedSize(28, 28);
    m_no_site_favicon->setAlignment(Qt::AlignCenter);
    m_no_site_favicon->setObjectName("LadybirdSiteSettingsFavicon");
    no_site_heading->addWidget(m_no_site_favicon, 0, Qt::AlignTop);
    auto* no_site_text = new QVBoxLayout;
    no_site_text->setSpacing(2);
    m_no_site_title = new QLabel(m_no_site_page);
    m_no_site_title->setObjectName("LadybirdSiteSettingsHost");
    m_no_site_title->setTextFormat(Qt::PlainText);
    no_site_text->addWidget(m_no_site_title);
    m_no_site_explanation = new QLabel(m_no_site_page);
    m_no_site_explanation->setObjectName("LadybirdSiteSettingsDetail");
    m_no_site_explanation->setTextFormat(Qt::PlainText);
    m_no_site_explanation->setWordWrap(true);
    no_site_text->addWidget(m_no_site_explanation);
    no_site_heading->addLayout(no_site_text, 1);
    no_site_layout->addLayout(no_site_heading);

    add_separator(*m_no_site_page, *no_site_layout, 12, 2);

    auto* no_site_links = new QHBoxLayout;
    no_site_links->setContentsMargins(4, 0, 4, 0);
    no_site_links->addStretch(1);
    auto* no_site_settings_link = create_link(*m_no_site_page, "Alle Website-Einstellungen");
    QObject::connect(no_site_settings_link, &QPushButton::clicked, this, [this] {
        close();
        if (on_open_all_site_settings)
            on_open_all_site_settings();
    });
    no_site_links->addWidget(no_site_settings_link);
    no_site_layout->addLayout(no_site_links);
    pages->addWidget(m_no_site_page);
    m_no_site_page->hide();

    update_icons();
}

void SiteSettingsPopover::set_site(Site site)
{
    m_origin = site.origin.serialize();
    m_host = AK::move(site.host_for_settings);
    m_page_host = site.origin.host().serialize();
    m_is_private = site.is_private;
    content_settings_changed();
    m_host_label->setText(qstring_from_ak_string(site.origin.host().serialize()));
    m_is_secure = site.origin.scheme() == "https"sv;
    auto port = site.origin.port();
    m_site_key = WebView::Settings::site_key(site.origin.host().serialize(), port.has_value() ? *port : (m_is_secure ? 443 : 80));
    m_certificate = AK::move(site.certificate);
    update_security();

    m_favicon->setPixmap(heading_favicon_pixmap(site.favicon, devicePixelRatioF()));

    set_permissions(site.permissions);
    update_autoplay();
    m_no_site_page->hide();
    show_blocked_resources(false);
    show_certificate_details(false);
    show_all_settings(false);
    set_content_blocking(site.content_blocking);
}

void SiteSettingsPopover::set_page_without_site(QString const& title, QString const& explanation, QIcon const& favicon)
{
    // NB: A long title, such as the path of a file or one a sandboxed page chose, would widen the text past the card,
    //     so it is cut short. The style sheet sets the title's font once it is polished.
    m_no_site_title->ensurePolished();
    m_no_site_title->setText(m_no_site_title->fontMetrics().elidedText(title, Qt::ElideRight, NO_SITE_TITLE_WIDTH));
    m_no_site_explanation->setText(explanation);
    m_no_site_favicon->setPixmap(heading_favicon_pixmap(favicon, devicePixelRatioF()));

    // NB: The page shown before is hidden first, so that the popover never has to fit two pages at once.
    m_site_page->hide();
    m_blocked_page->hide();
    m_all_settings_page->hide();
    m_no_site_page->show();
    fit_to_page();
}

void SiteSettingsPopover::show_permission_menu(QPushButton& button, Web::Permissions::PermissionName name, Optional<WebView::PermissionDecision> decision, bool one_time_grant_is_live)
{
    QMenu menu(this);
    Vector<QAction*> actions;
    Vector<Optional<WebView::PermissionDecision>> choices;
    auto add_choice = [&](QString const& text, Optional<WebView::PermissionDecision> choice) {
        auto* action = menu.addAction(text);
        action->setCheckable(true);
        action->setChecked(choice == decision);
        actions.append(action);
        choices.append(choice);
    };
    add_choice("Erlauben", WebView::PermissionDecision::Allow);
    // A one-time grant can be kept while it lasts, but not given from here.
    if (one_time_grant_is_live)
        add_choice("Dieses Mal erlauben", WebView::PermissionDecision::AllowOnce);
    add_choice("Fragen", {});
    add_choice("Blockieren", WebView::PermissionDecision::Block);
    auto* chosen = menu.exec(button.mapToGlobal(QPoint(0, button.height())));
    if (auto index = actions.find_first_index(chosen); index.has_value() && on_permission_change)
        on_permission_change(name, choices[*index]);
}

void SiteSettingsPopover::add_permission_row(QWidget& container, WebView::SitePermissionRow const& permission, Vector<PermissionRow>& rows)
{
    auto* row = new QWidget(&container);
    row->setFixedHeight(ROW_HEIGHT);
    auto* row_layout = new QHBoxLayout(row);
    row_layout->setContentsMargins(10, 0, 10, 0);
    row_layout->setSpacing(10);
    auto* icon = create_icon(*row);
    row_layout->addWidget(icon);
    auto* label = new QLabel(permission_label(permission.name), row);
    label->setFixedHeight(ROW_HEIGHT);
    row_layout->addWidget(label, 1);
    auto* button = create_value_button(*row);
    // NB: The object name stays the value button's, which the style sheet draws; the permission is a property.
    button->setProperty("permission", qstring_from_ak_string(Web::Permissions::to_string(permission.name)));
    button->setText(permission_decision_name(permission.decision));
    // NB: While the permission is off for every site, a decision for this site would not change anything, so the row
    //     says so instead of offering one. The decision made before is kept for when it is back on.
    if (permission.blocked_for_all_sites) {
        button->setText(QStringLiteral("Für alle Websites aus"));
        button->setEnabled(false);
        row->setToolTip(QStringLiteral("In den Einstellungen unter „Berechtigungen“ wieder einschalten"));
    }
    QObject::connect(button, &QPushButton::clicked, this, [this, button, name = permission.name, decision = permission.decision, one_time_grant_is_live = permission.one_time_grant_is_live] {
        show_permission_menu(*button, name, decision, one_time_grant_is_live);
    });
    row_layout->addWidget(button);
    container.layout()->addWidget(row);
    rows.append({ .name = permission.name, .icon = icon, .button = button });
}

// A permission the user never decided and the page never asked for has no row, except notifications on a secure site:
// a site may ask for them at any time, e.g. once the user subscribes to something, so they can be decided beforehand.
void SiteSettingsPopover::set_permissions(Vector<WebView::SitePermissionRow> const& permissions)
{
    // The rows go once the event loop is back: a change made from a row's menu arrives from a button in that row.
    auto* rows_layout = m_permission_rows->layout();
    while (auto* item = rows_layout->takeAt(0)) {
        if (auto* widget = item->widget()) {
            widget->hide();
            widget->deleteLater();
        }
        delete item;
    }
    m_permissions.clear();
    m_has_decided_permissions = false;
    m_permission_state = permissions;

    for (auto const& permission : permissions) {
        auto may_decide_beforehand = permission.name == Web::Permissions::PermissionName::Notifications && m_is_secure;
        if (!permission.decision.has_value() && !permission.requested_by_page && !may_decide_beforehand)
            continue;
        m_has_decided_permissions |= permission.decision.has_value();

        add_permission_row(*m_permission_rows, permission, m_permissions);
    }

    m_permission_rows->setVisible(!m_permissions.is_empty());
    update_all_settings();
    update_icons();
    update_reset_link();
    fit_to_page();
}

static QString blocked_resource_kind_name(StringView kind)
{
    if (kind == "Script"sv)
        return QStringLiteral("Skript");
    if (kind == "Image"sv)
        return QStringLiteral("Bild");
    if (kind == "Stylesheet"sv)
        return QStringLiteral("Stylesheet");
    if (kind == "Font"sv)
        return QStringLiteral("Schrift");
    if (kind == "Media"sv)
        return QStringLiteral("Medien");
    if (kind == "Frame"sv)
        return QStringLiteral("Frame");
    return QStringLiteral("Anfrage");
}

void SiteSettingsPopover::set_content_blocking(WebView::ContentBlockingSnapshot const& blocking)
{
    QSignalBlocker blocker(m_content_blocking_switch);
    m_content_blocking_switch->setChecked(blocking.enabled());
    m_content_blocking_switch->setEnabled(blocking.can_toggle());

    // What was blocked is only listed while content blocking is on.
    // NB: The count is of requests, like the one on the site settings button. The list names the hosts they went to,
    //     each once, so it is shorter whenever a host was asked more than once.
    auto request_count = max<size_t>(blocking.blocked_request_count, blocking.blocked_resources.size());
    auto count = qformatted("{}", request_count);
    m_blocked_count->setText(count);
    m_blocked_page_count->setText(request_count == 1 ? QStringLiteral("1 Anfrage") : qformatted("{} Anfragen", request_count));
    m_blocked_row->setVisible(blocking.enabled());
    if (!blocking.enabled())
        show_blocked_resources(false);

    while (auto* item = m_blocked_list->takeAt(0)) {
        delete item->widget();
        delete item;
    }

    // NB: The rules that let a page scroll again go along with a hidden layer; they are listed, but not counted.
    auto hidden_rules = m_settings.element_hiding_rules_for_host(m_page_host);
    size_t hidden_elements = 0;
    for (auto const& rule : hidden_rules) {
        if (!WebView::Settings::is_scroll_unlock_rule(rule))
            ++hidden_elements;
    }
    m_hidden_count->setText(qformatted("{}", max<size_t>(hidden_elements, 1)));
    m_hidden_row->setVisible(blocking.enabled() && !hidden_rules.is_empty());

    auto add_hidden_row = [&](QString const& text, QString const& tooltip, QString const& detail, QString const& action, QString const& accessible_name, Vector<String> rules) {
        auto* row = new QWidget(m_blocked_page);
        row->setFixedHeight(BLOCKED_RESOURCE_ROW_HEIGHT);
        auto* row_layout = new QHBoxLayout(row);
        row_layout->setContentsMargins(0, 0, 0, 0);
        row_layout->setSpacing(10);
        auto* button = create_link(*row, action);
        button->setObjectName("LadybirdBlockedHostAction");
        button->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
        button->setAccessibleName(accessible_name);
        button->setVisible(!action.isEmpty());
        auto* kind = new QLabel(detail, row);
        kind->setObjectName("LadybirdSiteSettingsDetail");
        kind->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Preferred);
        kind->setVisible(!detail.isEmpty());
        auto* label = new QLabel(row);
        // NB: The heading row has no rule of its own to show in a tooltip.
        label->setObjectName(tooltip.isEmpty() ? "LadybirdSiteSettingsDetail" : "LadybirdBlockedHost");
        label->setTextFormat(Qt::PlainText);
        label->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
        auto width = POPOVER_WIDTH - 2 * 16 - (detail.isEmpty() ? 0 : kind->sizeHint().width() + row_layout->spacing())
            - (action.isEmpty() ? 0 : button->sizeHint().width() + row_layout->spacing()) - 8;
        label->setText(label->fontMetrics().elidedText(text, Qt::ElideMiddle, max(60, width)));
        label->setToolTip(tooltip);
        row_layout->addWidget(label, 1);
        row_layout->addWidget(kind);
        if (!tooltip.isEmpty() && rules.size() == 1)
            row->setProperty("hiddenElementRule", qstring_from_ak_string(rules.first()));
        QObject::connect(button, &QPushButton::clicked, this, [this, rules = AK::move(rules)] {
            if (on_show_hidden_elements)
                on_show_hidden_elements(rules);
        });
        row_layout->addWidget(button);
        m_blocked_list->addWidget(row);
    };
    if (blocking.enabled() && !hidden_rules.is_empty()) {
        // NB: A heading row groups what the user hid, with a way to show all of it again at once.
        add_hidden_row(QStringLiteral("Von dir ausgeblendet"), {}, {}, hidden_rules.size() > 1 ? QStringLiteral("Alle anzeigen") : QString {},
            QStringLiteral("Alle ausgeblendeten Elemente dieser Website wieder anzeigen"), hidden_rules);
        for (auto const& rule : hidden_rules) {
            auto rule_text = qstring_from_ak_string(rule);
            auto selector = rule_text.mid(rule_text.indexOf(QStringLiteral("##")) + 2);
            if (WebView::Settings::is_scroll_unlock_rule(rule)) {
                add_hidden_row(QStringLiteral("Bildlauf wieder erlaubt"), rule_text, {}, QStringLiteral("Entfernen"),
                    QStringLiteral("Regel für den Bildlauf entfernen"), { rule });
                continue;
            }
            add_hidden_row(selector, rule_text, {}, QStringLiteral("Anzeigen"),
                qformatted("Ausgeblendetes Element {} wieder anzeigen", selector), { rule });
        }
    }

    if (blocking.blocked_resources.is_empty() && (!blocking.enabled() || hidden_rules.is_empty())) {
        auto* empty = new QLabel("Auf dieser Seite wurde nichts blockiert.", m_blocked_page);
        empty->setObjectName("LadybirdSiteSettingsDetail");
        empty->setFixedHeight(BLOCKED_RESOURCE_ROW_HEIGHT);
        m_blocked_list->addWidget(empty);
    }
    auto add_row = [&](String const& host_name, QString const& detail, QString const& action, bool allow) {
        auto* row = new QWidget(m_blocked_page);
        row->setFixedHeight(BLOCKED_RESOURCE_ROW_HEIGHT);
        auto* row_layout = new QHBoxLayout(row);
        row_layout->setContentsMargins(0, 0, 0, 0);
        row_layout->setSpacing(10);
        // The action keeps its whole width; the host gives way, cut short at its end.
        auto* button = create_link(*row, action);
        button->setObjectName("LadybirdBlockedHostAction");
        button->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
        auto* kind = new QLabel(detail, row);
        kind->setObjectName("LadybirdSiteSettingsDetail");
        kind->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Preferred);
        auto* host = new QLabel(row);
        host->setObjectName("LadybirdBlockedHost");
        host->setTextFormat(Qt::PlainText);
        host->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
        auto host_width = POPOVER_WIDTH - 2 * 16 - kind->sizeHint().width() - button->sizeHint().width() - 2 * row_layout->spacing() - 8;
        host->setText(host->fontMetrics().elidedText(qstring_from_ak_string(host_name), Qt::ElideRight, max(60, host_width)));
        host->setToolTip(qstring_from_ak_string(host_name));
        row_layout->addWidget(host, 1);
        row_layout->addWidget(kind);
        button->setAccessibleName(allow
                ? qformatted("{} auf dieser Website erlauben", host_name)
                : qformatted("{} auf dieser Website wieder blockieren", host_name));
        QObject::connect(button, &QPushButton::clicked, this, [this, host_name, allow] {
            if (on_blocked_host_allowance_change)
                on_blocked_host_allowance_change(host_name, allow);
        });
        row_layout->addWidget(button);
        m_blocked_list->addWidget(row);
    };

    auto row_count = blocking.blocked_resources.size() + (blocking.enabled() ? hidden_rules.size() : 0);
    for (auto const& resource : blocking.blocked_resources) {
        auto detail = blocked_resource_kind_name(resource.kind);
        if (resource.count > 1)
            detail = QStringLiteral("%1 × %2").arg(resource.count).arg(detail);
        add_row(resource.host, detail, QStringLiteral("Erlauben"), true);
    }

    // The hosts let through on this site stay listed, so letting one through can be taken back here.
    if (blocking.site.has_value()) {
        auto allowed_hosts = m_settings.content_blocker_hosts_allowed_on_site(*blocking.site);
        row_count += allowed_hosts.size();
        for (auto const& host : allowed_hosts)
            add_row(host, QStringLiteral("erlaubt"), QStringLiteral("Blockieren"), false);
    }
    m_blocked_filter->setVisible(row_count > BLOCKED_RESOURCES_WITHOUT_FILTER);
    filter_blocked_resources();
}

void SiteSettingsPopover::filter_blocked_resources()
{
    auto filter = m_blocked_filter->isHidden() ? QString {} : m_blocked_filter->text().trimmed();
    int visible_rows = 0;
    for (int i = 0; i < m_blocked_list->count(); ++i) {
        auto* row = m_blocked_list->itemAt(i)->widget();
        if (!row)
            continue;
        auto* host = row->findChild<QLabel*>("LadybirdBlockedHost");
        bool matches = filter.isEmpty() || !host || host->toolTip().contains(filter, Qt::CaseInsensitive);
        row->setVisible(matches);
        if (matches)
            ++visible_rows;
    }
    // NB: The list is as high as its rows, up to a height that leaves the popover on the screen; beyond that it scrolls.
    auto rows = clamp(visible_rows, 1, BLOCKED_RESOURCES_VISIBLE_ROWS);
    m_blocked_scroll->setFixedHeight(rows * BLOCKED_RESOURCE_ROW_HEIGHT + (visible_rows > BLOCKED_RESOURCES_VISIBLE_ROWS ? BLOCKED_RESOURCE_ROW_HEIGHT / 2 : 0));
    m_blocked_scroll->setVerticalScrollBarPolicy(visible_rows > BLOCKED_RESOURCES_VISIBLE_ROWS ? Qt::ScrollBarAsNeeded : Qt::ScrollBarAlwaysOff);
    fit_to_page();
}

void SiteSettingsPopover::show_blocked_resources(bool show)
{
    // NB: The page shown before is hidden first, so that the popover never has to fit both pages at once.
    (show ? m_site_page : m_blocked_page)->hide();
    (show ? m_blocked_page : m_site_page)->show();
    fit_to_page();
}

void SiteSettingsPopover::show_certificate_details(bool show)
{
    if (show && !m_certificate.has_value())
        return;

    while (auto* item = m_certificate_details->takeAt(0)) {
        delete item->widget();
        delete item;
    }
    if (show)
        m_certificate_details->addWidget(new CertificateDetails(m_certificate_page, *m_certificate));

    // NB: The page shown before is hidden first, so that the popover never has to fit both pages at once.
    (show ? m_site_page : m_certificate_page)->hide();
    (show ? m_certificate_page : m_site_page)->show();
    fit_to_page();
}

void SiteSettingsPopover::show_all_settings(bool show)
{
    // NB: The page shown before is hidden first, so that the popover never has to fit both pages at once. The rows are
    //     made once the page is shown, so their card takes in their height.
    (show ? m_site_page : m_all_settings_page)->hide();
    (show ? m_all_settings_page : m_site_page)->show();
    if (show)
        update_all_settings();
    fit_to_page();
}

void SiteSettingsPopover::update_all_settings()
{
    if (!m_all_settings_page)
        return;

    m_all_settings_host->setText(m_page_host.is_empty() ? QString {} : qstring_from_ak_string(m_page_host));

    for (auto& row : m_all_permissions) {
        auto state = m_permission_state.first_matching([&](auto const& permission) { return permission.name == row.name; });
        auto decision = state.has_value() ? state->decision : Optional<WebView::PermissionDecision> {};
        row.button->setText(permission_decision_name(decision));
        // NB: While the permission is off for every site, a decision for this site would not change anything.
        auto blocked_for_all_sites = state.has_value() && state->blocked_for_all_sites;
        if (blocked_for_all_sites)
            row.button->setText(QStringLiteral("Für alle Websites aus"));
        row.button->setEnabled(state.has_value() && !blocked_for_all_sites);
        row.button->setToolTip(blocked_for_all_sites ? QStringLiteral("In den Einstellungen unter „Berechtigungen“ wieder einschalten") : QString {});
    }

    // NB: A private window's choices would outlast it in the settings, so its rows only show the choices made before.
    auto const& content = m_settings.content_settings();
    for (auto& row : m_content_rows) {
        Optional<bool> chosen_for_site;
        if (!m_host.is_empty())
            chosen_for_site = content_setting_per_host(content, row.setting).get(m_host).copy();
        auto allowed = chosen_for_site.value_or(content_setting_default(content, row.setting));
        auto text = allowed ? QStringLiteral("Erlauben") : QStringLiteral("Blockieren");
        if (!chosen_for_site.has_value())
            text = QStringLiteral("Standard (%1)").arg(text);
        row.button->setText(text);
        row.button->setEnabled(!m_is_private && !m_host.is_empty());
        row.button->setToolTip(m_is_private ? QStringLiteral("In privaten Fenstern nicht änderbar") : QString {});
    }
    update_icons();
    if (!m_all_settings_page->isHidden())
        fit_to_page();
}

void SiteSettingsPopover::fit_to_page()
{
    // NB: The page's and the card's layouts take in a row that shows or hides only once they are activated, so they are
    //     activated before the popover's own, which would otherwise keep the card at its old height.
    for (auto* page : { m_site_page, m_blocked_page, m_certificate_page, m_no_site_page, m_all_settings_page }) {
        if (!page->isHidden())
            page->layout()->activate();
    }
    card().layout()->activate();
    layout()->activate();
    adjustSize();
    // NB: adjustSize() keeps a window within two thirds of the screen, which the page with every setting of the site
    //     can need more than on a small screen; it gets the height it needs, up to the screen's.
    auto needed_height = sizeHint().height();
    if (needed_height > height()) {
        auto available_height = screen() ? screen()->availableGeometry().height() : needed_height;
        resize(width(), min(needed_height, available_height));
    }
}

void SiteSettingsPopover::content_settings_changed()
{
    QSignalBlocker blocker(m_force_dark_switch);
    m_force_dark_switch->setChecked(m_settings.force_dark_for_host(m_host));
    m_force_dark_switch->setEnabled(!m_is_private && !m_host.is_empty());
    update_reset_link();
    update_security();
    update_all_settings();
}

SiteSettingsPopover::SecurityState SiteSettingsPopover::security_state() const
{
    SecurityState state;
    state.heading = m_security_label->text();
    if (m_security_section->isVisibleTo(m_site_page) && m_certificate_row->isVisibleTo(m_security_section))
        state.certificate_row = m_certificate_label->text();
    if (m_security_section->isVisibleTo(m_site_page) && m_trust_row->isVisibleTo(m_security_section)) {
        state.trust_row = m_trust_label->text();
        state.trusted = m_trust_switch->isChecked();
    }
    return state;
}

Vector<SiteSettingsPopover::PermissionRowState> SiteSettingsPopover::permission_rows_for_testing() const
{
    Vector<PermissionRowState> rows;
    for (auto const& permission : m_permissions)
        rows.append({ .name = permission.name, .value = permission.button->text(), .enabled = permission.button->isEnabled() });
    return rows;
}

Optional<QString> SiteSettingsPopover::hidden_elements_count_for_testing() const
{
    if (!m_hidden_row->isVisibleTo(m_site_page))
        return {};
    return m_hidden_count->text();
}

Vector<QString> SiteSettingsPopover::hidden_element_rules_for_testing() const
{
    Vector<QString> rules;
    for (int i = 0; i < m_blocked_list->count(); ++i) {
        auto* row = m_blocked_list->itemAt(i)->widget();
        if (!row || !row->property("hiddenElementRule").isValid())
            continue;
        rules.append(row->property("hiddenElementRule").toString());
    }
    return rules;
}

void SiteSettingsPopover::show_hidden_element_for_testing(QString const& rule)
{
    for (int i = 0; i < m_blocked_list->count(); ++i) {
        auto* row = m_blocked_list->itemAt(i)->widget();
        if (!row || row->property("hiddenElementRule").toString() != rule)
            continue;
        if (auto* button = row->findChild<QPushButton*>("LadybirdBlockedHostAction"))
            button->click();
        return;
    }
}

void SiteSettingsPopover::set_site_trusted_for_testing(bool trusted)
{
    if (m_trust_switch->isChecked() != trusted)
        m_trust_switch->click();
}

// The heading says how the connection is secured. A site that nothing vouches for may be trusted by the user, for good:
// a site without encryption, such as a device on the local network, or the certificate the user accepted for a site.
void SiteSettingsPopover::update_security()
{
    if (!m_security_label)
        return;

    auto trusted_insecure = !m_is_secure && m_settings.is_insecure_site_trusted(m_site_key);
    auto accepted_certificate = m_is_secure && m_certificate.has_value() && m_certificate->trusted_by_exception;
    auto permanently_trusted = accepted_certificate && m_settings.permanently_trusted_certificate(m_site_key) == MUST(String::from_byte_string(m_certificate->fingerprint));

    QString security;
    if (!m_is_secure)
        security = trusted_insecure ? QStringLiteral("Unverschlüsselt · von dir vertraut") : QStringLiteral("Verbindung ist nicht sicher");
    else if (accepted_certificate)
        security = QStringLiteral("Verschlüsselt · Zertifikat akzeptiert");
    else
        security = QStringLiteral("Verbindung ist sicher");
    m_security_label->setText(security);
    auto shows_warning = !m_is_secure && !trusted_insecure;
    if (m_security_label->property("secure").toBool() == shows_warning) {
        m_security_label->setProperty("secure", !shows_warning);
        m_security_label->style()->unpolish(m_security_label);
        m_security_label->style()->polish(m_security_label);
    }

    // NB: A page loaded from the cache after the browser started again comes without the certificate.
    m_certificate_row->setVisible(m_is_secure && m_certificate.has_value());
    m_certificate_label->setText(accepted_certificate ? QStringLiteral("Zertifikat von dir akzeptiert") : QStringLiteral("Zertifikat ist gültig"));
    if (m_certificate.has_value()) {
        auto const& certificate = *m_certificate;
        auto issuer = !certificate.issuer_organization.is_empty() ? certificate.issuer_organization : certificate.issuer_common_name;
        auto valid_until = QLocale(QLocale::German).toString(QDateTime::fromSecsSinceEpoch(certificate.not_after).date(), QLocale::ShortFormat);
        m_certificate_detail->setText(issuer.is_empty()
                ? QStringLiteral("gültig bis %1").arg(valid_until)
                : QStringLiteral("%1 · gültig bis %2").arg(QString::fromUtf8(issuer.characters(), issuer.length()), valid_until));
    }
    m_certificate_row->setAccessibleName(QStringLiteral("Zertifikat anzeigen"));

    // A private window keeps nothing after it closes, so it marks nothing for good.
    auto offers_trust = !m_is_private && !m_site_key.is_empty() && (!m_is_secure || accepted_certificate);
    m_trust_row->setVisible(offers_trust);
    if (offers_trust) {
        m_trust_label->setText(m_is_secure ? QStringLiteral("Zertifikat dauerhaft vertrauen") : QStringLiteral("Als vertrauenswürdig markieren"));
        m_trust_switch->setAccessibleName(m_is_secure
                ? QStringLiteral("Dem Zertifikat dieser Website auch nach einem Neustart vertrauen")
                : QStringLiteral("Diese unverschlüsselte Website dauerhaft als vertrauenswürdig markieren"));
        m_trust_switch->setToolTip(m_is_secure
                ? QStringLiteral("Ohne diese Einstellung gilt das akzeptierte Zertifikat nur bis zum Beenden des Browsers")
                : QStringLiteral("Die Warnung „Nicht sicher“ erscheint für diese Website nicht mehr. Die Verbindung bleibt unverschlüsselt."));
        QSignalBlocker blocker(m_trust_switch);
        m_trust_switch->setChecked(m_is_secure ? permanently_trusted : trusted_insecure);
    }
    m_security_section->setVisible(m_certificate_row->isVisibleTo(m_security_section) || offers_trust);
    update_icons();
    if (isVisible())
        fit_to_page();
}

void SiteSettingsPopover::update_autoplay()
{
    auto const& autoplay = m_settings.autoplay_settings();
    auto name = autoplay_policy_name(autoplay.site_filters.get(m_origin).value_or(autoplay.policy));
    m_autoplay_button->setText(name);
    m_autoplay_button->setIcon(create_chrome_icon(ChromeIcon::ChevronDown, Theme::panel().muted));
    update_reset_link();
}

// There is something to reset once the site has a decision of its own.
void SiteSettingsPopover::update_reset_link()
{
    if (!m_reset_permissions_link)
        return;
    auto const& autoplay = m_settings.autoplay_settings();
    auto has_force_dark_choice = !m_is_private && m_settings.content_settings().force_dark_per_host.contains(m_host);
    m_reset_permissions_link->setEnabled(m_has_decided_permissions || autoplay.site_filters.contains(m_origin) || has_force_dark_choice);
}

void SiteSettingsPopover::update_chrome_style(QPalette const& palette)
{
    setPalette(palette);
    setStyleSheet(ChromeStyle::site_settings_popover_style_sheet(palette));
    // NB: The popover is kept for its tab, so its icons are drawn again in the colors of the current theme.
    update_icons();
}

void SiteSettingsPopover::update_icons()
{
    auto const& panel = Theme::panel();
    for (auto* rows : { &m_permissions, &m_all_permissions }) {
        for (auto& permission : *rows) {
            permission.icon->setPixmap(create_chrome_icon(permission_icon(permission.name), permission_color(permission.name)).pixmap(QSize(16, 16), devicePixelRatioF()));
            permission.button->setIcon(create_chrome_icon(ChromeIcon::ChevronDown, panel.muted));
        }
    }
    for (auto& row : m_content_rows) {
        row.icon->setPixmap(create_chrome_icon(content_setting_icon(row.setting), content_setting_color(row.setting)).pixmap(QSize(16, 16), devicePixelRatioF()));
        row.button->setIcon(create_chrome_icon(ChromeIcon::ChevronDown, panel.muted));
    }
    if (m_all_settings_back_button)
        m_all_settings_back_button->setIcon(create_chrome_icon(ChromeIcon::Back, panel.body));
    m_autoplay_icon->setPixmap(create_chrome_icon(ChromeIcon::Volume, panel.body).pixmap(QSize(16, 16), devicePixelRatioF()));
    m_force_dark_icon->setPixmap(create_chrome_icon(ChromeIcon::Moon, panel.body).pixmap(QSize(16, 16), devicePixelRatioF()));
    m_content_blocking_icon->setPixmap(create_chrome_icon(ChromeIcon::ContentBlocking, panel.body).pixmap(QSize(16, 16), devicePixelRatioF()));
    m_blocked_row_chevron->setPixmap(create_chrome_icon(ChromeIcon::Forward, panel.muted).pixmap(QSize(12, 12), devicePixelRatioF()));
    m_hidden_row_chevron->setPixmap(create_chrome_icon(ChromeIcon::Forward, panel.muted).pixmap(QSize(12, 12), devicePixelRatioF()));
    m_back_button->setIcon(create_chrome_icon(ChromeIcon::Back, panel.body));
    m_certificate_back_button->setIcon(create_chrome_icon(ChromeIcon::Back, panel.body));
    if (m_certificate_icon) {
        m_certificate_icon->setPixmap(create_chrome_icon(ChromeIcon::Lock, panel.body).pixmap(QSize(16, 16), devicePixelRatioF()));
        m_certificate_chevron->setPixmap(create_chrome_icon(ChromeIcon::Forward, panel.muted).pixmap(QSize(12, 12), devicePixelRatioF()));
        m_trust_icon->setPixmap(create_chrome_icon(ChromeIcon::CheckCircle, panel.body).pixmap(QSize(16, 16), devicePixelRatioF()));
    }
}

}
