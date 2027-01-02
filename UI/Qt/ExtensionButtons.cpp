/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/Base64.h>
#include <AK/HashTable.h>
#include <AK/QuickSort.h>
#include <AK/JsonArray.h>
#include <AK/JsonObject.h>
#include <AK/JsonValue.h>
#include <UI/Qt/Application.h>
#ifndef LADYBIRD_HUB_IN_OWN_PROCESS
#    include <Hub/Application.h>
#    include <LibWebView/ExtensionHost.h>
#endif
#include <UI/Qt/BrowserWindow.h>
#include <UI/Qt/ExtensionButtons.h>
#include <UI/Qt/ExtensionContextMenu.h>
#include <UI/Qt/ExtensionsMenu.h>
#include <UI/Qt/HubConnection.h>
#include <UI/Qt/Icon.h>
#include <UI/Qt/Popover.h>
#include <UI/Qt/StringUtils.h>
#include <UI/Qt/Tab.h>
#include <UI/Qt/WebContentView.h>
#include <LibURL/Parser.h>

#include <QApplication>
#include <QContextMenuEvent>
#include <QMenu>
#include <QFrame>
#include <QHBoxLayout>
#include <QPainter>
#include <QPainterPath>
#include <QPixmap>
#include <QScreen>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>

namespace Ladybird {

static constexpr int EXTENSION_ICON_SIZE = 18;
static constexpr QSize EXTENSION_BUTTON_SIZE { 32, 28 };
// NB: Chrome lets a popup grow to 800 by 600 pixels; most extensions draw theirs about 400 pixels wide.
static constexpr QSize EXTENSION_POPUP_SIZE { 400, 580 };

static HashTable<ExtensionButtons*> s_extension_buttons;
static Optional<String> s_toolbar_json;
static bool s_tab_layout_pending = false;

class ExtensionButton final : public QToolButton {
public:
    AK_ALLOC_WITH_KMALLOC;

    ExtensionButton(String extension_id, QWidget* parent)
        : QToolButton(parent)
        , m_extension_id(AK::move(extension_id))
    {
        setAutoRaise(true);
        setFocusPolicy(Qt::TabFocus);
        setIconSize({ EXTENSION_ICON_SIZE, EXTENSION_ICON_SIZE });
        setFixedSize(EXTENSION_BUTTON_SIZE);
        setAttribute(Qt::WA_LayoutUsesWidgetRect);
    }

    String const& extension_id() const { return m_extension_id; }
    QString const& badge_text() const { return m_badge_text; }
    bool has_popup { false };
    Function<void(QPoint)> on_context_menu;

    void set_badge(QString text, QColor color)
    {
        if (m_badge_text == text && m_badge_color == color)
            return;
        m_badge_text = AK::move(text);
        m_badge_color = color;
        update();
    }

private:
    virtual void contextMenuEvent(QContextMenuEvent* event) override
    {
        if (on_context_menu)
            on_context_menu(event->globalPos());
        event->accept();
    }

    virtual void paintEvent(QPaintEvent* event) override
    {
        QToolButton::paintEvent(event);
        if (m_badge_text.isEmpty())
            return;
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        auto font = painter.font();
        font.setPixelSize(9);
        font.setBold(true);
        painter.setFont(font);
        auto text = m_badge_text.left(4);
        auto text_width = painter.fontMetrics().horizontalAdvance(text);
        QRectF badge(width() - text_width - 8, height() - 13, text_width + 6, 12);
        QPainterPath path;
        path.addRoundedRect(badge, 4, 4);
        painter.fillPath(path, m_badge_color);
        painter.setPen(Qt::white);
        painter.drawText(badge, Qt::AlignCenter, text);
    }

    String m_extension_id;
    QString m_badge_text;
    QColor m_badge_color;
};

class ExtensionPopover final : public Popover {
public:
    AK_ALLOC_WITH_KMALLOC;

    ExtensionPopover(String const& extension_id, Optional<u64> tab_view_id, QWidget* parent)
        : Popover(parent)
    {
        card().setObjectName("LadybirdExtensionPopover");
        auto* layout = new QVBoxLayout(&card());
        layout->setContentsMargins(4, 4, 4, 4);
        layout->setSpacing(0);

        // NB: The popup is a page of the extension in a view of its own, which is no tab and goes as the popup closes.
        m_view = new WebContentView(this, {}, WebContentViewInitialState { .is_private = WebView::IsPrivate::No, .maximum_frames_per_second = 60.0, .display_id = {}, .screen_shows_high_dynamic_range = false, .owner_view_id = {}, .is_tab = false });
        auto size = EXTENSION_POPUP_SIZE;
        if (auto* screen = parent ? parent->screen() : nullptr) {
            auto available = screen->availableGeometry();
            size = size.boundedTo(QSize { available.width() - 40, available.height() - 80 });
        }
        m_view->setFixedSize(size);
        layout->addWidget(m_view);
        m_view->set_system_visibility_state(Web::HTML::VisibilityState::Visible);
        if (auto* hub = HubConnection::the_if_connected())
            hub->async_extension_show_popup(extension_id, m_view->view_id(), tab_view_id);
        // NB: A page of the popup that closes itself, as with window.close(), closes the popup.
        m_view->on_close = [this] { hide(); };
    }

    virtual void hideEvent(QHideEvent* event) override
    {
        Popover::hideEvent(event);
        deleteLater();
    }

    u64 view_id() const { return m_view->view_id(); }

    void set_page_size(QSize size)
    {
        if (auto* screen = this->screen()) {
            auto available = screen->availableGeometry();
            size = size.boundedTo(QSize { available.width() - 40, available.height() - 80 });
        }
        if (m_view->size() == size)
            return;
        m_view->setFixedSize(size);
        adjustSize();
    }

    void focus_page()
    {
        m_view->setFocus(Qt::PopupFocusReason);
    }

private:
    WebContentView* m_view { nullptr };
};

static QIcon icon_of(JsonObject const& entry, QPalette const& palette)
{
    QPixmap pixmap;
    if (auto icon = entry.get_string("icon"sv); icon.has_value()) {
        // NB: The bytes come from the extension. Naming the format keeps them away from every other image plugin of Qt.
        if (auto bytes = decode_base64(icon->bytes_as_string_view()); !bytes.is_error()) {
            auto size = static_cast<uint>(bytes.value().size());
            if (!pixmap.loadFromData(bytes.value().data(), size, "PNG"))
                pixmap.loadFromData(bytes.value().data(), size, "JPG");
        }
    }
    if (pixmap.isNull())
        return create_chrome_icon(ChromeIcon::Globe, palette);
    return QIcon(pixmap);
}

ExtensionButtons::ExtensionButtons(QWidget* parent)
    : QWidget(parent)
{
    setObjectName("LadybirdExtensionButtons");
    setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    m_layout = new QHBoxLayout(this);
    m_layout->setContentsMargins(0, 0, 0, 0);
    m_layout->setSpacing(2);
    // NB: The puzzle button stays right of the pinned buttons, as in Chrome.
    m_menu_button = new QToolButton(this);
    m_menu_button->setAutoRaise(true);
    m_menu_button->setFocusPolicy(Qt::TabFocus);
    m_menu_button->setIconSize({ EXTENSION_ICON_SIZE, EXTENSION_ICON_SIZE });
    m_menu_button->setFixedSize(EXTENSION_BUTTON_SIZE);
    m_menu_button->setAttribute(Qt::WA_LayoutUsesWidgetRect);
    m_menu_button->setIcon(create_chrome_icon(ChromeIcon::Puzzle, palette()));
    m_menu_button->setToolTip(QStringLiteral("Erweiterungen"));
    m_menu_button->setAccessibleName(QStringLiteral("Erweiterungen"));
    m_layout->addWidget(m_menu_button, 0, Qt::AlignVCenter);
    QObject::connect(m_menu_button, &QToolButton::clicked, this, [this] { open_menu(); });
    s_extension_buttons.set(this);
    watch_parent();
    if (!s_toolbar_json.has_value()) {
#ifdef LADYBIRD_HUB_IN_OWN_PROCESS
        if (auto* hub = HubConnection::the_if_connected())
            s_toolbar_json = hub->extension_toolbar();
#else
        // NB: The Hub in this process answers on this thread, so it is asked directly rather than through IPC.
        if (Hub::Application::has_extension_host())
            s_toolbar_json = Hub::Application::extension_host().toolbar_json();
#endif
    }
    update_buttons();
}

ExtensionButtons::~ExtensionButtons()
{
    s_extension_buttons.remove(this);
}

void ExtensionButtons::popup_did_measure(u64 view_id, int width, int height)
{
    for (auto* buttons : s_extension_buttons) {
        auto popover = buttons->m_popover;
        if (!popover || popover->view_id() != view_id)
            continue;
        popover->set_page_size({ width, height });
        if (buttons->m_popover_anchor)
            move_popover_below(*popover, *buttons->m_popover_anchor, PopoverAlignment::Trailing);
        return;
    }
}

void ExtensionButtons::toolbar_changed(String json)
{
    s_toolbar_json = AK::move(json);
    for (auto* buttons : s_extension_buttons)
        buttons->update_buttons();
}

void ExtensionButtons::update_buttons()
{
    auto json = JsonValue::from_string(s_toolbar_json.value_or("[]"_string));
    if (json.is_error() || !json.value().is_array()) {
        hide();
        return;
    }
    auto const& entries = json.value().as_array();
    auto tab_view_id = current_tab_view_id ? current_tab_view_id() : Optional<u64> {};

    // NB: Buttons stay as they are where the extensions stay, so a button the user is about to press doesn't move. Only
    //     pinned extensions with an action have one; all of them are in the menu.
    auto shows_button = [](JsonObject const& entry) {
        return entry.get_bool("hasAction"sv).value_or(true) && entry.get_bool("pinned"sv).value_or(true);
    };
    Vector<String> ids;
    size_t entry_count = 0;
    entries.for_each([&](JsonValue const& value) {
        if (!value.is_object())
            return;
        ++entry_count;
        if (auto id = value.as_object().get_string("id"sv); id.has_value() && shows_button(value.as_object()))
            ids.append(*id);
    });
    for (size_t index = 0; index < m_buttons.size();) {
        if (ids.contains_slow(m_buttons[index]->extension_id())) {
            ++index;
            continue;
        }
        if (m_popover_anchor == m_buttons[index])
            m_popover_anchor = m_menu_button;
        m_buttons[index]->deleteLater();
        m_buttons.remove(index);
    }

    entries.for_each([&](JsonValue const& value) {
        if (!value.is_object())
            return;
        auto const& entry = value.as_object();
        auto id = entry.get_string("id"sv);
        if (!id.has_value() || !shows_button(entry))
            return;
        ExtensionButton* button = nullptr;
        for (auto* existing : m_buttons) {
            if (existing->extension_id() == *id)
                button = existing;
        }
        if (!button) {
            button = new ExtensionButton(*id, this);
            // NB: New buttons go before the puzzle button.
            m_layout->insertWidget(m_layout->indexOf(m_menu_button), button, 0, Qt::AlignVCenter);
            m_buttons.append(button);
            button->on_context_menu = [this, id = *id](QPoint position) { show_context_menu(id, position); };
            QObject::connect(button, &QToolButton::clicked, this, [this, button] {
                auto tab = current_tab_view_id ? current_tab_view_id() : Optional<u64> {};
                if (button->has_popup) {
                    show_popover(button->extension_id(), *button);
                    return;
                }
                if (auto* hub = HubConnection::the_if_connected())
                    hub->async_extension_action_clicked(button->extension_id(), tab);
            });
        }
        auto title = qstring_from_ak_string(entry.get_string("title"sv).value_or({}));
        button->setToolTip(title);
        button->setAccessibleName(title);
        button->has_popup = entry.get_bool("hasPopup"sv).value_or(false);
        button->setEnabled(entry.get_bool("enabled"sv).value_or(true));
        button->setIcon(icon_of(entry, palette()));

        String badge = entry.get_string("badge"sv).value_or({});
        if (tab_view_id.has_value()) {
            if (auto tab_badges = entry.get_object("tabBadges"sv); tab_badges.has_value())
                if (auto for_tab = tab_badges->get_string(String::number(*tab_view_id)); for_tab.has_value())
                    badge = *for_tab;
        }
        auto color = QColor(qstring_from_ak_string(entry.get_string("badgeColor"sv).value_or("#666666"_string)));
        button->set_badge(qstring_from_ak_string(badge), color.isValid() ? color : QColor(0x66, 0x66, 0x66));
    });
    m_menu_button->setVisible(entry_count != 0);
    setVisible(entry_count != 0);
    fit_buttons();
}

void ExtensionButtons::open_menu()
{
    if (m_menu) {
        m_menu->hide();
        return;
    }
    close_popover();
    auto json = JsonValue::from_string(s_toolbar_json.value_or("[]"_string));
    if (json.is_error() || !json.value().is_array())
        return;
    Vector<ExtensionsMenu::Entry> entries;
    json.value().as_array().for_each([&](JsonValue const& value) {
        if (!value.is_object())
            return;
        auto const& entry = value.as_object();
        auto id = entry.get_string("id"sv);
        if (!id.has_value())
            return;
        entries.append({
            .id = *id,
            .name = qstring_from_ak_string(entry.get_string("name"sv).value_or(*id)),
            .icon = icon_of(entry, palette()),
            .has_action = entry.get_bool("hasAction"sv).value_or(true),
            .has_options = entry.get_bool("hasOptions"sv).value_or(false),
            .pinned = entry.get_bool("pinned"sv).value_or(true),
            .from_web_store = entry.get_bool("webStore"sv).value_or(false),
            .unpacked = entry.get_bool("unpacked"sv).value_or(false),
        });
    });
    quick_sort(entries, [](auto const& a, auto const& b) { return a.name.localeAwareCompare(b.name) < 0; });
    m_menu = new ExtensionsMenu(AK::move(entries), window());
    m_menu->on_activate = [this](String const& id) { activate(id); };
    m_menu->on_pin = [](String const& id, bool pinned) {
        if (auto* hub = HubConnection::the_if_connected())
            hub->async_extension_set_pinned(id, pinned);
    };
    m_menu->on_context_menu = [this](String const& id, QPoint position) { show_context_menu(id, position); };
    m_menu->on_manage = [this] {
        if (auto* browser_window = as_if<BrowserWindow>(window()))
            browser_window->new_tab_from_url(URL::Parser::basic_parse("about:settings#extensions"sv).release_value(), Web::HTML::ActivateTab::Yes, BrowserWindow::TabLocation::after_current_tab());
    };
    m_menu->adjustSize();
    move_popover_below(*m_menu, *m_menu_button, PopoverAlignment::Trailing);
    m_menu->show();
}

void ExtensionButtons::show_context_menu(String const& extension_id, QPoint global_position)
{
    auto json = JsonValue::from_string(s_toolbar_json.value_or("[]"_string));
    if (json.is_error() || !json.value().is_array())
        return;
    Optional<ExtensionMenuTarget> target;
    json.value().as_array().for_each([&](JsonValue const& value) {
        if (target.has_value() || !value.is_object() || value.as_object().get_string("id"sv) != extension_id)
            return;
        auto const& entry = value.as_object();
        target = ExtensionMenuTarget {
            .id = extension_id,
            .name = qstring_from_ak_string(entry.get_string("name"sv).value_or(extension_id)),
            .has_action = entry.get_bool("hasAction"sv).value_or(true),
            .has_options = entry.get_bool("hasOptions"sv).value_or(false),
            .pinned = entry.get_bool("pinned"sv).value_or(true),
            .from_web_store = entry.get_bool("webStore"sv).value_or(false),
            .unpacked = entry.get_bool("unpacked"sv).value_or(false),
        };
    });
    if (!target.has_value())
        return;
    // NB: The menu takes the place of the popup and the extensions menu, as in Chrome.
    close_popover();
    m_context_menu = show_extension_context_menu(*this, *target, global_position, [window = QPointer<QWidget> { window() }](String const& url) {
        auto parsed = URL::Parser::basic_parse(url);
        if (auto* browser_window = as_if<BrowserWindow>(window.data()); browser_window && parsed.has_value())
            browser_window->new_tab_from_url(*parsed, Web::HTML::ActivateTab::Yes, BrowserWindow::TabLocation::after_current_tab());
    });
}

QMenu* ExtensionButtons::context_menu() const
{
    return m_context_menu.data();
}

QWidget* ExtensionButtons::menu() const
{
    return m_menu.data();
}

void ExtensionButtons::activate(String const& extension_id)
{
    auto json = JsonValue::from_string(s_toolbar_json.value_or("[]"_string));
    if (json.is_error() || !json.value().is_array())
        return;
    Optional<JsonObject> found;
    json.value().as_array().for_each([&](JsonValue const& value) {
        if (value.is_object() && value.as_object().get_string("id"sv) == extension_id)
            found = value.as_object();
    });
    if (!found.has_value())
        return;
    auto* hub = HubConnection::the_if_connected();
    if (!found->get_bool("hasAction"sv).value_or(true)) {
        if (hub)
            hub->async_extension_open_options(extension_id);
        return;
    }
    if (found->get_bool("hasPopup"sv).value_or(false)) {
        // NB: The popup of a pinned extension hangs from its button, any other from the puzzle button. A pinned button
        //     that did not fit shows while its popup is open, as in Chrome.
        QWidget* anchor = m_menu_button;
        for (auto* button : m_buttons) {
            if (button->extension_id() != extension_id)
                continue;
            if (button->isHidden()) {
                m_popped_out_id = extension_id;
                fit_buttons();
            }
            anchor = button;
        }
        show_popover(extension_id, *anchor);
        return;
    }
    auto tab = current_tab_view_id ? current_tab_view_id() : Optional<u64> {};
    if (hub)
        hub->async_extension_action_clicked(extension_id, tab);
}

void ExtensionButtons::show_popover(String const& extension_id, QWidget& button)
{
    if (m_popover) {
        m_popover->hide();
        return;
    }
    auto tab = current_tab_view_id ? current_tab_view_id() : Optional<u64> {};
    m_popover = new ExtensionPopover(extension_id, tab, window());
    m_popover_anchor = &button;
    QObject::connect(m_popover, &QObject::destroyed, this, [this] {
        if (m_popped_out_id.is_empty())
            return;
        m_popped_out_id = {};
        fit_buttons_soon();
    });
    m_popover->adjustSize();
    move_popover_below(*m_popover, button, PopoverAlignment::Trailing);
    m_popover->show();
    m_popover->focus_page();
}

QWidget* ExtensionButtons::button_widget(size_t index) const
{
    return m_buttons[index];
}

String const& ExtensionButtons::button_extension_id(size_t index) const
{
    return m_buttons[index]->extension_id();
}

JsonArray ExtensionButtons::state() const
{
    JsonArray buttons;
    for (auto* button : m_buttons) {
        JsonObject entry;
        entry.set("id"sv, button->extension_id());
        entry.set("title"sv, ak_string_from_qstring(button->toolTip()));
        entry.set("badge"sv, ak_string_from_qstring(button->badge_text()));
        entry.set("hasPopup"sv, button->has_popup);
        entry.set("visible"sv, button->isVisibleTo(window()));
        buttons.must_append(AK::move(entry));
    }
    return buttons;
}

bool ExtensionButtons::press(StringView extension_id)
{
    for (auto* button : m_buttons) {
        if (button->extension_id() == extension_id) {
            // NB: A button that did not fit is pressed as its row in the puzzle menu would be.
            if (button->isHidden())
                activate(button->extension_id());
            else
                button->click();
            return true;
        }
    }
    return false;
}

QWidget* ExtensionButtons::popover() const
{
    return m_popover.data();
}

void ExtensionButtons::close_popover()
{
    if (m_popover)
        m_popover->hide();
    if (m_menu)
        m_menu->hide();
}

void ExtensionButtons::send_tab_layout_soon()
{
    if (s_tab_layout_pending)
        return;
    s_tab_layout_pending = true;
    QTimer::singleShot(0, [] {
        s_tab_layout_pending = false;
        auto* hub = HubConnection::the_if_connected();
        if (!hub)
            return;
        Vector<u64> view_ids;
        Vector<u64> window_ids;
        Vector<u32> indices;
        Vector<bool> active;
        Vector<bool> pinned;
        Optional<u64> focused_window_id;
        for (auto* widget : QApplication::topLevelWidgets()) {
            auto* window = as_if<BrowserWindow>(widget);
            if (!window || window->is_private() == WebView::IsPrivate::Yes)
                continue;
            // NB: A window keeps its number for the tabs API while it lives.
            auto window_id = window->property("dumangoExtensionWindowId").toULongLong();
            if (window_id == 0) {
                static u64 s_next_window_id = 1;
                window_id = s_next_window_id++;
                window->setProperty("dumangoExtensionWindowId", QVariant::fromValue<qulonglong>(window_id));
            }
            if (window->isActiveWindow())
                focused_window_id = window_id;
            for (int index = 0; index < window->tab_count(); ++index) {
                auto* tab = window->tab_at(index);
                if (!tab || !tab->is_loaded())
                    continue;
                view_ids.append(tab->view().view_id());
                window_ids.append(window_id);
                indices.append(static_cast<u32>(index));
                active.append(tab == window->current_tab());
                pinned.append(tab->is_pinned());
            }
        }
        hub->async_extension_tab_layout(AK::move(view_ids), AK::move(window_ids), AK::move(indices), AK::move(active), AK::move(pinned), focused_window_id);
    });
}

}
