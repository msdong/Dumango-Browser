/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <UI/Qt/ModernDialog.h>
#include <UI/Qt/UpdateDialog.h>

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

void UpdateDialog::show(QWidget* parent, Kind kind, QString const& title, QString const& text, QString const& versions, Vector<Button> buttons)
{
    auto* dialog = new ModernDialog(parent, symbol_for(kind), title, text.toHtmlEscaped());
    dialog->setWindowTitle(QStringLiteral("Dumango Browser"));
    dialog->show_logo_before_title();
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
