/*
 * Copyright (c) 2025-2026, Tim Flynn <trflynn89@ladybird.org>
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <LibURL/Parser.h>
#include <LibWebView/Application.h>
#include <LibWebView/HistoryStore.h>
#include <UI/Qt/Application.h>
#include <UI/Qt/Bookmarks.h>
#include <UI/Qt/BrowserWindow.h>
#include <UI/Qt/ChromeStyle.h>
#include <UI/Qt/Icon.h>
#include <UI/Qt/Menu.h>
#include <UI/Qt/StringUtils.h>
#include <UI/Qt/Tab.h>
#include <UI/Qt/Theme.h>
#include <UI/Qt/WebContentView.h>

#include <QAction>
#include <QApplication>
#include <QByteArray>
#include <QEvent>
#include <QGuiApplication>
#include <QHash>
#include <QKeyEvent>
#include <QLineEdit>
#include <QMouseEvent>
#include <QScreen>
#include <QScrollBar>
#include <QTreeWidget>
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QMenu>
#include <QPointer>
#include <QPushButton>
#include <QTimer>
#include <QToolButton>
#include <QWidget>

namespace Ladybird {

static constexpr auto DYNAMIC_HISTORY_MENU_ITEM_PROPERTY = "LadybirdDynamicHistoryMenuItem";
static constexpr size_t RECENT_HISTORY_MENU_ITEM_LIMIT = 15;
static constexpr size_t RECENTLY_CLOSED_MENU_ITEM_LIMIT = 10;

static void set_action_shortcuts(QAction&, ActionID);

class ActionObserver final : public Action::Observer {
public:
    static NonnullOwnPtr<ActionObserver> create(Action& action, QAction& qaction, IncludeActionIcon include_action_icon)
    {
        return adopt_own(*new ActionObserver(action, qaction, include_action_icon));
    }

    virtual ~ActionObserver() override
    {
        QObject::disconnect(m_triggered_connection);
        QObject::disconnect(m_destroyed_connection);
    }

    virtual void on_text_changed(Action& action) override
    {
        if (m_action)
            m_action->setText(qstring_from_ak_string(action.text()));
    }

    virtual void on_tooltip_changed(Action& action) override
    {
        if (m_action)
            m_action->setToolTip(qstring_from_ak_string(action.tooltip()));
    }

    virtual void on_enabled_state_changed(Action& action) override
    {
        if (m_action)
            m_action->setEnabled(action.enabled());
    }

    virtual void on_visible_state_changed(Action& action) override
    {
        if (m_action) {
            m_action->setVisible(action.visible());

            for (auto* object : m_action->associatedObjects()) {
                if (auto* tool_button = as_if<QToolButton>(object))
                    tool_button->setVisible(action.visible());
            }
        }
    }

    virtual void on_engaged_state_changed(Action& action) override
    {
        if (m_include_action_icon == IncludeActionIcon::No)
            return;

        if (!m_action)
            return;

        switch (action.id()) {
        case ActionID::ToggleVerticalTabsExpanded:
            if (auto* parent = as_if<QWidget>(m_action->parent())) {
                auto const& tab_settings = Application::settings().tab_settings();
                auto icon = tab_settings.vertical_tabs_position == WebView::VerticalTabsPosition::Right ? ChromeIcon::SidebarRight : ChromeIcon::Sidebar;
                m_action->setIcon(create_chrome_icon(icon, parent->palette()));
            }
            break;

        case ActionID::ToggleBookmark:
        case ActionID::ToggleBookmarkViaToolbar:
            // A bookmarked page's star is filled in.
            if (auto* parent = as_if<QWidget>(m_action->parent())) {
                auto icon = action.engaged() ? ChromeIcon::StarFilled : ChromeIcon::Star;
                m_action->setIcon(create_chrome_icon(icon, parent->palette()));
            }
            break;

        case ActionID::TranslatePage:
            if (auto* parent = as_if<QWidget>(m_action->parent()))
                m_action->setIcon(create_translate_icon(parent->palette(), action.engaged()));
            break;

        default:
            break;
        }
    }

    virtual void on_checked_state_changed(Action& action) override
    {
        if (m_action)
            m_action->setChecked(action.checked());
    }

    // QAction has no busy state, so it's a property, and the buttons that show it learn of a change as of any other.
    virtual void on_busy_state_changed(Action& action) override
    {
        if (!m_action || m_action->property(BUSY_ACTION_PROPERTY).toBool() == action.busy())
            return;
        m_action->setProperty(BUSY_ACTION_PROPERTY, action.busy());
        Q_EMIT m_action->changed();
    }

    virtual void on_shortcut_hint_changed(Action& action) override
    {
        if (!m_action)
            return;

        auto hint = action.shortcut_hint();
        set_action_shortcuts(*m_action, hint.value_or(action.id()));

        // A hint leaves the window shortcut with the action that owns it.
        m_action->setShortcutContext(hint.has_value() ? Qt::WidgetShortcut : Qt::WindowShortcut);
    }

private:
    ActionObserver(Action& action, QAction& qaction, IncludeActionIcon include_action_icon)
        : m_action(&qaction)
        , m_include_action_icon(include_action_icon)
    {
        m_triggered_connection = QObject::connect(m_action, &QAction::triggered, [weak_action = action.make_weak_ptr()](bool checked) {
            if (auto action = weak_action.strong_ref()) {
                if (action->is_checkable())
                    action->set_checked(checked);
                action->activate();

                if (first_is_one_of(action->id(), ActionID::BookmarkItem, ActionID::Reload, ActionID::ReloadBypassingCache)) {
                    if (auto* active_tab = Application::the().active_tab())
                        active_tab->view().setFocus();
                }
            }
        });
        m_destroyed_connection = QObject::connect(&qaction, &QObject::destroyed, [this, weak_action = action.make_weak_ptr()]() {
            if (auto action = weak_action.strong_ref())
                action->remove_observer(*this);
        });
    }

    QPointer<QAction> m_action;
    IncludeActionIcon m_include_action_icon { IncludeActionIcon::Yes };
    QMetaObject::Connection m_triggered_connection;
    QMetaObject::Connection m_destroyed_connection;
};

class MenuObserver final : public Menu::Observer {
public:
    static NonnullOwnPtr<MenuObserver> create(Menu& menu, QMenu& qmenu)
    {
        return adopt_own(*new MenuObserver(menu, qmenu));
    }

    virtual void on_visible_state_changed(Menu& menu) override
    {
        if (m_menu && m_menu->menuAction())
            m_menu->menuAction()->setVisible(menu.visible());
    }

private:
    MenuObserver(Menu& menu, QMenu& qmenu)
        : m_menu(&qmenu)
    {
        QObject::connect(&qmenu, &QObject::destroyed, [this, weak_menu = menu.make_weak_ptr()]() {
            if (auto menu = weak_menu.strong_ref())
                menu->remove_observer(*this);
        });
    }

    QPointer<QMenu> m_menu;
};

template<typename T>
static void add_properties(QObject& object, T& menu_or_action)
{
    for (auto const& [key, value] : menu_or_action.properties())
        object.setProperty(key.to_byte_string().characters(), qstring_from_ak_string(value));
}

static void set_action_shortcuts(QAction& qaction, ActionID id)
{
    qaction.setShortcuts({});

    switch (id) {
    case ActionID::NavigateBack:
        qaction.setShortcuts(QKeySequence::keyBindings(QKeySequence::StandardKey::Back));
        break;
    case ActionID::NavigateForward:
        qaction.setShortcuts(QKeySequence::keyBindings(QKeySequence::StandardKey::Forward));
        break;
    case ActionID::Reload:
        qaction.setShortcuts({ QKeySequence(Qt::CTRL | Qt::Key_R), QKeySequence(Qt::Key_F5) });
        break;
    case ActionID::ReloadBypassingCache:
#if defined(AK_OS_MACOS)
        qaction.setShortcuts({ QKeySequence(Qt::CTRL | Qt::ALT | Qt::Key_R), QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_R) });
#else
        qaction.setShortcuts({ QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_R), QKeySequence(Qt::CTRL | Qt::Key_F5) });
#endif
        break;
    case ActionID::ViewDownloads:
#if defined(AK_OS_MACOS)
        qaction.setShortcut(QKeySequence(Qt::CTRL | Qt::ALT | Qt::Key_L));
#else
        qaction.setShortcut(QKeySequence(Qt::CTRL | Qt::Key_J));
#endif
        break;

    case ActionID::Undo:
        qaction.setShortcut(QKeySequence::StandardKey::Undo);
        break;
    case ActionID::Redo:
        qaction.setShortcuts(QKeySequence::keyBindings(QKeySequence::StandardKey::Redo));
        break;
    case ActionID::CopySelection:
        qaction.setShortcut(QKeySequence::StandardKey::Copy);
        break;
    case ActionID::CutSelection:
        qaction.setShortcut(QKeySequence::StandardKey::Cut);
        break;
    case ActionID::Paste:
        qaction.setShortcut(QKeySequence::StandardKey::Paste);
        break;
    case ActionID::PasteAndMatchStyle:
#if defined(AK_OS_MACOS)
        qaction.setShortcuts({ QKeySequence(Qt::CTRL | Qt::ALT | Qt::SHIFT | Qt::Key_V), QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_V) });
#else
        qaction.setShortcut(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_V));
#endif
        break;
    case ActionID::SelectAll:
        qaction.setShortcut(QKeySequence::StandardKey::SelectAll);
        break;

    case ActionID::ToggleBookmark:
        qaction.setShortcut(QKeySequence(Qt::CTRL | Qt::Key_D));
        break;
    case ActionID::ToggleBookmarksBar:
        qaction.setShortcut(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_B));
        break;
    case ActionID::ToggleVerticalTabsExpanded:
#if defined(AK_OS_MACOS)
        qaction.setShortcut(QKeySequence(Qt::CTRL | Qt::ALT | Qt::Key_S));
#else
        qaction.setShortcut(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_S));
#endif
        break;
    case ActionID::AddBookmarkAllTabs:
        qaction.setShortcut(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_D));
        break;
    case ActionID::ViewHistory:
#if defined(AK_OS_MACOS)
        qaction.setShortcut(QKeySequence(Qt::CTRL | Qt::Key_Y));
#else
        qaction.setShortcut(QKeySequence(Qt::CTRL | Qt::Key_H));
#endif
        break;
    case ActionID::ManageBookmarks:
#if defined(AK_OS_MACOS)
        qaction.setShortcut(QKeySequence(Qt::CTRL | Qt::ALT | Qt::Key_B));
#else
        qaction.setShortcut(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_O));
#endif
        break;
    case ActionID::ClearBrowsingData:
#if defined(AK_OS_MACOS)
        qaction.setShortcut(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_Backspace));
#else
        qaction.setShortcut(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_Delete));
#endif
        break;
    case ActionID::OpenTaskManager:
        qaction.setShortcut(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_M));
        break;
    case ActionID::OpenSettingsPage:
#if defined(AK_OS_MACOS)
        qaction.setShortcut(QKeySequence::StandardKey::Preferences);
#else
        qaction.setShortcut(QKeySequence(Qt::CTRL | Qt::Key_Comma));
#endif
        break;
    case ActionID::ToggleDevTools:
        qaction.setShortcuts({
            QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_I),
            QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_C),
            QKeySequence(Qt::Key_F12),
        });
        break;
    case ActionID::ViewSource:
#if defined(AK_OS_MACOS)
        qaction.setShortcut(QKeySequence(Qt::CTRL | Qt::ALT | Qt::Key_U));
#else
        qaction.setShortcut(QKeySequence(Qt::CTRL | Qt::Key_U));
#endif
        break;

    case ActionID::ZoomIn: {
        auto zoom_in_shortcuts = QKeySequence::keyBindings(QKeySequence::StandardKey::ZoomIn);
        auto secondary_zoom_in_shortcut = QKeySequence(Qt::CTRL | Qt::Key_Equal);

        if (!zoom_in_shortcuts.contains(secondary_zoom_in_shortcut))
            zoom_in_shortcuts.append(move(secondary_zoom_in_shortcut));

        qaction.setShortcuts(zoom_in_shortcuts);
        break;
    }
    case ActionID::ZoomOut:
        qaction.setShortcut(QKeySequence::StandardKey::ZoomOut);
        break;
    case ActionID::ResetZoom:
        qaction.setShortcut(QKeySequence(Qt::CTRL | Qt::Key_0));
        break;

    default:
        break;
    }
}

static Action::Observer& initialize_native_control(Action& action, QAction& qaction, QPalette const& palette, IncludeActionIcon include_action_icon)
{
    static constexpr int const MENU_ICON_SIZE = 16;

    switch (action.id()) {
    case ActionID::NavigateBack:
        if (include_action_icon == IncludeActionIcon::Yes)
            qaction.setIcon(create_chrome_icon(ChromeIcon::Back, palette));
        break;
    case ActionID::NavigateForward:
        if (include_action_icon == IncludeActionIcon::Yes)
            qaction.setIcon(create_chrome_icon(ChromeIcon::Forward, palette));
        break;
    case ActionID::Reload:
        if (include_action_icon == IncludeActionIcon::Yes)
            qaction.setIcon(create_chrome_icon(ChromeIcon::Reload, palette));
        break;
    case ActionID::ViewDownloads:
        if (include_action_icon == IncludeActionIcon::Yes)
            qaction.setIcon(create_chrome_icon(ChromeIcon::Download, palette));
        break;
    case ActionID::ToggleBookmark:
    case ActionID::ToggleBookmarkViaToolbar:
        if (include_action_icon == IncludeActionIcon::Yes)
            qaction.setIcon(create_chrome_icon(action.engaged() ? ChromeIcon::StarFilled : ChromeIcon::Star, palette));
        break;
    case ActionID::TranslatePage:
        if (include_action_icon == IncludeActionIcon::Yes)
            qaction.setIcon(create_translate_icon(palette, action.engaged()));
        break;
    case ActionID::BookmarkItem:
        if (auto icon = action.png_icon(); icon.has_value())
            qaction.setIcon(favicon_from_png(icon->bytes(), MENU_ICON_SIZE));
        else
            qaction.setIcon(create_chrome_icon(ChromeIcon::Globe, palette));
        break;
    default:
        break;
    }

    qaction.setShortcutVisibleInContextMenu(true);

    if (action.is_checkable())
        qaction.setCheckable(true);

    auto observer = ActionObserver::create(action, qaction, include_action_icon);
    auto& observer_reference = *observer;
    action.add_observer(move(observer));
    add_properties(qaction, action);
    return observer_reference;
}


// The bookmarks in the Bookmarks menu: a searchable, scrollable tree instead of a long flat list of menu entries.
class BookmarksPanel final : public QWidget {
public:
    AK_ALLOC_WITH_KMALLOC;

    static constexpr int ID_ROLE = Qt::UserRole + 1;
    static constexpr int TYPE_ROLE = Qt::UserRole + 2;
    static constexpr int TARGET_ROLE = Qt::UserRole + 3;
    static constexpr int PARENT_ROLE = Qt::UserRole + 4;
    static constexpr int ACTION_ROLE = Qt::UserRole + 5;
    static constexpr int SEARCH_ROLE = Qt::UserRole + 6;
    static constexpr int FAVICON_LOADED_ROLE = Qt::UserRole + 7;

    explicit BookmarksPanel(QWidget* parent, Span<Menu::MenuItem> items, BookmarksPanelDragHandler const* on_drag)
        : QWidget(parent)
        , m_on_drag(on_drag && *on_drag ? on_drag : nullptr)
    {
        setObjectName("LadybirdBookmarksPanel");
        auto* layout = new QVBoxLayout(this);
        layout->setContentsMargins(8, 8, 8, 8);
        layout->setSpacing(6);

        m_search = new QLineEdit(this);
        m_search->setPlaceholderText("Lesezeichen durchsuchen…");
        m_search->setClearButtonEnabled(true);
        m_search->addAction(create_chrome_icon(ChromeIcon::Search, palette()), QLineEdit::LeadingPosition);
        m_search->setAccessibleName("Lesezeichen durchsuchen");
        m_search->installEventFilter(this);
        layout->addWidget(m_search);

        m_tree = new QTreeWidget(this);
        m_tree->setHeaderHidden(true);
        m_tree->setRootIsDecorated(false);
        m_tree->setIndentation(14);
        m_tree->setIconSize({ 16, 16 });
        m_tree->setFrameShape(QFrame::NoFrame);
        m_tree->setUniformRowHeights(true);
        m_tree->setMouseTracking(true);
        m_tree->setFocusPolicy(Qt::StrongFocus);
        m_tree->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
        m_tree->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        m_tree->setContextMenuPolicy(Qt::CustomContextMenu);
        m_tree->setSelectionMode(QAbstractItemView::SingleSelection);
        m_tree->viewport()->installEventFilter(this);
        m_tree->installEventFilter(this);
        layout->addWidget(m_tree);

        m_empty = new QLabel("Keine Lesezeichen gefunden", this);
        m_empty->setAlignment(Qt::AlignCenter);
        m_empty->hide();
        layout->addWidget(m_empty);

        m_globe_icon = create_chrome_icon(ChromeIcon::Globe, palette());
        int rows = 0;
        add_items(nullptr, items, {}, rows);
        load_favicons_of(m_tree->invisibleRootItem());

        auto const* screen = QGuiApplication::primaryScreen();
        int max_height = screen ? static_cast<int>(screen->availableGeometry().height() * 0.6) : 480;
        max_height = max(160, min(max_height, 560));
        int tree_height = max(96, min(max_height, rows * ROW_HEIGHT + 8));
        m_tree->setFixedHeight(tree_height);
        setFixedWidth(380);

        QObject::connect(m_search, &QLineEdit::textChanged, this, [this](QString const& text) { filter(text); });
        QObject::connect(m_tree, &QTreeWidget::itemClicked, this, [this](QTreeWidgetItem* item, int) {
            // NB: The release that ends a drag is not a click.
            if (m_drag_started)
                return;
            // NB: Ctrl+click opens the bookmark in a background tab, like a middle click.
            activate(item, QGuiApplication::keyboardModifiers());
        });
        QObject::connect(m_tree, &QTreeWidget::itemExpanded, this, [this](QTreeWidgetItem* item) { load_favicons_of(item); });
        QObject::connect(m_tree, &QTreeWidget::customContextMenuRequested, this, [this](QPoint const& position) {
            show_context_menu(m_tree->itemAt(position), m_tree->viewport()->mapToGlobal(position));
        });

        apply_style();
    }

    void focus_search()
    {
        m_search->setFocus();
        m_search->selectAll();
    }

protected:
    void showEvent(QShowEvent* event) override
    {
        QWidget::showEvent(event);
        QTimer::singleShot(0, this, [this] { focus_search(); });
    }

    void changeEvent(QEvent* event) override
    {
        QWidget::changeEvent(event);
        if (event->type() == QEvent::PaletteChange || event->type() == QEvent::ApplicationPaletteChange)
            apply_style();
    }

    bool eventFilter(QObject* watched, QEvent* event) override
    {
        if (watched == m_search && event->type() == QEvent::KeyPress) {
            auto* key = static_cast<QKeyEvent*>(event);
            if (key->key() == Qt::Key_Down) {
                focus_first_visible();
                return true;
            }
            if (key->key() == Qt::Key_Return || key->key() == Qt::Key_Enter) {
                if (auto* item = first_visible_leaf()) {
                    activate(item, key->modifiers());
                    return true;
                }
            }
        } else if (watched == m_tree && event->type() == QEvent::KeyPress) {
            auto* key = static_cast<QKeyEvent*>(event);
            if (key->key() == Qt::Key_Return || key->key() == Qt::Key_Enter) {
                if (auto* item = m_tree->currentItem()) {
                    activate(item, key->modifiers());
                    return true;
                }
            }
            if (key->key() == Qt::Key_Up && m_tree->currentItem() == first_visible_top()) {
                m_search->setFocus();
                return true;
            }
            if (key->key() == Qt::Key_Left || key->key() == Qt::Key_Right) {
                auto* item = m_tree->currentItem();
                if (item && item->childCount() > 0) {
                    item->setExpanded(key->key() == Qt::Key_Right);
                    return true;
                }
            }
        } else if (watched == m_tree->viewport() && event->type() == QEvent::MouseButtonPress) {
            auto* mouse = static_cast<QMouseEvent*>(event);
            m_drag_started = false;
            m_pressed_item = nullptr;
            if (m_on_drag && mouse->button() == Qt::LeftButton && !mouse->modifiers().testFlag(Qt::ControlModifier)) {
                if (auto* item = m_tree->itemAt(mouse->pos()); item && is_draggable(*item)) {
                    m_pressed_item = item;
                    m_press_position = mouse->globalPosition().toPoint();
                }
            }
        } else if (watched == m_tree->viewport() && event->type() == QEvent::MouseMove && m_pressed_item) {
            auto* mouse = static_cast<QMouseEvent*>(event);
            if (!mouse->buttons().testFlag(Qt::LeftButton)) {
                m_pressed_item = nullptr;
            } else if ((mouse->globalPosition().toPoint() - m_press_position).manhattanLength() >= QApplication::startDragDistance()) {
                // An entry that is dragged away goes to the bookmarks bar, which follows the pointer from here on.
                auto* item = m_pressed_item;
                m_pressed_item = nullptr;
                m_drag_started = true;
                (*m_on_drag)(item->data(0, ID_ROLE).toString(), item->icon(0), item->text(0), m_press_position);
                return true;
            }
        } else if (watched == m_tree->viewport() && event->type() == QEvent::MouseButtonRelease && m_drag_started) {
            m_drag_started = false;
            return true;
        } else if (watched == m_tree->viewport() && event->type() == QEvent::MouseButtonRelease) {
            m_pressed_item = nullptr;
            auto* mouse = static_cast<QMouseEvent*>(event);
            if (mouse->button() == Qt::MiddleButton) {
                if (auto* item = m_tree->itemAt(mouse->pos())) {
                    open_in_background_tab(item);
                    return true;
                }
            }
        }
        return QWidget::eventFilter(watched, event);
    }

private:
    static constexpr int ROW_HEIGHT = 32;

    static bool is_draggable(QTreeWidgetItem const& item)
    {
        auto type = item.data(0, TYPE_ROLE).toString();
        return !item.data(0, ID_ROLE).toString().isEmpty() && (type == "bookmark" || type == "folder");
    }

    void add_items(QTreeWidgetItem* parent_item, Span<Menu::MenuItem> items, Optional<String> parent_folder_id, int& rows)
    {
        auto make_item = [&]() {
            auto* item = parent_item ? new QTreeWidgetItem(parent_item) : new QTreeWidgetItem(m_tree);
            item->setSizeHint(0, QSize(0, ROW_HEIGHT));
            ++rows;
            return item;
        };
        auto set_ids = [&](QTreeWidgetItem* item, auto const& properties) {
            auto copy = [&](int role, StringView key) {
                if (auto value = properties.get(key); value.has_value())
                    item->setData(0, role, qstring_from_ak_string(*value));
            };
            copy(ID_ROLE, "id"sv);
            copy(TYPE_ROLE, "type"sv);
            copy(TARGET_ROLE, "target_folder_id"sv);
            copy(PARENT_ROLE, "parent_folder_id"sv);
        };

        for (auto& entry : items) {
            entry.visit(
                [&](NonnullRefPtr<Action>& action) {
                    auto* item = make_item();
                    item->setText(0, qstring_from_ak_string(action->text()));
                    bool is_bookmark = action->id() == ActionID::BookmarkItem;
                    if (is_bookmark) {
                        // NB: Only a bookmark has a tooltip (its URL); asking any other action for one is an error.
                        auto url = qstring_from_ak_string(action->tooltip());
                        item->setToolTip(0, url);
                        item->setData(0, SEARCH_ROLE, item->text(0) + QLatin1Char(' ') + url);
                        // NB: A favicon is decoded once its row is shown (see load_favicons_of), so a large collection
                        //     opens without decoding every icon it holds first.
                        item->setIcon(0, m_globe_icon);
                    } else {
                        // "Alle in Tabs öffnen" and the placeholder of an empty folder.
                        item->setData(0, SEARCH_ROLE, QString());
                        auto font = item->font(0);
                        font.setItalic(true);
                        item->setFont(0, font);
                        if (!action->enabled())
                            item->setFlags(item->flags() & ~(Qt::ItemIsEnabled | Qt::ItemIsSelectable));
                    }
                    set_ids(item, action->properties());
                    if (!item->data(0, PARENT_ROLE).isValid() && parent_folder_id.has_value())
                        item->setData(0, PARENT_ROLE, qstring_from_ak_string(*parent_folder_id));
                    item->setData(0, ACTION_ROLE, static_cast<int>(m_actions.size()));
                    m_actions.append(action);
                },
                [&](NonnullRefPtr<Menu> const& submenu) {
                    auto* item = make_item();
                    item->setText(0, qstring_from_ak_string(submenu->title()));
                    item->setIcon(0, create_chrome_icon(ChromeIcon::Folder, palette()));
                    item->setData(0, SEARCH_ROLE, item->text(0));
                    auto font = item->font(0);
                    font.setWeight(QFont::DemiBold);
                    item->setFont(0, font);
                    set_ids(item, submenu->properties());
                    item->setData(0, ACTION_ROLE, -1);
                    Optional<String> folder_id;
                    if (auto id = submenu->properties().get("id"sv); id.has_value())
                        folder_id = *id;
                    add_items(item, const_cast<Menu&>(*submenu).items(), folder_id, rows);
                },
                [&](Separator) {});
        }
    }

    // Decoded favicons, kept while the browser runs, so reopening the panel draws them without decoding them again.
    static QHash<QByteArray, QIcon>& favicon_cache()
    {
        static QHash<QByteArray, QIcon> cache;
        return cache;
    }

    static constexpr qsizetype FAVICON_CACHE_LIMIT = 4096;

    QIcon favicon_for(ReadonlyBytes png)
    {
        auto& cache = favicon_cache();
        auto key = QByteArray::fromRawData(reinterpret_cast<char const*>(png.data()), static_cast<qsizetype>(png.size()));
        if (auto it = cache.constFind(key); it != cache.constEnd())
            return *it;
        if (cache.size() >= FAVICON_CACHE_LIMIT)
            cache.clear();
        auto icon = favicon_from_png(png, 16);
        // NB: The key is copied, as the bytes it was looked up with belong to the menu.
        cache.insert(QByteArray(key.constData(), key.size()), icon);
        return icon;
    }

    void load_favicon(QTreeWidgetItem* item)
    {
        if (item->data(0, FAVICON_LOADED_ROLE).toBool() || item->data(0, TYPE_ROLE).toString() != "bookmark")
            return;
        item->setData(0, FAVICON_LOADED_ROLE, true);
        auto index = item->data(0, ACTION_ROLE).toInt();
        if (index < 0 || static_cast<size_t>(index) >= m_actions.size())
            return;
        if (auto png = m_actions[index]->png_icon(); png.has_value() && !png->is_empty())
            item->setIcon(0, favicon_for(png->bytes()));
    }

    // The rows directly below the item are the ones that become visible when it is shown or expanded.
    void load_favicons_of(QTreeWidgetItem* parent)
    {
        for (int i = 0; i < parent->childCount(); ++i)
            load_favicon(parent->child(i));
    }

    bool item_matches(QTreeWidgetItem* item, QString const& needle) const
    {
        auto haystack = item->data(0, SEARCH_ROLE).toString();
        return !haystack.isEmpty() && haystack.contains(needle, Qt::CaseInsensitive);
    }

    // Returns whether the item or something below it stays visible.
    bool filter_item(QTreeWidgetItem* item, QString const& needle)
    {
        if (needle.isEmpty()) {
            item->setHidden(false);
            for (int i = 0; i < item->childCount(); ++i)
                filter_item(item->child(i), needle);
            return true;
        }

        bool visible = item_matches(item, needle);
        bool is_folder = item->data(0, ACTION_ROLE).toInt() == -1;
        bool title_matches = is_folder && visible;
        bool child_visible = false;
        for (int i = 0; i < item->childCount(); ++i) {
            // A folder whose title matches shows all it holds.
            bool shown = title_matches ? (filter_item(item->child(i), QString()), true) : filter_item(item->child(i), needle);
            child_visible |= shown;
        }
        bool show = visible || child_visible;
        item->setHidden(!show);
        if (show)
            load_favicon(item);
        if (is_folder && show)
            item->setExpanded(true);
        return show;
    }

    void filter(QString const& text)
    {
        auto needle = text.trimmed();
        bool any = false;
        for (int i = 0; i < m_tree->topLevelItemCount(); ++i)
            any |= filter_item(m_tree->topLevelItem(i), needle);
        if (needle.isEmpty()) {
            m_tree->collapseAll();
            any = m_tree->topLevelItemCount() > 0;
        }
        m_empty->setVisible(!any);
        m_tree->setVisible(any);
        if (auto* item = first_visible_leaf())
            m_tree->setCurrentItem(item);
    }

    QTreeWidgetItem* first_visible_top() const
    {
        for (int i = 0; i < m_tree->topLevelItemCount(); ++i) {
            if (!m_tree->topLevelItem(i)->isHidden())
                return m_tree->topLevelItem(i);
        }
        return nullptr;
    }

    QTreeWidgetItem* first_visible_leaf() const
    {
        QTreeWidgetItem* found = nullptr;
        auto walk = [&](auto&& self, QTreeWidgetItem* item) -> void {
            if (found || item->isHidden())
                return;
            if (item->data(0, ACTION_ROLE).toInt() != -1 && item->flags().testFlag(Qt::ItemIsEnabled) && !item->data(0, SEARCH_ROLE).toString().isEmpty()) {
                found = item;
                return;
            }
            for (int i = 0; i < item->childCount(); ++i)
                self(self, item->child(i));
        };
        for (int i = 0; i < m_tree->topLevelItemCount(); ++i)
            walk(walk, m_tree->topLevelItem(i));
        return found;
    }

    void focus_first_visible()
    {
        if (auto* item = m_tree->currentItem(); item && !item->isHidden()) {
            m_tree->setFocus();
            return;
        }
        if (auto* item = first_visible_top()) {
            m_tree->setCurrentItem(item);
            m_tree->setFocus();
        }
    }

    void close_menu()
    {
        if (auto* menu = qobject_cast<QMenu*>(window()))
            menu->close();
        // NB: Close every menu that opened this one, such as the menu bar's.
        // NB: Bounded, so a popup that stays open cannot keep this from returning.
        for (int remaining = 8; remaining > 0; --remaining) {
            auto* popup = QApplication::activePopupWidget();
            if (!popup)
                break;
            popup->close();
        }
    }

    void activate(QTreeWidgetItem* item, Qt::KeyboardModifiers modifiers)
    {
        if (!item || !item->flags().testFlag(Qt::ItemIsEnabled))
            return;

        if (item->data(0, ACTION_ROLE).toInt() == -1) {
            item->setExpanded(!item->isExpanded());
            return;
        }

        if (modifiers.testFlag(Qt::ControlModifier) && item->data(0, SEARCH_ROLE).toString().size() > 0) {
            open_in_background_tab(item);
            return;
        }

        auto index = item->data(0, ACTION_ROLE).toInt();
        if (index < 0 || static_cast<size_t>(index) >= m_actions.size())
            return;

        auto action = m_actions[index];
        close_menu();
        // NB: Activating may rebuild the menu and with it this panel.
        QTimer::singleShot(0, qApp, [action] { action->activate(); });
    }

    void open_in_background_tab(QTreeWidgetItem* item)
    {
        auto id = item->data(0, ID_ROLE).toString();
        if (id.isEmpty() || item->data(0, TYPE_ROLE).toString() != "bookmark")
            return;
        Application::bookmarks().open_in_new_tab(ak_string_from_qstring(id), Web::HTML::ActivateTab::No);
    }

    void show_context_menu(QTreeWidgetItem* item, QPoint const& global_position)
    {
        if (!item)
            return;
        auto type = item->data(0, TYPE_ROLE).toString();
        if (type != "bookmark" && type != "folder")
            return;

        auto optional = [&](int role) -> Optional<String> {
            auto value = item->data(0, role).toString();
            if (value.isEmpty())
                return {};
            return ak_string_from_qstring(value);
        };
        Application::bookmarks().set_context_menu_item(optional(ID_ROLE), optional(TARGET_ROLE), optional(PARENT_ROLE));

        static QPointer<QMenu> shown_menu;
        auto& menu = type == "bookmark" ? Application::bookmarks().bookmark_context_menu() : Application::bookmarks().bookmark_folder_context_menu();
        replace_context_menu(shown_menu, *this, menu).popup(global_position);
    }

    void apply_style()
    {
        auto pal = palette();
        auto text = pal.color(QPalette::WindowText);
        auto hover = text;
        hover.setAlpha(24);
        auto selected = pal.color(QPalette::Highlight);
        selected.setAlpha(60);
        auto field = text;
        field.setAlpha(18);
        auto muted = text;
        muted.setAlpha(150);
        auto rgba = [](QColor const& c) { return QString("rgba(%1,%2,%3,%4)").arg(c.red()).arg(c.green()).arg(c.blue()).arg(c.alpha()); };

        setStyleSheet(QString(
                          "#LadybirdBookmarksPanel QLineEdit { background: %1; border: 1px solid transparent; border-radius: 8px; padding: 6px 8px; }"
                          "#LadybirdBookmarksPanel QLineEdit:focus { border: 1px solid %2; }"
                          "#LadybirdBookmarksPanel QTreeWidget { background: transparent; border: none; outline: 0; }"
                          "#LadybirdBookmarksPanel QTreeWidget::item { padding: 4px 6px; margin: 1px 0; border-radius: 6px; }"
                          "#LadybirdBookmarksPanel QTreeWidget::item:hover { background: %3; }"
                          "#LadybirdBookmarksPanel QTreeWidget::item:selected { background: %4; color: %5; }"
                          "#LadybirdBookmarksPanel QTreeWidget::branch { background: transparent; }"
                          "#LadybirdBookmarksPanel QLabel { color: %6; padding: 18px 0; }"
                          "#LadybirdBookmarksPanel QScrollBar:vertical { background: transparent; width: 10px; margin: 2px; }"
                          "#LadybirdBookmarksPanel QScrollBar::handle:vertical { background: %7; border-radius: 3px; min-height: 28px; }"
                          "#LadybirdBookmarksPanel QScrollBar::handle:vertical:hover { background: %8; }"
                          "#LadybirdBookmarksPanel QScrollBar::add-line:vertical, #LadybirdBookmarksPanel QScrollBar::sub-line:vertical { height: 0; }"
                          "#LadybirdBookmarksPanel QScrollBar::add-page:vertical, #LadybirdBookmarksPanel QScrollBar::sub-page:vertical { background: transparent; }")
                          .arg(rgba(field), rgba(selected.lighter(130)), rgba(hover), rgba(selected), rgba(text), rgba(muted), rgba(hover), rgba(muted)));
    }

    QIcon m_globe_icon;
    QLineEdit* m_search { nullptr };
    QTreeWidget* m_tree { nullptr };
    QLabel* m_empty { nullptr };
    Vector<NonnullRefPtr<Action>> m_actions;
    BookmarksPanelDragHandler const* m_on_drag { nullptr };
    QTreeWidgetItem* m_pressed_item { nullptr };
    QPoint m_press_position;
    bool m_drag_started { false };
};

class BookmarksPanelAction final : public QWidgetAction {
public:
    BookmarksPanelAction(QMenu& menu, Vector<Menu::MenuItem> items, BookmarksPanelDragHandler on_drag = {})
        : QWidgetAction(&menu)
        , m_items(move(items))
        , m_on_drag(move(on_drag))
    {
    }

protected:
    QWidget* createWidget(QWidget* parent) override
    {
        return new BookmarksPanel(parent, m_items, &m_on_drag);
    }

private:
    Vector<Menu::MenuItem> m_items;
    BookmarksPanelDragHandler m_on_drag;
};

static bool is_bookmark_menu_entry(Menu::MenuItem const& item)
{
    return item.visit(
        [](NonnullRefPtr<Action> const& action) { return action->id() == ActionID::BookmarkItem; },
        [](NonnullRefPtr<Menu> const& submenu) { return submenu->properties().contains("id"sv); },
        [](Separator) { return false; });
}

static void add_items_to_menu(QMenu& qmenu, Menu& menu)
{
    bool is_bookmarks_menu = menu.properties().contains("bookmarks_root"sv);
    Vector<Menu::MenuItem> bookmark_entries;

    for (auto& menu_item : menu.items()) {
        if (is_bookmarks_menu && is_bookmark_menu_entry(menu_item)) {
            bookmark_entries.append(menu_item);
            continue;
        }
        menu_item.visit(
            [&](NonnullRefPtr<Action>& action) {
                auto* qaction = create_application_action(qmenu, action, IncludeActionIcon::No);
                qmenu.addAction(qaction);
            },
            [&](NonnullRefPtr<Menu> const& submenu) {
                auto* qsubmenu = create_application_menu(qmenu, submenu);

                if (submenu->render_group_icon())
                    qsubmenu->setIcon(create_chrome_icon(ChromeIcon::Folder, qmenu.palette()));

                qmenu.addMenu(qsubmenu);
            },
            [&](Separator) {
                qmenu.addSeparator();
            });
    }

    if (is_bookmarks_menu) {
        if (bookmark_entries.is_empty()) {
            auto* empty = qmenu.addAction("Noch keine Lesezeichen");
            empty->setEnabled(false);
        } else {
            qmenu.addAction(new BookmarksPanelAction(qmenu, move(bookmark_entries)));
        }
    }

#if defined(AK_OS_MACOS)
    enable_menu_icons(qmenu);
#endif
}

static QAction* create_session_history_traversal_menu_action(QMenu& menu, RemoteView::SessionHistoryTraversalMenuItem const& item)
{
    static constexpr int const MENU_ICON_SIZE = 16;

    auto* action = new QAction(qstring_from_ak_string(item.title), &menu);
    action->setToolTip(qstring_from_ak_string(item.url));
    if (item.favicon_png.has_value())
        action->setIcon(favicon_from_png(item.favicon_png->bytes(), MENU_ICON_SIZE));
    else
        action->setIcon(create_chrome_icon(ChromeIcon::Globe, menu.palette()));
    action->setData(item.step);
    return action;
}

static bool append_session_history_traversal_menu_items(QMenu& menu, WebContentView& view, int direction)
{
    auto items = view.session_history_traversal_menu_items(direction);
    if (items.is_empty())
        return false;

    for (auto const& item : items)
        menu.addAction(create_session_history_traversal_menu_action(menu, item));

#if defined(AK_OS_MACOS)
    enable_menu_icons(menu);
#endif

    return true;
}

void populate_session_history_traversal_menu(QMenu& menu, WebContentView& view, int direction)
{
    menu.clear();
    append_session_history_traversal_menu_items(menu, view, direction);
}

QMenu* create_bookmarks_panel_menu(QWidget& parent, Vector<Menu::MenuItem> items, BookmarksPanelDragHandler on_drag)
{
    auto* menu = new QMenu(&parent);
    menu->setObjectName("LadybirdBookmarksPanelMenu");
    menu->addAction(new BookmarksPanelAction(*menu, move(items), move(on_drag)));
    return menu;
}

QMenu* create_application_menu(QWidget& parent, Menu& menu)
{
    auto* application_menu = new QMenu(qstring_from_ak_string(menu.title()), &parent);
    menu.add_observer(MenuObserver::create(menu, *application_menu));
    add_properties(*application_menu, menu);
    add_items_to_menu(*application_menu, menu);
    return application_menu;
}

QMenu& replace_context_menu(QPointer<QMenu>& shown_menu, QWidget& parent, Menu& menu)
{
    // NB: A menu is kept until another is shown in its place, as Cocoa delivers a native menu's choice through queued
    //     events after the menu closes.
    if (shown_menu)
        shown_menu->deleteLater();
    shown_menu = create_application_menu(parent, menu);
    return *shown_menu;
}

void execute_context_menu_later(QPointer<QMenu>& shown_menu, QWidget& parent, Menu& menu, QPoint const& global_position)
{
    auto& context_menu = replace_context_menu(shown_menu, parent, menu);

    // NB: Showing a menu runs a nested event loop, which may destroy whatever asked for the menu. So it runs with
    //     nothing of the caller's on the stack.
    QTimer::singleShot(0, &context_menu, [&context_menu, global_position] {
        execute_context_menu(context_menu, global_position);
    });
}

void repopulate_application_menu(QMenu& menu, Menu& source)
{
    // NB: A submenu's action belongs to the submenu, so clearing the menu only removes it.
    for (auto* action : menu.actions()) {
        if (auto* submenu = action->menu())
            submenu->deleteLater();
    }
    menu.clear();
    add_items_to_menu(menu, source);
}

static void insert_dynamic_history_action(QMenu& menu, QAction* before, QAction& action)
{
    action.setProperty(DYNAMIC_HISTORY_MENU_ITEM_PROPERTY, true);
    menu.insertAction(before, &action);
}

static QAction* create_dynamic_history_separator(QMenu& menu)
{
    auto* separator = new QAction(&menu);
    separator->setSeparator(true);
    return separator;
}

static QAction* create_history_navigation_action(QMenu& menu, WebContentView& view, Action& source_action, QKeySequence::StandardKey shortcut)
{
    auto* action = new QAction(qstring_from_ak_string(source_action.text()), &menu);
    action->setEnabled(source_action.enabled());
    action->setShortcuts(QKeySequence::keyBindings(shortcut));
    QObject::connect(action, &QAction::triggered, &view, [&source_action] {
        source_action.activate();
    });
    return action;
}

static QAction* create_recent_history_menu_action(QMenu& menu, WebContentView& view, WebView::HistoryEntry const& entry)
{
    static constexpr int const MENU_ICON_SIZE = 16;

    auto title = entry.title.has_value() && !entry.title->is_empty() ? *entry.title : entry.url;
    auto* action = new QAction(qstring_from_ak_string(title), &menu);
    action->setToolTip(qstring_from_ak_string(entry.url));
    if (entry.favicon_png.has_value())
        action->setIcon(favicon_from_png(entry.favicon_png->bytes(), MENU_ICON_SIZE));
    else
        action->setIcon(create_chrome_icon(ChromeIcon::Globe, menu.palette()));

    auto url = URL::Parser::basic_parse(entry.url);
    if (url.has_value()) {
        QObject::connect(action, &QAction::triggered, &view, [&view, url = url.release_value()] {
            view.load_from_user_input(url);
        });
    } else {
        action->setEnabled(false);
    }

    return action;
}

// The tabs and windows closed most recently in the window's session, each to be opened again where it was.
QMenu* create_recently_closed_menu(QMenu& menu, SessionStore& session, BrowserWindow* window)
{
    static constexpr int const MENU_ICON_SIZE = 16;

    auto* submenu = new QMenu("&Zuletzt geschlossen", &menu);
    auto units = session.recently_closed_units(RECENTLY_CLOSED_MENU_ITEM_LIMIT);
    if (units.is_empty()) {
        auto* nothing = submenu->addAction("Keine geschlossenen Tabs");
        nothing->setEnabled(false);
        submenu->menuAction()->setEnabled(false);
        return submenu;
    }

    QPointer<BrowserWindow> target_window = window;
    for (auto const& unit : units) {
        auto entry = window ? window->history_entry_for_url(unit.active_url) : Optional<WebView::HistoryEntry> {};

        QString title;
        if (unit.was_window)
            title = unit.tab_count == 1 ? QStringLiteral("Fenster mit 1 Tab") : qformatted("Fenster mit {} Tabs", unit.tab_count);
        else if (entry.has_value() && entry->title.has_value() && !entry->title->is_empty())
            title = qstring_from_ak_string(*entry->title);
        else
            title = qstring_from_ak_string(unit.active_url.serialize());

        // NB: An ampersand in a page's title would otherwise mark the next letter as the item's shortcut.
        title.replace(QLatin1Char('&'), QStringLiteral("&&"));

        auto* action = submenu->addAction(title);
        action->setToolTip(qstring_from_ak_string(unit.active_url.serialize()));
        if (entry.has_value() && entry->favicon_png.has_value())
            action->setIcon(favicon_from_png(entry->favicon_png->bytes(), MENU_ICON_SIZE));
        else
            action->setIcon(create_chrome_icon(unit.was_window ? ChromeIcon::AllTabs : ChromeIcon::Globe, menu.palette()));

        QObject::connect(action, &QAction::triggered, qApp, [target_window, id = unit.id] {
            Application::the().reopen_recently_closed_tab(target_window.data(), id);
        });
    }

    return submenu;
}

void update_history_menu(QMenu& menu, WebContentView* view)
{
    for (auto* action : menu.actions()) {
        if (action->property(DYNAMIC_HISTORY_MENU_ITEM_PROPERTY).toBool()) {
            menu.removeAction(action);
            // NB: The action of a submenu belongs to the submenu, which takes it along when it goes.
            if (auto* submenu = action->menu())
                submenu->deleteLater();
            else
                action->deleteLater();
        }
    }

    if (!view)
        return;

    auto* insertion_point = menu.actions().isEmpty() ? nullptr : menu.actions().first();
    insert_dynamic_history_action(menu, insertion_point, *create_history_navigation_action(menu, *view, view->navigate_back_action(), QKeySequence::StandardKey::Back));
    insert_dynamic_history_action(menu, insertion_point, *create_history_navigation_action(menu, *view, view->navigate_forward_action(), QKeySequence::StandardKey::Forward));
    insert_dynamic_history_action(menu, insertion_point, *create_dynamic_history_separator(menu));

    auto entries = view->recent_history_entries(RECENT_HISTORY_MENU_ITEM_LIMIT);
    for (auto const& entry : entries) {
        auto* action = create_recent_history_menu_action(menu, *view, entry);
        insert_dynamic_history_action(menu, insertion_point, *action);
    }

    auto* window = Application::the().active_window_if_any();
    auto& session = window ? window->session() : Application::session_store(WebView::IsPrivate::No);
    insert_dynamic_history_action(menu, insertion_point, *create_recently_closed_menu(menu, session, window)->menuAction());
    insert_dynamic_history_action(menu, insertion_point, *create_dynamic_history_separator(menu));

#if defined(AK_OS_MACOS)
    enable_menu_icons(menu);
#endif
}

QAction* create_application_action(QWidget& parent, Action& action, IncludeActionIcon include_action_icon)
{
    auto* qaction = new QAction(&parent);
    initialize_native_control(action, *qaction, parent.palette(), include_action_icon);
    return qaction;
}

// The menu's zoom row: its label like an item's, and the page's zoom level between buttons to zoom out and in.
MenuZoomRow::MenuZoomRow(QMenu& menu, QAction& zoom_out, QAction& reset_zoom, QAction& zoom_in, QAction& zoom_level)
    : QWidgetAction(&menu)
{
    auto* row = new QWidget(&menu);
    row->setObjectName("LadybirdMenuZoomRow");
    auto* layout = new QHBoxLayout(row);
    layout->setContentsMargins(10, 3, 10, 3);
    layout->setSpacing(2);
    layout->addWidget(new QLabel("Zoom", row), 1);

    auto add_button = [&](char const* object_name, QString const& tooltip, QAction& action) {
        auto* button = new QPushButton(row);
        button->setObjectName(object_name);
        button->setToolTip(tooltip);
        button->setAccessibleName(tooltip);
        button->setFocusPolicy(Qt::NoFocus);
        QObject::connect(button, &QPushButton::clicked, &action, &QAction::trigger);
        layout->addWidget(button);
        return button;
    };
    m_zoom_out = add_button("LadybirdMenuZoomButton", "Verkleinern", zoom_out);
    auto* level = add_button("LadybirdMenuZoomLevel", "Zoom zurücksetzen", reset_zoom);
    // NB: The level is drawn in figures of one width, so it doesn't shift as it changes.
    auto level_font = level->font();
    level_font.setFeature(QFont::Tag("tnum"), 1);
    level->setFont(level_font);
    m_zoom_in = add_button("LadybirdMenuZoomButton", "Vergrößern", zoom_in);

    auto update_level = [&zoom_level, level] {
        // The address bar hides its zoom action at the default level and keeps its last text.
        level->setText(zoom_level.isVisible() && !zoom_level.text().isEmpty() ? zoom_level.text() : QStringLiteral("100%"));
    };
    QObject::connect(&zoom_level, &QAction::changed, level, update_level);
    update_level();

    setDefaultWidget(row);
    update_style();
}

void MenuZoomRow::update_style()
{
    defaultWidget()->setStyleSheet(ChromeStyle::menu_zoom_row_style_sheet());
    m_zoom_out->setIcon(create_chrome_icon(ChromeIcon::ZoomOut, Theme::panel().body));
    m_zoom_in->setIcon(create_chrome_icon(ChromeIcon::NewTab, Theme::panel().body));
}

ActionBinding::ActionBinding(QWidget& parent, IncludeActionIcon include_action_icon)
    : m_action(new QAction(&parent))
    , m_include_action_icon(include_action_icon)
{
}

void ActionBinding::bind(Action& action)
{
    if (m_bound_action.ptr() == &action)
        return;
    if (auto bound_action = m_bound_action.strong_ref())
        bound_action->remove_observer(*m_observer);

    m_bound_action = action;
    auto const& palette = static_cast<QWidget*>(m_action->parent())->palette();
    m_observer = &initialize_native_control(action, *m_action, palette, m_include_action_icon);
}

#if !defined(AK_OS_MACOS)
void execute_context_menu(QMenu& menu, QPoint const& global_position)
{
    menu.exec(global_position);
}
#endif

}
