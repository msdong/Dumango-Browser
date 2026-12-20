/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <LibURL/Parser.h>
#include <LibWebView/ExtensionWebStore.h>
#include <UI/Qt/Application.h>
#include <UI/Qt/BrowserWindow.h>
#include <UI/Qt/NotificationBar.h>
#include <UI/Qt/StringUtils.h>
#include <UI/Qt/Tab.h>

#include <QBoxLayout>

namespace Ladybird {

// On an extension's page in the Chrome Web Store, whose own button only works in Chrome, a bar offers to add the
// extension to the browser. The settings then show what it may do before anything is installed.
void Tab::update_web_store_bar(URL::URL const& url)
{
    auto id = WebView::web_store_id_of_page(url);
    if (!id.has_value() || Application::is_banking_window() || m_window->is_private() == WebView::IsPrivate::Yes || qstring_from_ak_string(*id) == m_web_store_bar_closed_for) {
        remove_web_store_bar();
        return;
    }
    auto extension_id = qstring_from_ak_string(*id);
    if (m_web_store_bar && m_web_store_bar->property("extension").toString() == extension_id)
        return;
    remove_web_store_bar();

    Vector<NotificationBar::Button> buttons;
    buttons.append({ QStringLiteral("Zu Dumango hinzufügen"), [this, id = *id] {
                        auto settings_url = URL::Parser::basic_parse(MUST(String::formatted("about:settings#webstore={}", id)));
                        if (settings_url.has_value())
                            m_window->new_tab_from_url(*settings_url, Web::HTML::ActivateTab::Yes, BrowserWindow::TabLocation::after_current_tab());
                    } });
    m_web_store_bar = new NotificationBar(*this, QStringLiteral("Diese Erweiterung lässt sich in Dumango installieren."), AK::move(buttons), [this, extension_id] {
        m_web_store_bar_closed_for = extension_id;
        remove_web_store_bar();
    },
        NotificationBar::Kind::Offer, QStringLiteral("Die Schaltfläche des Stores funktioniert nur in Chrome."));
    m_web_store_bar->setProperty("extension", extension_id);
    auto* tab_layout = static_cast<QBoxLayout*>(layout());
    tab_layout->insertWidget(tab_layout->indexOf(m_view), m_web_store_bar);
}

void Tab::remove_web_store_bar()
{
    if (!m_web_store_bar)
        return;
    layout()->removeWidget(m_web_store_bar);
    m_web_store_bar->hide();
    m_web_store_bar->deleteLater();
    m_web_store_bar = nullptr;
}

}
