/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <UI/Qt/ChromeStyle.h>
#include <UI/Qt/Icon.h>
#include <UI/Qt/PermissionPromptPopover.h>
#include <UI/Qt/StringUtils.h>
#include <UI/Qt/Theme.h>

#include <QHBoxLayout>
#include <QHideEvent>
#include <QKeyEvent>
#include <QLabel>
#include <QPushButton>
#include <QShowEvent>
#include <QTimer>
#include <QVBoxLayout>

namespace Ladybird {

static constexpr int PERMISSION_PROMPT_WIDTH = 368;
static constexpr int SYMBOL_SIZE = 40;
static constexpr int SYMBOL_ICON_SIZE = 20;
static constexpr int CARD_MARGIN = 18;
static constexpr int HEADER_SPACING = 14;
// NB: A label that wraps its words learns its height from its width only once it is laid out, which a popover sized
//     before it shows never is. So the labels get the width they will have up front.
static constexpr int TEXT_WIDTH = PERMISSION_PROMPT_WIDTH - 2 * CARD_MARGIN;
static constexpr int HEADING_WIDTH = TEXT_WIDTH - SYMBOL_SIZE - HEADER_SPACING;

static QString host_text(URL::Origin const& origin)
{
    auto host = qstring_from_ak_string(origin.host().serialize());
    if (auto port = origin.port(); port.has_value())
        host = QStringLiteral("%1:%2").arg(host).arg(*port);
    return host;
}

static QString requester_text(WebView::PermissionPromptRequest const& request)
{
    // Storage access is asked for by the embedded site, for its cookies under the site the tab shows.
    if (request.embedded_origin.has_value() && !request.embedded_origin->is_opaque())
        return host_text(*request.embedded_origin);
    if (request.is_file)
        return QStringLiteral("Diese Datei");
    if (request.top_level_origin.is_opaque())
        return QStringLiteral("Diese Seite");

    auto host = qstring_from_ak_string(request.top_level_origin.host().serialize());
    if (auto port = request.top_level_origin.port(); port.has_value())
        host = QStringLiteral("%1:%2").arg(host).arg(*port);
    return host;
}

static QString feature_text(Web::Permissions::PermissionName name)
{
    switch (name) {
    case Web::Permissions::PermissionName::Geolocation:
        return QStringLiteral("deinen Standort abrufen");
    case Web::Permissions::PermissionName::Microphone:
        return QStringLiteral("dein Mikrofon verwenden");
    case Web::Permissions::PermissionName::Notifications:
        return QStringLiteral("dir Benachrichtigungen senden");
    case Web::Permissions::PermissionName::Camera:
        return QStringLiteral("deine Kamera verwenden");
    case Web::Permissions::PermissionName::StorageAccess:
        return QStringLiteral("hier seine Cookies und gespeicherten Daten verwenden");
    }
    VERIFY_NOT_REACHED();
}

// The short question the prompt leads with, so the feature can be read at a glance.
static QString feature_question(Web::Permissions::PermissionName name)
{
    switch (name) {
    case Web::Permissions::PermissionName::Geolocation:
        return QStringLiteral("Standort freigeben?");
    case Web::Permissions::PermissionName::Microphone:
        return QStringLiteral("Mikrofon verwenden?");
    case Web::Permissions::PermissionName::Notifications:
        return QStringLiteral("Benachrichtigungen erlauben?");
    case Web::Permissions::PermissionName::Camera:
        return QStringLiteral("Kamera verwenden?");
    case Web::Permissions::PermissionName::StorageAccess:
        return QStringLiteral("Cookies einer eingebetteten Seite erlauben?");
    }
    VERIFY_NOT_REACHED();
}

static QString feature_name(Web::Permissions::PermissionName name)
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

// Autoplay is not one of the site permissions the web platform knows; the browser asks about it on its own.
static bool is_autoplay(WebView::PermissionPromptRequest const& request)
{
    return request.kind == WebView::PermissionPromptKind::Autoplay;
}

// Push messages are switched on or off for every site at once; the browser asks about them on its own.
static bool is_push_messages(WebView::PermissionPromptRequest const& request)
{
    return request.kind == WebView::PermissionPromptKind::PushMessages;
}

static QString prompt_feature_text(WebView::PermissionPromptRequest const& request)
{
    if (is_push_messages(request))
        return QStringLiteral("dich auch benachrichtigen, wenn die Seite nicht geöffnet ist");
    if (is_autoplay(request))
        return QStringLiteral("Videos und Audio mit Ton automatisch abspielen");
    if (request.name == Web::Permissions::PermissionName::StorageAccess && !request.top_level_origin.is_opaque())
        return QStringLiteral("auf %1 seine Cookies und gespeicherten Daten verwenden").arg(host_text(request.top_level_origin));
    return feature_text(request.name);
}

static QString prompt_question(WebView::PermissionPromptRequest const& request)
{
    if (is_push_messages(request))
        return QStringLiteral("Push-Nachrichten einschalten?");
    if (is_autoplay(request))
        return QStringLiteral("Automatisch abspielen?");
    return feature_question(request.name);
}

static QString prompt_feature_name(WebView::PermissionPromptRequest const& request)
{
    if (is_push_messages(request))
        return QStringLiteral("Push-Nachrichten");
    if (is_autoplay(request))
        return QStringLiteral("Automatische Wiedergabe");
    return feature_name(request.name);
}

// A notification grant has no one-time form: One that lapsed once the site had no visible tab for a while would end
// right when a notification is wanted. So that prompt offers a lasting Allow and Never allow only.
static bool offers_one_time_grant(Web::Permissions::PermissionName name)
{
    return name != Web::Permissions::PermissionName::Notifications;
}

static ChromeIcon feature_icon(Web::Permissions::PermissionName name)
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

// Each feature has a color of its own, from the colors of the browser's dialogs, so a prompt can be told apart at a
// glance. A notice that the system denies the feature is drawn in the dialogs' warning color instead.
static QColor feature_color(WebView::PermissionPromptRequest const& request)
{
    if (request.kind == WebView::PermissionPromptKind::SystemDeniedNotice)
        return QColor(0xd9, 0x8a, 0x10);
    if (is_autoplay(request))
        return QColor(0x25, 0x6e, 0xf4);
    switch (request.name) {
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

// The prompt is laid out like the browser's dialogs, only smaller and hanging from the site settings button: the
// feature's symbol in a softly tinted circle beside a short question, the site and what it asks for below it, and the
// answers at the bottom. Allowing is the one button in the accent color; the others are plain.
PermissionPromptPopover::PermissionPromptPopover(QWidget* parent, WebView::PermissionPromptRequest const& request)
    : Popover(parent)
    , m_request(request)
{
    setAccessibleName("Berechtigungsanfrage");
    card().setObjectName("LadybirdPermissionPrompt");
    card().setFixedWidth(PERMISSION_PROMPT_WIDTH);

    auto* layout = new QVBoxLayout(&card());
    layout->setContentsMargins(CARD_MARGIN, CARD_MARGIN, CARD_MARGIN, 16);
    layout->setSpacing(0);

    auto is_notice = request.kind == WebView::PermissionPromptKind::SystemDeniedNotice;

    auto* header = new QHBoxLayout;
    header->setSpacing(HEADER_SPACING);
    m_icon_tile = new QLabel(&card());
    m_icon_tile->setObjectName("LadybirdPermissionPromptIcon");
    m_icon_tile->setFixedSize(SYMBOL_SIZE, SYMBOL_SIZE);
    m_icon_tile->setAlignment(Qt::AlignCenter);
    m_icon_tile->setAccessibleName(prompt_feature_name(request));
    header->addWidget(m_icon_tile, 0, Qt::AlignTop);

    auto* heading = new QVBoxLayout;
    heading->setSpacing(3);
    auto* question = new QLabel(is_notice ? QStringLiteral("%1 nicht verfügbar").arg(feature_name(request.name)) : prompt_question(request), &card());
    question->setObjectName("LadybirdPermissionPromptQuestion");
    question->setTextFormat(Qt::PlainText);
    question->setWordWrap(true);
    question->setFixedWidth(HEADING_WIDTH);
    heading->addWidget(question);

    auto title_text = is_notice
        ? QStringLiteral("Dumango Browser darf nicht %1").arg(feature_text(request.name))
        : QStringLiteral("%1 möchte %2").arg(requester_text(request), prompt_feature_text(request));
    auto* title = new QLabel(title_text, &card());
    title->setObjectName("LadybirdPermissionPromptTitle");
    title->setTextFormat(Qt::PlainText);
    title->setWordWrap(true);
    title->setFixedWidth(HEADING_WIDTH);
    heading->addWidget(title);
    header->addLayout(heading, 1);
    layout->addLayout(header);

    // Shown while the system hasn't yet been asked whether Ladybird may use the feature: it asks right after this prompt.
    auto* hint = new QLabel(QStringLiteral("Dein System fragt dich danach, ob Dumango Browser %1 darf.").arg(feature_text(request.name)), &card());
    hint->setObjectName("LadybirdPermissionPromptHint");
    hint->setWordWrap(true);
    hint->setFixedWidth(TEXT_WIDTH);
    hint->setVisible(request.show_os_hint);
    layout->addSpacing(request.show_os_hint ? 12 : 0);
    layout->addWidget(hint);

    if (is_push_messages(request)) {
        auto* body = new QLabel(QStringLiteral("Push-Nachrichten sind in den Einstellungen ausgeschaltet. Eingeschaltet hält Dumango Browser eine verschlüsselte Verbindung zum Push-Dienst von Mozilla, über den alle Websites, die dich benachrichtigen dürfen, ihre Nachrichten schicken können."), &card());
        body->setObjectName("LadybirdPermissionPromptBody");
        body->setWordWrap(true);
        body->setFixedWidth(TEXT_WIDTH);
        layout->addSpacing(12);
        layout->addWidget(body);
    }

    if (is_notice) {
        auto body_text = QStringLiteral("Die Datenschutzeinstellungen deines Systems verbieten es: Dumango Browser darf nicht %1.").arg(feature_text(request.name));
        // The location service is switched off for every app, not for the browser alone, and the site was allowed.
        if (request.name == Web::Permissions::PermissionName::Geolocation)
            body_text = QStringLiteral("Der Standortdienst deines Systems ist ausgeschaltet oder für Dumango Browser gesperrt. Schalte ihn in den Systemeinstellungen unter „Datenschutz“ ein (unter GNOME „Ort“, unter Windows „Standort“) und lade die Seite danach neu.");
        auto* body = new QLabel(body_text, &card());
        body->setObjectName("LadybirdPermissionPromptBody");
        body->setWordWrap(true);
        body->setFixedWidth(TEXT_WIDTH);
        layout->addSpacing(12);
        layout->addWidget(body);
    }

    layout->addSpacing(16);
    auto make_button = [&](char const* name, QString const& text, Web::Permissions::PromptOutcome outcome, bool primary) {
        auto* button = new QPushButton(text, &card());
        button->setObjectName(name);
        button->setProperty("primary", primary);
        button->setCursor(Qt::PointingHandCursor);
        button->setAutoDefault(false);
        // NB: The platform style lays out a push button by a frame of its own rather than by the button, which would
        //     make it overlap its neighbors.
        button->setAttribute(Qt::WA_LayoutUsesWidgetRect);
        button->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        QObject::connect(button, &QPushButton::clicked, this, [this, outcome] { finish(outcome); });
        return button;
    };
    auto add_row = [&](std::initializer_list<QPushButton*> buttons) {
        auto* row = new QHBoxLayout;
        row->setSpacing(8);
        for (auto* button : buttons)
            row->addWidget(button, 1);
        layout->addLayout(row);
    };
    if (is_notice) {
        // The notice decides nothing for the site, so either button only closes it.
        auto* not_now = make_button("LadybirdPermissionPromptNotNow", QStringLiteral("Jetzt nicht"), Web::Permissions::PromptOutcome::Dismissed, false);
        auto* open_settings = make_button("LadybirdPermissionPromptOpenSettings", QStringLiteral("Einstellungen öffnen"), Web::Permissions::PromptOutcome::Dismissed, true);
        QObject::connect(open_settings, &QPushButton::clicked, this, [this] {
            if (on_open_settings)
                on_open_settings();
        });
        add_row({ not_now, open_settings });
    } else if (is_push_messages(request)) {
        // NB: Turning the question away holds for the site until the browser restarts; the setting stays as it was.
        auto* not_now = make_button("LadybirdPermissionPromptBlock", QStringLiteral("Nicht einschalten"), Web::Permissions::PromptOutcome::Block, false);
        auto* enable = make_button("LadybirdPermissionPromptAllowAlways", QStringLiteral("Einschalten"), Web::Permissions::PromptOutcome::AllowAlways, true);
        add_row({ not_now, enable });
    } else if (request.name == Web::Permissions::PermissionName::StorageAccess) {
        // A grant for a pair of sites lasts 30 days; turning it away holds for the tab, as other browsers do.
        auto* always = make_button("LadybirdPermissionPromptAllowAlways", QStringLiteral("Für 30 Tage erlauben"), Web::Permissions::PromptOutcome::AllowAlways, true);
        add_row({ always });
        layout->addSpacing(8);
        auto* once = make_button("LadybirdPermissionPromptAllowOnce", QStringLiteral("Nur bis zum Beenden"), Web::Permissions::PromptOutcome::AllowOnce, false);
        auto* block = make_button("LadybirdPermissionPromptBlock", QStringLiteral("Ablehnen"), Web::Permissions::PromptOutcome::Block, false);
        add_row({ once, block });
    } else if (!is_autoplay(request) && offers_one_time_grant(request.name)) {
        auto* always = make_button("LadybirdPermissionPromptAllowAlways", QStringLiteral("Immer erlauben"), Web::Permissions::PromptOutcome::AllowAlways, true);
        add_row({ always });
        layout->addSpacing(8);
        auto* once = make_button("LadybirdPermissionPromptAllowOnce", QStringLiteral("Nur dieses Mal"), Web::Permissions::PromptOutcome::AllowOnce, false);
        auto* block = make_button("LadybirdPermissionPromptBlock", QStringLiteral("Nie erlauben"), Web::Permissions::PromptOutcome::Block, false);
        add_row({ once, block });
    } else {
        auto* block = make_button("LadybirdPermissionPromptBlock", QStringLiteral("Nie erlauben"), Web::Permissions::PromptOutcome::Block, false);
        auto* allow = make_button("LadybirdPermissionPromptAllowAlways", QStringLiteral("Erlauben"), Web::Permissions::PromptOutcome::AllowAlways, true);
        add_row({ block, allow });
    }

    if (!is_notice) {
        auto footer_text = request.name == Web::Permissions::PermissionName::StorageAccess
            ? QStringLiteral("Damit kann die eingebettete Seite dich auf dieser Website wiedererkennen. Die Freigabe endet, wenn du die Daten einer der beiden Websites löschst.")
            : is_push_messages(request)
            ? QStringLiteral("Du kannst das jederzeit in den Einstellungen unter „Push-Nachrichten“ ändern.")
            : QStringLiteral("Du kannst das jederzeit in den Website-Einstellungen links in der Adressleiste ändern.");
        auto* footer = new QLabel(footer_text, &card());
        footer->setObjectName("LadybirdPermissionPromptFooter");
        footer->setWordWrap(true);
        footer->setFixedWidth(TEXT_WIDTH);
        layout->addSpacing(12);
        layout->addWidget(footer);
    }

    update_icon();
    adjustSize();
}

void PermissionPromptPopover::update_chrome_style(QPalette const& palette)
{
    setPalette(palette);
    setStyleSheet(ChromeStyle::permission_prompt_style_sheet(palette));
    update_icon();
    fit_to_text();
}

// NB: A widget takes the font sizes of a style sheet only once it is polished, which otherwise happens as it shows. Its
//     wrapped labels would be measured in the old font before that and cut off, so the prompt polishes them first.
void PermissionPromptPopover::fit_to_text()
{
    for (auto* child : findChildren<QWidget*>())
        child->ensurePolished();
    if (auto* layout = card().layout())
        layout->activate();
    card().adjustSize();
    adjustSize();
}

void PermissionPromptPopover::update_icon()
{
    auto color = feature_color(m_request);
    auto tint = color;
    tint.setAlphaF(ChromeStyle::is_dark(palette()) ? 0.24 : 0.13);
    m_icon_tile->setStyleSheet(QStringLiteral("QLabel#LadybirdPermissionPromptIcon { background: %1; border-radius: %2px; }")
            .arg(ChromeStyle::style_sheet_color(tint))
            .arg(SYMBOL_SIZE / 2));
    auto icon = is_autoplay(m_request) ? ChromeIcon::Volume : feature_icon(m_request.name);
    m_icon_tile->setPixmap(create_chrome_icon(icon, color).pixmap(QSize(SYMBOL_ICON_SIZE, SYMBOL_ICON_SIZE), devicePixelRatioF()));
}

void PermissionPromptPopover::suspend()
{
    m_suspended = true;
    hide();
}

void PermissionPromptPopover::resume()
{
    m_suspended = false;
    if (!m_finished)
        show();
}

void PermissionPromptPopover::ignore()
{
    finish(Web::Permissions::PromptOutcome::Ignored);
}

void PermissionPromptPopover::withdraw()
{
    m_finished = true;
    hide();
}

void PermissionPromptPopover::keyPressEvent(QKeyEvent* event)
{
    if (event->key() == Qt::Key_Escape) {
        finish(Web::Permissions::PromptOutcome::Dismissed);
        return;
    }
    Popover::keyPressEvent(event);
}

void PermissionPromptPopover::showEvent(QShowEvent* event)
{
    fit_to_text();
    Popover::showEvent(event);
    if (on_shown)
        on_shown();
}

void PermissionPromptPopover::hideEvent(QHideEvent* event)
{
    Popover::hideEvent(event);

    // A popover hides itself when the user clicks outside it, which dismisses the prompt. Qt also closes a popup as its
    // window goes inactive, before it says so, so the prompt waits a turn to see whether it was suspended instead.
    if (m_suspended || m_finished)
        return;
    QTimer::singleShot(0, this, [this] {
        if (!m_suspended && !isVisible())
            finish(Web::Permissions::PromptOutcome::Dismissed);
    });
}

void PermissionPromptPopover::finish(Web::Permissions::PromptOutcome outcome)
{
    if (m_finished)
        return;
    m_finished = true;
    hide();
    if (on_outcome)
        on_outcome(outcome);
}

PermissionPromptQueue::~PermissionPromptQueue()
{
    if (m_current) {
        m_current->on_outcome = nullptr;
        m_current->deleteLater();
    }
}

void PermissionPromptQueue::enqueue(WebView::PermissionPromptRequest request, WebView::PermissionPromptCallback on_outcome)
{
    m_pending.append({ move(request), move(on_outcome) });
    if (!m_current)
        show_next();
}

void PermissionPromptQueue::cancel(WebView::PermissionPromptRequest const& request)
{
    m_pending.remove_all_matching([&](auto const& pending) { return pending.request.is_same_request_as(request); });

    if (!m_current || !m_current->request().is_same_request_as(request))
        return;
    auto* popover = exchange(m_current, nullptr);
    popover->on_outcome = nullptr;
    m_current_callback = nullptr;
    popover->withdraw();
    popover->deleteLater();
    show_next();
}

void PermissionPromptQueue::ignore_all()
{
    auto pending = move(m_pending);
    if (m_current)
        m_current->ignore();
    for (auto& entry : pending)
        entry.on_outcome(Web::Permissions::PromptOutcome::Ignored);
}

void PermissionPromptQueue::suspend()
{
    m_suspended = true;
    if (m_current)
        m_current->suspend();
}

void PermissionPromptQueue::resume()
{
    m_suspended = false;
    if (m_current)
        m_current->resume();
}

void PermissionPromptQueue::show_next()
{
    if (m_pending.is_empty() || !create_popover)
        return;

    auto next = m_pending.take_first();
    m_current = create_popover(next.request);
    m_current_callback = move(next.on_outcome);
    m_current->on_outcome = [this](Web::Permissions::PromptOutcome outcome) {
        auto* popover = exchange(m_current, nullptr);
        auto callback = move(m_current_callback);
        popover->deleteLater();
        callback(outcome);
        show_next();
    };

    if (m_suspended)
        m_current->suspend();
    else
        m_current->show();
}

}
