/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/Base64.h>
#include <AK/HashTable.h>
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
#include <UI/Qt/HubConnection.h>
#include <UI/Qt/Icon.h>
#include <UI/Qt/Popover.h>
#include <UI/Qt/StringUtils.h>
#include <UI/Qt/Tab.h>
#include <UI/Qt/WebContentView.h>

#include <QApplication>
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

    void set_badge(QString text, QColor color)
    {
        if (m_badge_text == text && m_badge_color == color)
            return;
        m_badge_text = AK::move(text);
        m_badge_color = color;
        update();
    }

private:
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

ExtensionButtons::ExtensionButtons(QWidget* parent)
    : QWidget(parent)
{
    setObjectName("LadybirdExtensionButtons");
    setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    m_layout = new QHBoxLayout(this);
    m_layout->setContentsMargins(0, 0, 0, 0);
    m_layout->setSpacing(2);
    s_extension_buttons.set(this);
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

    // NB: Buttons stay as they are where the extensions stay, so a button the user is about to press doesn't move.
    Vector<String> ids;
    entries.for_each([&](JsonValue const& value) {
        if (value.is_object())
            if (auto id = value.as_object().get_string("id"sv); id.has_value())
                ids.append(*id);
    });
    for (size_t index = 0; index < m_buttons.size();) {
        if (ids.contains_slow(m_buttons[index]->extension_id())) {
            ++index;
            continue;
        }
        m_buttons[index]->deleteLater();
        m_buttons.remove(index);
    }

    entries.for_each([&](JsonValue const& value) {
        if (!value.is_object())
            return;
        auto const& entry = value.as_object();
        auto id = entry.get_string("id"sv);
        if (!id.has_value())
            return;
        ExtensionButton* button = nullptr;
        for (auto* existing : m_buttons) {
            if (existing->extension_id() == *id)
                button = existing;
        }
        if (!button) {
            button = new ExtensionButton(*id, this);
            m_layout->addWidget(button, 0, Qt::AlignVCenter);
            m_buttons.append(button);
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

        QPixmap pixmap;
        if (auto icon = entry.get_string("icon"sv); icon.has_value()) {
            if (auto bytes = decode_base64(icon->bytes_as_string_view()); !bytes.is_error())
                pixmap.loadFromData(bytes.value().data(), static_cast<uint>(bytes.value().size()));
        }
        if (pixmap.isNull())
            button->setIcon(create_chrome_icon(ChromeIcon::Globe, palette()));
        else
            button->setIcon(QIcon(pixmap));

        String badge = entry.get_string("badge"sv).value_or({});
        if (tab_view_id.has_value()) {
            if (auto tab_badges = entry.get_object("tabBadges"sv); tab_badges.has_value())
                if (auto for_tab = tab_badges->get_string(String::number(*tab_view_id)); for_tab.has_value())
                    badge = *for_tab;
        }
        auto color = QColor(qstring_from_ak_string(entry.get_string("badgeColor"sv).value_or("#666666"_string)));
        button->set_badge(qstring_from_ak_string(badge), color.isValid() ? color : QColor(0x66, 0x66, 0x66));
    });
    setVisible(!m_buttons.is_empty());
}

void ExtensionButtons::show_popover(String const& extension_id, ExtensionButton& button)
{
    if (m_popover) {
        m_popover->hide();
        return;
    }
    auto tab = current_tab_view_id ? current_tab_view_id() : Optional<u64> {};
    m_popover = new ExtensionPopover(extension_id, tab, window());
    m_popover_anchor = &button;
    m_popover->adjustSize();
    move_popover_below(*m_popover, button, PopoverAlignment::Trailing);
    m_popover->show();
    m_popover->focus_page();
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
