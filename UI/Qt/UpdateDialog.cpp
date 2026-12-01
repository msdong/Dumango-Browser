/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <UI/Qt/ModernDialog.h>
#include <UI/Qt/UpdateDialog.h>

#include <QLabel>
#include <QPointer>
#include <QProgressBar>
#include <QVBoxLayout>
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

static QPointer<ModernDialog> s_install_dialog;
static QPointer<QProgressBar> s_install_progress;
static QPointer<QLabel> s_install_step;
static QPointer<QPushButton> s_install_cancel;

void UpdateDialog::show_installing(QWidget* parent, QString const& versions, Function<void()> on_cancel)
{
    close_checking();
    close_installing();
    auto* dialog = new ModernDialog(parent, ModernDialog::Symbol::Download, QStringLiteral("Update wird installiert"),
        QStringLiteral("Dumango Browser lädt die neue Version und prüft sie mit der signierten Versionsliste, bevor sie installiert wird."));
    dialog->setWindowTitle(QStringLiteral("Dumango Browser"));
    dialog->show_browser_header();
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    if (!versions.isEmpty())
        dialog->add_chip(versions);

    auto* bar = new QProgressBar(dialog);
    bar->setRange(0, 0);
    bar->setTextVisible(false);
    bar->setFixedHeight(6);
    bar->setAccessibleName(QStringLiteral("Fortschritt des Updates"));
    dialog->content().addWidget(bar);

    auto* step = new QLabel(QStringLiteral("Wird geladen…"), dialog);
    step->setTextFormat(Qt::PlainText);
    step->setAlignment(Qt::AlignHCenter);
    dialog->content().addWidget(step);

    auto* cancel = dialog->add_button(QStringLiteral("Abbrechen"), ModernDialog::ButtonRole::Secondary);
    QObject::connect(cancel, &QPushButton::clicked, dialog, [dialog, on_cancel = AK::move(on_cancel)] {
        dialog->reject();
        if (on_cancel)
            on_cancel();
    });

    s_install_dialog = dialog;
    s_install_progress = bar;
    s_install_step = step;
    s_install_cancel = cancel;
    dialog->open();
}

void UpdateDialog::set_install_progress(u64 received, u64 total)
{
    if (!s_install_progress || total == 0)
        return;
    s_install_progress->setRange(0, 1000);
    s_install_progress->setValue(static_cast<int>(min<u64>(received, total) * 1000 / total));
    if (s_install_step)
        s_install_step->setText(QStringLiteral("Wird geladen… %1 von %2 MB").arg(received / (1024 * 1024)).arg((total + 1024 * 1024 - 1) / (1024 * 1024)));
}

void UpdateDialog::set_install_step(QString const& text)
{
    if (s_install_progress)
        s_install_progress->setRange(0, 0);
    if (s_install_step)
        s_install_step->setText(text);
    // NB: The system installs the package now, which cannot be stopped halfway.
    if (s_install_cancel)
        s_install_cancel->setEnabled(false);
}

void UpdateDialog::close_installing()
{
    if (auto dialog = s_install_dialog) {
        s_install_dialog = nullptr;
        dialog->accept();
    }
}

void UpdateDialog::show(QWidget* parent, Kind kind, QString const& title, QString const& text, QString const& versions, Vector<Button> buttons)
{
    close_checking();
    close_installing();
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
