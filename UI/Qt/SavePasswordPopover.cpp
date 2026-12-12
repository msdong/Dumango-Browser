/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <UI/Qt/ChromeStyle.h>
#include <UI/Qt/Icon.h>
#include <UI/Qt/ModernDialog.h>
#include <UI/Qt/SavePasswordPopover.h>
#include <UI/Qt/StringUtils.h>
#include <UI/Qt/Theme.h>

#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QVBoxLayout>

namespace Ladybird {

// Wide enough for the three buttons in one row, with their labels whole.
static constexpr int card_width = 404;

SavePasswordPopover::SavePasswordPopover(QWidget* parent, WebView::PasswordPromptRequest const& request, QString const& site, WebView::PasswordPromptCallback callback)
    : Popover(parent)
    , m_callback(AK::move(callback))
{
    card().setObjectName("LadybirdPermissionPrompt");
    auto palette = Theme::chrome_palette(*parent);
    // NB: The popover looks like the browser's permission prompts, with a field for the account's name.
    auto css = [](QColor const& color) { return ChromeStyle::style_sheet_color(color); };
    auto field_style = QStringLiteral(R"(
QLineEdit#LadybirdSavePasswordUsername, QLineEdit#LadybirdSavePasswordSecret {
    min-height: 32px;
    padding: 0 10px;
    border-radius: 8px;
    font-size: 13px;
    border: 1px solid %1;
    background: %2;
    color: %3;
}
QLineEdit#LadybirdSavePasswordUsername:focus, QLineEdit#LadybirdSavePasswordSecret:focus {
    border: 2px solid %4;
    padding: 0 9px;
}
QLineEdit#LadybirdSavePasswordUsername:read-only {
    color: %5;
}
QLabel#LadybirdSavePasswordLabel {
    font-size: 12px;
    color: %5;
}
)")
                           .arg(css(ChromeStyle::chrome_control_border(palette)), css(ChromeStyle::chrome_surface(palette)), css(ChromeStyle::chrome_text(palette)), css(ChromeStyle::chrome_accent()), css(ChromeStyle::chrome_muted_text(palette)));
    setStyleSheet(ChromeStyle::permission_prompt_style_sheet(palette) + with_system_font_sizes(field_style));

    auto is_update = request.kind == WebView::PasswordPromptKind::Update;
    auto is_saved_notice = request.kind == WebView::PasswordPromptKind::PasswordSaved;
    auto* layout = new QVBoxLayout(&card());
    layout->setContentsMargins(18, 18, 18, 16);
    layout->setSpacing(0);
    card().setFixedWidth(card_width);

    auto* header = new QHBoxLayout;
    header->setSpacing(14);
    auto* symbol = new QLabel(&card());
    symbol->setObjectName("LadybirdPermissionPromptIcon");
    symbol->setFixedSize(40, 40);
    symbol->setAlignment(Qt::AlignCenter);
    // NB: The key is the password manager's own color, and the notice that a password was kept is green, as in Brave.
    QColor key_color = is_saved_notice ? QColor(0x16, 0x9a, 0x5a) : QColor(0x5b, 0x5b, 0xd6);
    auto tint = key_color;
    tint.setAlphaF(ChromeStyle::is_dark(palette) ? 0.24 : 0.13);
    symbol->setStyleSheet(QStringLiteral("QLabel#LadybirdPermissionPromptIcon { background: %1; border-radius: 20px; }").arg(ChromeStyle::style_sheet_color(tint)));
    auto ratio = devicePixelRatioF();
    symbol->setPixmap(ModernDialog::symbol_icon(is_saved_notice ? ModernDialog::Symbol::Success : ModernDialog::Symbol::Passkey, key_color, 22, ratio).pixmap(QSize(22, 22), ratio));
    header->addWidget(symbol, 0, Qt::AlignTop);

    auto* heading = new QVBoxLayout;
    heading->setSpacing(3);
    auto title_text = is_saved_notice ? QStringLiteral("Passwort gespeichert")
        : is_update                   ? QStringLiteral("Passwort aktualisieren?")
                                      : QStringLiteral("Passwort speichern?");
    auto* title = new QLabel(title_text, &card());
    title->setObjectName("LadybirdPermissionPromptQuestion");
    heading->addWidget(title);

    auto account = qstring_from_ak_string(request.username).toHtmlEscaped();
    auto hint_text = is_saved_notice
        ? (account.isEmpty()
                  ? QStringLiteral("Das vorgeschlagene Passwort für %1 liegt verschlüsselt in deinem Profil und wird beim nächsten Besuch eingesetzt.").arg(site)
                  : QStringLiteral("Das vorgeschlagene Passwort für <b>%1</b> auf %2 liegt verschlüsselt in deinem Profil und wird beim nächsten Besuch eingesetzt.").arg(account, site))
        : is_update ? QStringLiteral("Das gespeicherte Passwort für dieses Konto auf %1 wird durch das neue ersetzt.").arg(site)
                    : QStringLiteral("Für %1, verschlüsselt in deinem Profil. Beim nächsten Besuch wird es für dich eingesetzt.").arg(site);
    auto* hint = new QLabel(hint_text, &card());
    hint->setObjectName("LadybirdPermissionPromptBody");
    hint->setTextFormat(Qt::RichText);
    hint->setWordWrap(true);
    // NB: The text wraps, so it gets its width before the popover is sized, which tells it its height.
    hint->setFixedWidth(card_width - 2 * 18 - 40 - 14);
    heading->addWidget(hint);
    header->addLayout(heading, 1);
    layout->addLayout(header);

    if (!is_saved_notice) {
        layout->addSpacing(14);
        // The account's name and the password, as the site was signed in with them, for the user to check and correct
        // before they are kept, as Brave shows them.
        auto* fields = new QGridLayout;
        fields->setHorizontalSpacing(10);
        fields->setVerticalSpacing(8);
        auto add_label = [&](QString const& text, int row) {
            auto* label = new QLabel(text, &card());
            label->setObjectName("LadybirdSavePasswordLabel");
            fields->addWidget(label, row, 0, Qt::AlignVCenter);
        };
        add_label(QStringLiteral("Benutzername"), 0);
        m_username = new QLineEdit(qstring_from_ak_string(request.username), &card());
        m_username->setObjectName("LadybirdSavePasswordUsername");
        m_username->setPlaceholderText(QStringLiteral("Ohne Benutzername"));
        m_username->setAccessibleName(QStringLiteral("Benutzername"));
        m_username->setReadOnly(is_update);
        fields->addWidget(m_username, 0, 1);

        add_label(QStringLiteral("Passwort"), 1);
        m_password = new QLineEdit(qstring_from_ak_string(request.secret), &card());
        m_password->setObjectName("LadybirdSavePasswordSecret");
        m_password->setEchoMode(QLineEdit::Password);
        m_password->setAccessibleName(QStringLiteral("Passwort"));
        m_password->setInputMethodHints(Qt::ImhHiddenText | Qt::ImhSensitiveData | Qt::ImhNoPredictiveText);
        ModernDialog::add_reveal_toggle(*m_password, ChromeStyle::chrome_muted_text(palette), ratio);
        fields->addWidget(m_password, 1, 1);
        fields->setColumnStretch(1, 1);
        layout->addLayout(fields);
    }

    auto* buttons = new QHBoxLayout;
    buttons->setSpacing(8);
    auto add_button = [&](char const* name, QString const& text, auto on_click) {
        auto* button = new QPushButton(text, &card());
        button->setObjectName(name);
        button->setAttribute(Qt::WA_LayoutUsesWidgetRect);
        button->setCursor(Qt::PointingHandCursor);
        button->setAutoDefault(false);
        QObject::connect(button, &QPushButton::clicked, this, on_click);
        buttons->addWidget(button);
        return button;
    };
    QPushButton* primary = nullptr;
    if (is_saved_notice) {
        add_button("LadybirdPermissionPromptBlock", QStringLiteral("Passwörter verwalten"), [this] { answer({ 1u, {}, {} }); });
        buttons->addStretch(1);
        primary = add_button("LadybirdPermissionPromptAllowAlways", QStringLiteral("Fertig"), [this] { answer({ 0u, {}, {} }); });
    } else {
        if (!is_update)
            add_button("LadybirdPermissionPromptBlock", QStringLiteral("Nie für diese Website"), [this] { answer({ 1u, {}, {} }); });
        buttons->addStretch(1);
        add_button("LadybirdPermissionPromptBlock", is_update ? QStringLiteral("Nein danke") : QStringLiteral("Später"), [this] { answer({}); });
        primary = add_button("LadybirdPermissionPromptAllowAlways", is_update ? QStringLiteral("Aktualisieren") : QStringLiteral("Speichern"), [this] {
            answer({ 0u, ak_string_from_qstring(m_username->text().trimmed()), ak_string_from_qstring(m_password->text()) });
        });
        // NB: A password is never kept empty.
        QObject::connect(m_password, &QLineEdit::textChanged, primary, [primary](QString const& text) { primary->setEnabled(!text.isEmpty()); });
        primary->setEnabled(!m_password->text().isEmpty());
    }
    primary->setProperty("primary", true);
    primary->setDefault(true);
    layout->addSpacing(16);
    layout->addLayout(buttons);

    // NB: The labels take the style sheet's font sizes only once polished, so they are, before the popover is sized by
    //     its wrapped text.
    for (auto* child : findChildren<QWidget*>())
        child->ensurePolished();
    // NB: A button is never narrower than its label, which "Nie für diese Website" otherwise was.
    for (auto* button : card().findChildren<QPushButton*>())
        button->setMinimumWidth(button->sizeHint().width());
    adjustSize();
}

SavePasswordPopover::~SavePasswordPopover()
{
    answer({});
}

void SavePasswordPopover::answer(WebView::PasswordPromptAnswer answer)
{
    if (auto callback = AK::move(m_callback))
        callback(AK::move(answer));
    close();
}

// NB: Closing the popover by clicking elsewhere answers "later".
void SavePasswordPopover::hideEvent(QHideEvent* event)
{
    Popover::hideEvent(event);
    if (auto callback = AK::move(m_callback))
        callback({});
}

}
