/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <UI/Qt/ModernDialog.h>
#include <UI/Qt/UpdateDialog.h>

#include <QPointer>
#include <QPushButton>

namespace Ladybird {

static ModernDialog::Symbol symbol_for(UpdateDialog::Kind kind)
{
    switch (kind) {
    case UpdateDialog::Kind::UpToDate:
        return ModernDialog::Symbol::Success;
    case UpdateDialog::Kind::UpdateAvailable:
        return ModernDialog::Symbol::Download;
    case UpdateDialog::Kind::Information:
        return ModernDialog::Symbol::Information;
    case UpdateDialog::Kind::Failed:
        return ModernDialog::Symbol::Failed;
    }
    VERIFY_NOT_REACHED();
}

static QPointer<ModernDialog> s_checking_dialog;

void UpdateDialog::show_checking(QWidget* parent)
{
    if (s_checking_dialog)
        return;
    auto* dialog = new ModernDialog(parent, ModernDialog::Symbol::Download, QStringLiteral("Suche nach Updates…"),
        QStringLiteral("Dumango Browser fragt die signierte Liste der Versionen ab. Das dauert meist nur wenige Sekunden."));
    dialog->setWindowTitle(QStringLiteral("Dumango Browser"));
    dialog->show_browser_header();
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->add_busy_indicator();
    auto* cancel = dialog->add_button(QStringLiteral("Ausblenden"), ModernDialog::ButtonRole::Secondary);
    QObject::connect(cancel, &QPushButton::clicked, dialog, [dialog] { dialog->reject(); });
    s_checking_dialog = dialog;
    dialog->open();
}

void UpdateDialog::close_checking()
{
    if (auto dialog = s_checking_dialog) {
        s_checking_dialog = nullptr;
        dialog->accept();
    }
}

void UpdateDialog::show(QWidget* parent, Kind kind, QString const& title, QString const& text, QString const& versions, Vector<Button> buttons)
{
    close_checking();
    auto* dialog = new ModernDialog(parent, symbol_for(kind), title, text.toHtmlEscaped());
    dialog->setWindowTitle(QStringLiteral("Dumango Browser"));
    dialog->show_browser_header();
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    if (!versions.isEmpty())
        dialog->add_chip(versions);
    for (auto& button : buttons) {
        auto* push_button = dialog->add_button(button.text, button.primary ? ModernDialog::ButtonRole::Primary : ModernDialog::ButtonRole::Secondary);
        QObject::connect(push_button, &QPushButton::clicked, dialog, [dialog, on_click = AK::move(button.on_click)] {
            dialog->accept();
            if (on_click)
                on_click();
        });
    }
    dialog->open();
}

}
