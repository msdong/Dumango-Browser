/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <LibWebView/ExtensionWebStore.h>
#include <UI/Qt/ExtensionContextMenu.h>
#include <UI/Qt/HubConnection.h>

#include <QMenu>
#include <QMessageBox>
#include <QPointer>
#include <QPushButton>

#include <memory>

namespace Ladybird {

static void ask_to_remove(QWidget& parent, ExtensionMenuTarget const& target)
{
    auto* dialog = new QMessageBox(&parent);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setIcon(QMessageBox::Icon::Question);
    dialog->setWindowTitle(QStringLiteral("„%1“ entfernen?").arg(target.name));
    dialog->setTextFormat(Qt::PlainText);
    dialog->setText(QStringLiteral("„%1“ entfernen?").arg(target.name));
    dialog->setInformativeText(target.unpacked
            ? QStringLiteral("Die Erweiterung und ihre gespeicherten Daten werden entfernt. Der Ordner, aus dem sie geladen wurde, bleibt erhalten.")
            : QStringLiteral("Die Erweiterung und ihre gespeicherten Daten werden entfernt."));
    auto* remove_button = dialog->addButton(QStringLiteral("Entfernen"), QMessageBox::ButtonRole::AcceptRole);
    dialog->addButton(QStringLiteral("Abbrechen"), QMessageBox::ButtonRole::RejectRole);
    dialog->setDefaultButton(remove_button);
    QObject::connect(dialog, &QDialog::finished, dialog, [dialog = QPointer<QMessageBox> { dialog }, remove_button, id = target.id](auto) {
        if (!dialog || dialog->clickedButton() != remove_button)
            return;
        if (auto* hub = HubConnection::the_if_connected())
            hub->async_extension_uninstall(id);
    });
    dialog->open();
}

QMenu* show_extension_context_menu(QWidget& parent, ExtensionMenuTarget const& target, QPoint global_position, Function<void(String const& url)> open_url)
{
    auto* menu = new QMenu(&parent);
    menu->setAttribute(Qt::WA_DeleteOnClose);
    auto shared_open = [open = std::make_shared<Function<void(String const&)>>(move(open_url))](String const& url) {
        if (*open)
            (*open)(url);
    };

    // NB: The first entry names the extension; for one from the store it opens its page there, as in Chrome.
    auto* title = menu->addAction(target.name);
    if (target.from_web_store) {
        title->setToolTip(QStringLiteral("Seite im Chrome Web Store öffnen"));
        QObject::connect(title, &QAction::triggered, menu, [shared_open, id = target.id] { shared_open(WebView::web_store_page_url(id)); });
    } else {
        title->setEnabled(false);
    }
    menu->addSeparator();

    auto* options = menu->addAction(QStringLiteral("&Optionen"));
    options->setEnabled(target.has_options);
    QObject::connect(options, &QAction::triggered, menu, [id = target.id] {
        if (auto* hub = HubConnection::the_if_connected())
            hub->async_extension_open_options(id);
    });

    if (target.has_action) {
        auto* pin = menu->addAction(target.pinned ? QStringLiteral("Von der Symbolleiste &lösen") : QStringLiteral("An die Symbolleiste &anheften"));
        QObject::connect(pin, &QAction::triggered, menu, [id = target.id, pinned = !target.pinned] {
            if (auto* hub = HubConnection::the_if_connected())
                hub->async_extension_set_pinned(id, pinned);
        });
    }

    auto* disable = menu->addAction(QStringLiteral("&Deaktivieren"));
    QObject::connect(disable, &QAction::triggered, menu, [id = target.id] {
        if (auto* hub = HubConnection::the_if_connected())
            hub->async_extension_set_enabled(id, false);
    });

    auto* remove = menu->addAction(QStringLiteral("Aus Dumango &entfernen…"));
    QObject::connect(remove, &QAction::triggered, &parent, [parent = QPointer<QWidget> { &parent }, target] {
        if (parent)
            ask_to_remove(*parent, target);
    });

    menu->addSeparator();
    auto* manage = menu->addAction(QStringLiteral("Erweiterungen &verwalten"));
    QObject::connect(manage, &QAction::triggered, menu, [shared_open] { shared_open("about:settings#extensions"_string); });

    menu->popup(global_position);
    return menu;
}

}
