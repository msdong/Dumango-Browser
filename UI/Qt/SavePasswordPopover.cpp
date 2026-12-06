/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <UI/Qt/ChromeStyle.h>
#include <UI/Qt/Icon.h>
#include <UI/Qt/SavePasswordPopover.h>
#include <UI/Qt/StringUtils.h>
#include <UI/Qt/Theme.h>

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
QLineEdit#LadybirdSavePasswordUsername {
    min-height: 32px;
    padding: 0 10px;
    border-radius: 8px;
    font-size: 13px;
    border: 1px solid %1;
    background: %2;
    color: %3;
}
QLineEdit#LadybirdSavePasswordUsername:focus {
    border: 2px solid %4;
    padding: 0 9px;
}
)")
                           .arg(css(ChromeStyle::chrome_control_border(palette)), css(ChromeStyle::chrome_surface(palette)), css(ChromeStyle::chrome_text(palette)), css(ChromeStyle::chrome_accent()));
    setStyleSheet(ChromeStyle::permission_prompt_style_sheet(palette) + with_system_font_sizes(field_style));

    auto is_update = request.kind == WebView::PasswordPromptKind::Update;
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
    QColor key_color(0x7c, 0x4d, 0xdb);
    auto tint = key_color;
    tint.setAlphaF(ChromeStyle::is_dark(palette) ? 0.24 : 0.13);
    symbol->setStyleSheet(QStringLiteral("QLabel#LadybirdPermissionPromptIcon { background: %1; border-radius: 20px; }").arg(ChromeStyle::style_sheet_color(tint)));
    symbol->setPixmap(create_chrome_icon(ChromeIcon::Lock, key_color).pixmap(QSize(20, 20), devicePixelRatioF()));
    header->addWidget(symbol, 0, Qt::AlignTop);

    auto* heading = new QVBoxLayout;
    heading->setSpacing(3);
    auto* title = new QLabel(is_update ? QStringLiteral("Passwort aktualisieren?") : QStringLiteral("Passwort speichern?"), &card());
    title->setObjectName("LadybirdPermissionPromptQuestion");
    heading->addWidget(title);

    auto* hint = new QLabel(is_update
            ? QStringLiteral("Das gespeicherte Passwort für %1 wird durch das neue ersetzt.").arg(site)
            : QStringLiteral("Für %1, verschlüsselt in deinem Profil. Beim nächsten Besuch wird es für dich eingesetzt.").arg(site),
        &card());
    hint->setObjectName("LadybirdPermissionPromptBody");
    hint->setWordWrap(true);
    // NB: The text wraps, so it gets its width before the popover is sized, which tells it its height.
    hint->setFixedWidth(card_width - 2 * 18 - 40 - 14);
    heading->addWidget(hint);
    header->addLayout(heading, 1);
    layout->addLayout(header);
    layout->addSpacing(14);

    m_username = new QLineEdit(qstring_from_ak_string(request.username), &card());
    m_username->setObjectName("LadybirdSavePasswordUsername");
    m_username->setPlaceholderText(QStringLiteral("Benutzername"));
    m_username->setAccessibleName(QStringLiteral("Benutzername"));
    m_username->setReadOnly(is_update);
    layout->addWidget(m_username);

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
    if (!is_update)
        add_button("LadybirdPermissionPromptBlock", QStringLiteral("Nie für diese Website"), [this] { answer({ 1u, {} }); });
    buttons->addStretch(1);
    add_button("LadybirdPermissionPromptBlock", QStringLiteral("Später"), [this] { answer({}); });
    auto* save = add_button("LadybirdPermissionPromptAllowAlways", is_update ? QStringLiteral("Aktualisieren") : QStringLiteral("Speichern"), [this] {
        answer({ 0u, ak_string_from_qstring(m_username->text().trimmed()) });
    });
    save->setProperty("primary", true);
    save->setDefault(true);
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
