/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <UI/Qt/ChromeStyle.h>
#include <UI/Qt/SavePasswordPopover.h>
#include <UI/Qt/StringUtils.h>
#include <UI/Qt/Theme.h>

#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QVBoxLayout>

namespace Ladybird {

SavePasswordPopover::SavePasswordPopover(QWidget* parent, WebView::PasswordPromptRequest const& request, QString const& site, WebView::PasswordPromptCallback callback)
    : Popover(parent)
    , m_callback(AK::move(callback))
{
    card().setObjectName("LadybirdPermissionPrompt");
    setStyleSheet(ChromeStyle::permission_prompt_style_sheet(Theme::chrome_palette(*parent)) + with_system_font_sizes(QStringLiteral(R"(
QLineEdit#LadybirdSavePasswordUsername {
    min-height: 28px;
    padding: 0 8px;
    border-radius: 7px;
    font-size: 13px;
}
QLineEdit#LadybirdSavePasswordUsername {
    border: 1px solid palette(mid);
}
QPushButton#LadybirdPermissionPromptAllowAlways {
    font-weight: 600;
    color: palette(highlighted-text);
    background: palette(highlight);
}
)")));

    auto is_update = request.kind == WebView::PasswordPromptKind::Update;
    auto* layout = new QVBoxLayout(&card());
    layout->setContentsMargins(16, 14, 16, 14);
    layout->setSpacing(8);
    card().setMinimumWidth(320);

    auto* title = new QLabel(is_update ? QStringLiteral("Passwort aktualisieren?") : QStringLiteral("Passwort speichern?"), &card());
    title->setObjectName("LadybirdPermissionPromptTitle");
    layout->addWidget(title);

    auto* hint = new QLabel(is_update
            ? QStringLiteral("Das gespeicherte Passwort für %1 wird durch das neue ersetzt.").arg(site)
            : QStringLiteral("Für %1, verschlüsselt in deinem Profil. Beim nächsten Besuch wird es für dich eingesetzt.").arg(site),
        &card());
    hint->setObjectName("LadybirdPermissionPromptHint");
    hint->setWordWrap(true);
    layout->addWidget(hint);

    m_username = new QLineEdit(qstring_from_ak_string(request.username), &card());
    m_username->setObjectName("LadybirdSavePasswordUsername");
    m_username->setPlaceholderText(QStringLiteral("Benutzername"));
    m_username->setAccessibleName(QStringLiteral("Benutzername"));
    m_username->setReadOnly(is_update);
    layout->addWidget(m_username);

    auto* buttons = new QHBoxLayout;
    buttons->setSpacing(6);
    auto add_button = [&](char const* name, QString const& text, auto on_click) {
        auto* button = new QPushButton(text, &card());
        button->setObjectName(name);
        button->setAttribute(Qt::WA_LayoutUsesWidgetRect);
        button->setCursor(Qt::PointingHandCursor);
        QObject::connect(button, &QPushButton::clicked, this, on_click);
        buttons->addWidget(button);
        return button;
    };
    if (!is_update)
        add_button("LadybirdPermissionPromptBlock", QStringLiteral("Nie für diese Website"), [this] { answer({ 1u, {} }); });
    buttons->addStretch(1);
    add_button("LadybirdPermissionPromptBlock", QStringLiteral("Später"), [this] { answer({}); });
    auto* save = add_button("LadybirdPermissionPromptAllowAlways", is_update ? QStringLiteral("Aktualisieren") : QStringLiteral("Speichern"), [this] {
        answer({ 0u, ak_string_from_qstring(m_username->text().trimmed()) });
    });
    save->setDefault(true);
    layout->addSpacing(4);
    layout->addLayout(buttons);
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
