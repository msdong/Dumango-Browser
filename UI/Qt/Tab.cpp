/*
 * Copyright (c) 2022, Andreas Kling <andreas@ladybird.org>
 * Copyright (c) 2022, Matthew Costa <ucosty@gmail.com>
 * Copyright (c) 2024, Jamie Mansfield <jmansfield@cadixdev.org>
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/AllOf.h>
#include <AK/kmalloc.h>
#include <LibCore/EventLoop.h>
#include <LibCore/Promise.h>
#include <LibURL/Parser.h>
#include <LibURL/URL.h>
#include <LibWakeLock/DisplaySleepInhibitor.h>
#include <LibWebCommon/HTML/SelectedFile.h>
#include <LibWebView/Application.h>
#include <LibWebView/BankingSites.h>
#include <LibWebView/MicrophoneAuthorizer.h>
#include <LibWebView/PageTranslation.h>
#include <LibWebView/URL.h>
#include <LibWebView/Utilities.h>
#include <LibWebView/WebContentClient.h>
#include <UI/Qt/Application.h>
#include <UI/Qt/ApplicationActions.h>
#include <UI/Qt/BookmarkPopover.h>
#include <UI/Qt/BrowserWindow.h>
#include <UI/Qt/ChromeStyle.h>
#include <UI/Qt/HangWatchdog.h>
#include <UI/Qt/HubConnection.h>
#include <UI/Qt/Icon.h>
#include <UI/Qt/JavaScriptDialog.h>
#include <UI/Qt/LadybirdButton.h>
#if defined(AK_OS_MACOS)
#    include <UI/Qt/MacWindow.h>
#endif
#include <UI/Qt/Menu.h>
#include <UI/Qt/ModernDialog.h>
#include <UI/Qt/Motion.h>
#include <UI/Qt/PermissionPromptPopover.h>
#include <UI/Qt/PrintPreviewDialog.h>
#include <UI/Qt/QRCodePopover.h>
#include <UI/Qt/Popover.h>
#include <UI/Qt/SiteSettingsPopover.h>
#include <UI/Qt/StringUtils.h>
#include <UI/Qt/SuggestionProvider.h>
#include <UI/Qt/SystemAppearance.h>
#include <UI/Qt/NotificationBar.h>
#include <UI/Qt/SavePasswordPopover.h>
#include <UI/Qt/Theme.h>
#include <UI/Qt/WebAppLauncher.h>
#include <UI/Qt/UserVerification.h>

#include <QDesktopServices>
#include <QAction>
#include <QApplication>
#include <QCalendarWidget>
#include <QClipboard>
#include <QColorDialog>
#include <QComboBox>
#include <QCursor>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDynamicPropertyChangeEvent>
#include <QFileDialog>
#include <QFont>
#include <QFontMetrics>
#include <QGraphicsOpacityEffect>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QImage>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QLocale>
#include <QMenu>
#include <QCoreApplication>
#include <QMessageBox>
#include <QProcess>
#include <memory>
#include <QMimeData>
#include <QMimeDatabase>
#include <QPainter>
#include <QPainterPath>
#include <QPixmap>
#include <QPropertyAnimation>
#include <QPushButton>
#include <QResizeEvent>
#include <QTimeEdit>
#include <QTimer>
#include <QToolButton>
#include <QTreeWidget>
#include <QUrl>
#include <QVBoxLayout>

namespace Ladybird {

// The system's settings for the location service: on Windows its privacy page, on Linux the location page of GNOME's
// or KDE's settings, whichever is installed.
static void open_system_location_settings()
{
#if defined(AK_OS_WINDOWS)
    QDesktopServices::openUrl(QUrl(QStringLiteral("ms-settings:privacy-location")));
#elif defined(AK_OS_LINUX)
    // NB: Since GNOME 46 location is a page of the "privacy" panel ("gnome-control-center privacy location"); only
    //     older versions list a panel "location" of its own, and a name that is not listed opens nothing.
    QProcess list_panels;
    list_panels.start(QStringLiteral("gnome-control-center"), { QStringLiteral("--list") });
    if (list_panels.waitForFinished(3000) && list_panels.exitStatus() == QProcess::NormalExit && list_panels.exitCode() == 0) {
        auto panels = QString::fromUtf8(list_panels.readAllStandardOutput()).split(QLatin1Char('\n'), Qt::SkipEmptyParts);
        auto has_location_panel = false;
        for (auto const& line : panels)
            has_location_panel |= line.trimmed() == QStringLiteral("location");
        auto arguments = has_location_panel ? QStringList { QStringLiteral("location") } : QStringList { QStringLiteral("privacy"), QStringLiteral("location") };
        if (QProcess::startDetached(QStringLiteral("gnome-control-center"), arguments))
            return;
    }
    (void)QProcess::startDetached(QStringLiteral("systemsettings"), { QStringLiteral("kcm_location") });
#endif
}

namespace {

struct RefCountedOnce : RefCounted<RefCountedOnce> {
    bool answered { false };
};

struct RefCountedFunction : RefCounted<RefCountedFunction> {
    explicit RefCountedFunction(Function<void(bool)> function)
        : function(move(function))
    {
    }
    Function<void(bool)> function;
};


// A list of saved sign-ins, addresses or a suggested password below a field of the page. Unlike an ordinary menu, it
// leaves the keyboard with the page, as Chrome's and Firefox's lists do: typing goes on into the field, which closes
// the list; the arrow keys and Enter choose from it, and Escape closes it. A click outside it, scrolling, or the page
// moving away closes it too. On Wayland, a window that does not take the keyboard opens away from the field only as a
// tooltip window.
class FieldSuggestionList final : public QObject {
public:
    AK_ALLOC_WITH_KMALLOC;

    FieldSuggestionList(QMenu& menu, QWidget& view)
        : QObject(&menu)
        , m_menu(menu)
        , m_view(view)
    {
        menu.setWindowFlags(Qt::ToolTip | Qt::FramelessWindowHint);
        menu.setAttribute(Qt::WA_ShowWithoutActivating);
        menu.setFocusPolicy(Qt::NoFocus);
        qApp->installEventFilter(this);
        // NB: Shown as a tool tip rather than as a popup, the menu stays open after an entry was clicked, like a menu
        //     that was torn off, so the list closes itself once the user chose. The choice is answered before the
        //     closing, which answers as a dismissal only after it.
        QObject::connect(&menu, &QMenu::triggered, &menu, [&menu](QAction*) { menu.close(); });
        QObject::connect(qApp, &QGuiApplication::applicationStateChanged, this, [this](Qt::ApplicationState state) {
            if (state != Qt::ApplicationActive)
                m_menu.close();
        });
    }

    virtual ~FieldSuggestionList() override
    {
        qApp->removeEventFilter(this);
    }

private:
    bool is_view_or_inside_it(QObject* object) const
    {
        auto* widget = qobject_cast<QWidget*>(object);
        return widget && (widget == &m_view || m_view.isAncestorOf(widget));
    }

    void select_next(int direction)
    {
        Vector<QAction*> choices;
        for (auto* action : m_menu.actions()) {
            if (action->isEnabled() && !action->isSeparator() && action->isVisible())
                choices.append(action);
        }
        if (choices.is_empty())
            return;
        auto current = choices.find_first_index(m_menu.activeAction());
        size_t next = 0;
        if (current.has_value())
            next = (*current + choices.size() + direction) % choices.size();
        else if (direction < 0)
            next = choices.size() - 1;
        m_menu.setActiveAction(choices[next]);
    }

    static bool is_list_key(int key)
    {
        return first_is_one_of(key, Qt::Key_Up, Qt::Key_Down, Qt::Key_Escape, Qt::Key_Return, Qt::Key_Enter);
    }

    virtual bool eventFilter(QObject* watched, QEvent* event) override
    {
        if (!m_menu.isVisible())
            return false;

        switch (event->type()) {
        case QEvent::ShortcutOverride: {
            // NB: The keys the list takes must reach it as key presses, not as shortcuts of the window.
            auto* key_event = static_cast<QKeyEvent*>(event);
            if (is_view_or_inside_it(watched) && is_list_key(key_event->key()) && key_event->modifiers() == Qt::NoModifier) {
                if ((key_event->key() != Qt::Key_Return && key_event->key() != Qt::Key_Enter) || m_menu.activeAction()) {
                    event->accept();
                    return true;
                }
            }
            return false;
        }
        case QEvent::KeyPress: {
            if (!is_view_or_inside_it(watched))
                return false;
            auto* key_event = static_cast<QKeyEvent*>(event);
            auto key = key_event->key();
            if (key_event->modifiers() == Qt::NoModifier) {
                switch (key) {
                case Qt::Key_Down:
                    select_next(1);
                    return true;
                case Qt::Key_Up:
                    select_next(-1);
                    return true;
                case Qt::Key_Escape:
                    m_menu.close();
                    return true;
                case Qt::Key_Return:
                case Qt::Key_Enter:
                    if (auto* action = m_menu.activeAction()) {
                        QPointer<QAction> chosen = action;
                        m_menu.close();
                        if (chosen)
                            chosen->trigger();
                        return true;
                    }
                    m_menu.close();
                    return false;
                default:
                    break;
                }
            }
            // NB: Typing goes on into the field; a key that changes its text, scrolls the page or moves the caret away
            //     closes the list, as it would no longer hang from the field.
            if (!key_event->text().isEmpty() || first_is_one_of(key, Qt::Key_Backspace, Qt::Key_Delete, Qt::Key_Tab, Qt::Key_Backtab, Qt::Key_PageUp, Qt::Key_PageDown, Qt::Key_Home, Qt::Key_End))
                m_menu.close();
            return false;
        }
        case QEvent::MouseButtonPress:
        case QEvent::MouseButtonDblClick: {
            auto* mouse_event = static_cast<QMouseEvent*>(event);
            if (!m_menu.geometry().contains(mouse_event->globalPosition().toPoint()))
                m_menu.close();
            return false;
        }
        case QEvent::Wheel:
            if (is_view_or_inside_it(watched))
                m_menu.close();
            return false;
        case QEvent::Hide:
        case QEvent::Move:
        case QEvent::Resize:
            if (watched == &m_view || watched == m_view.window())
                m_menu.close();
            return false;
        case QEvent::WindowDeactivate:
            if (watched == m_view.window())
                m_menu.close();
            return false;
        default:
            return false;
        }
    }

    QMenu& m_menu;
    QWidget& m_view;
};

}

// The target of a hovered link floats above the bottom corner of the page as a small rounded card, like the preview of a
// tab: the site's own domain stands out, and the rest of the address is muted.
static constexpr int HOVER_TEXT_CORNER_RADIUS = 8;
static constexpr int HOVER_TEXT_VERTICAL_PADDING = 5;
static constexpr int HOVER_TEXT_HORIZONTAL_PADDING = 10;
static constexpr int HOVER_TEXT_MARGIN = 5;
// The card waits a moment, so that moving the pointer across a page does not flash it at every link it passes.
static constexpr int HOVER_TEXT_DELAY_MS = 150;

// The calendar's month buttons get chevrons in the palette's text color, since the style's own arrows stay dark in dark
// mode.
enum class ChevronDirection {
    Left,
    Right,
};

static QIcon calendar_month_chevron_icon(QWidget const& widget, ChevronDirection direction)
{
    bool const points_left = direction == ChevronDirection::Left;
    static constexpr int size = 16;
    auto device_pixel_ratio = widget.devicePixelRatioF();
    QPixmap pixmap(QSize(size, size) * device_pixel_ratio);
    pixmap.setDevicePixelRatio(device_pixel_ratio);
    pixmap.fill(Qt::transparent);

    QPainterPath chevron;
    chevron.moveTo(points_left ? 10 : 6, 4);
    chevron.lineTo(points_left ? 6 : 10, 8);
    chevron.lineTo(points_left ? 10 : 6, 12);

    QPainter painter(&pixmap);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(QPen(widget.palette().color(QPalette::WindowText), 1.75, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    painter.drawPath(chevron);
    return QIcon(pixmap);
}

static constexpr int PRIVATE_SESSION_POPOVER_WIDTH = 320;

// The page's zoom, with buttons to change it and a way back to the default.
class ZoomPopover final : public Popover {
public:
    AK_ALLOC_WITH_KMALLOC;

    ZoomPopover(QWidget* parent, QAction& zoom_level)
        : Popover(parent)
    {
        setAccessibleName("Seitenzoom");
        card().setObjectName("LadybirdZoomPopover");
        card().setFixedWidth(148);

        auto* layout = new QVBoxLayout(&card());
        layout->setContentsMargins(10, 10, 10, 8);
        layout->setSpacing(4);

        auto* controls = new QHBoxLayout;
        controls->setSpacing(6);
        auto make_button = [&](ChromeIcon icon, QString const& name, auto callback) {
            auto* button = new QPushButton(&card());
            button->setObjectName("LadybirdZoomButton");
            button->setIcon(create_chrome_icon(icon, Theme::panel().body));
            button->setIconSize({ 16, 16 });
            button->setFixedSize(26, 24);
            button->setAccessibleName(name);
            button->setToolTip(name);
            QObject::connect(button, &QPushButton::clicked, this, [this, callback] {
                callback(*this);
            });
            return button;
        };
        controls->addWidget(make_button(ChromeIcon::ZoomOut, "Verkleinern", [](ZoomPopover& popover) { if (popover.on_zoom_out) popover.on_zoom_out(); }));

        auto* level = new QLabel(&card());
        level->setObjectName("LadybirdZoomLevel");
        level->setAlignment(Qt::AlignCenter);
        controls->addWidget(level, 1);
        auto update_level = [&zoom_level, level]() {
            level->setText(zoom_level.isVisible() && !zoom_level.text().isEmpty() ? zoom_level.text() : QStringLiteral("100%"));
        };
        QObject::connect(&zoom_level, &QAction::changed, level, update_level);
        update_level();

        controls->addWidget(make_button(ChromeIcon::NewTab, "Vergrößern", [](ZoomPopover& popover) { if (popover.on_zoom_in) popover.on_zoom_in(); }));
        layout->addLayout(controls);

        auto* footer = new QHBoxLayout;
        footer->addStretch(1);
        auto* reset = new QPushButton("Zurücksetzen", &card());
        reset->setObjectName("LadybirdPopoverLink");
        reset->setCursor(Qt::PointingHandCursor);
        QObject::connect(reset, &QPushButton::clicked, this, [this] {
            if (on_reset)
                on_reset();
        });
        footer->addWidget(reset);
        footer->addStretch(1);
        layout->addLayout(footer);
    }

    Function<void()> on_zoom_in;
    Function<void()> on_zoom_out;
    Function<void()> on_reset;
};

Tab::Tab(BrowserWindow* window, Optional<u64> hub_view_id)
    : QWidget(window)
    , WebView::SettingsObserver(Application::settings())
    , m_window(window)
{
    create_tab_shell();
    initialize(hub_view_id);
}

Tab::Tab(BrowserWindow* window, DeferredTab deferred_tab)
    : QWidget(window)
    , WebView::SettingsObserver(Application::settings())
    , m_window(window)
    , m_title(deferred_tab.title)
    , m_favicon(deferred_tab.favicon)
    , m_session_tab_id(deferred_tab.session_tab_id)
    , m_deferred_tab(AK::move(deferred_tab))
{
    create_tab_shell();
}

void Tab::create_tab_shell()
{
    auto* tab_layout = new QBoxLayout(QBoxLayout::Direction::TopToBottom, this);
    tab_layout->setSpacing(0);
    tab_layout->setContentsMargins(0, 0, 0, 0);

    create_tab_context_menu();
}

void Tab::initialize(Optional<u64> hub_view_id)
{
    auto* tab_layout = static_cast<QBoxLayout*>(layout());

    auto view_initial_state = WebContentViewInitialState {
        .is_private = m_window->is_private(),
        .maximum_frames_per_second = m_window->refresh_rate(),
        .display_id = m_window->display_id(),
        .screen_shows_high_dynamic_range = m_window->screen_shows_high_dynamic_range(),
        .owner_view_id = {},
        .is_tab = true,
    };

    m_view = new WebContentView(this, hub_view_id, AK::move(view_initial_state));
    // The window reports its geometry to its tabs as it is moved and resized, so a tab opened later has to be told
    // where the window stands now.
    m_view->set_window_position({ m_window->x(), m_window->y() });
    m_view->set_window_size({ m_window->width(), m_window->height() });

    // The window's toolbar holds the address field while it shows this tab.
    m_location_edit = new LocationEdit(this, Application::settings(), make<SuggestionProvider>(m_window->is_private()));
    m_location_edit->hide();
    m_location_edit->installEventFilter(this);

    m_view->installEventFilter(this);

    m_hover_label = new HyperlinkLabel(this);
    m_hover_label->hide();
    m_hover_label->setAttribute(Qt::WA_TranslucentBackground);

    m_hover_text_delay = new QTimer(this);
    m_hover_text_delay->setSingleShot(true);
    m_hover_text_delay->setInterval(HOVER_TEXT_DELAY_MS);
    QObject::connect(m_hover_text_delay, &QTimer::timeout, this, &Tab::show_hover_text);

    tab_layout->addWidget(m_view);

    // NB: A page can block many requests in a burst while it loads, so the open popover catches up with them at most
    //     ten times a second rather than for each one.
    m_content_blocking_update_timer = new QTimer(this);
    m_content_blocking_update_timer->setSingleShot(true);
    m_content_blocking_update_timer->setInterval(100);
    QObject::connect(m_content_blocking_update_timer, &QTimer::timeout, this, [this] {
        // NB: A page that is not from a website has no content blocking settings to show.
        if (m_site_settings_popover && m_site_settings_popover->isVisible() && m_site_settings_popover_origin.has_value())
            m_site_settings_popover->set_content_blocking(view().content_blocking_snapshot());
    });
    view().on_content_blocking_change = [this](WebView::ContentBlockingSnapshot const& snapshot) {
        m_location_edit->set_blocked_request_count(snapshot.blocked_request_count);
        if (m_site_settings_popover && m_site_settings_popover->isVisible() && !m_content_blocking_update_timer->isActive())
            m_content_blocking_update_timer->start();
    };
    m_location_edit->set_blocked_request_count(view().content_blocking_snapshot().blocked_request_count);
    view().on_element_hiding_rules_changed = [this](Vector<String> const& rules, bool hidden) {
        show_element_hiding_bar(rules, hidden);
        if (m_site_settings_popover && m_site_settings_popover->isVisible() && m_site_settings_popover_origin.has_value())
            m_site_settings_popover->set_content_blocking(view().content_blocking_snapshot());
    };

    // The star bookmarks the page, then shows the bookmark to name it or file it, rather than toggling it.
    auto* bookmark_action = create_application_action(*m_location_edit, view().toggle_bookmark_action());
    QObject::disconnect(bookmark_action, &QAction::triggered, nullptr, nullptr);
    QObject::connect(bookmark_action, &QAction::triggered, this, [this] { show_bookmark_popover(); });
    m_location_edit->set_trailing_action(bookmark_action);

    auto* zoom_level = create_application_action(*m_location_edit, view().reset_zoom_action(), IncludeActionIcon::No);
    m_location_edit->set_zoom_action(zoom_level);

    // The translate button shows the page's translation menu, rather than translating the page at once.
    m_translate_action = create_application_action(*m_location_edit, view().translate_action());
    m_location_edit->set_translate_action(m_translate_action);

    view().on_performance_stats = [this](WebView::TabPerformanceStats const& stats) {
        m_performance_stats = stats;
        emit performance_stats_changed();
    };
    view().on_memory_usage = [this](Optional<u64> bytes, Optional<u64> released_in_background_bytes) {
        m_memory_usage = bytes;
        m_memory_released_in_background = released_in_background_bytes;
        emit memory_usage_changed();
    };
    view().on_compositor_layers_change = [this](Compositing::CompositorLayersDescription const& layers) {
        m_compositor_layers = layers;
    };

    recreate_location_edit_icons();
    update_chrome_style();

    m_location_edit->on_site_settings_requested = [this] {
        show_site_settings_popover();
    };
    m_location_edit->on_zoom_requested = [this, zoom_level] {
        show_zoom_popover(*zoom_level);
    };
    m_location_edit->on_translate_requested = [this] {
        show_translation_menu();
    };
    m_location_edit->on_screenshot_requested = [this] {
        show_screenshot_menu();
    };
    m_location_edit->on_qr_code_requested = [this] {
        show_qr_code_popover();
    };
    view().on_request_qr_code = [this] {
        show_qr_code_popover();
    };

    view().on_request_print = [this] {
        show_print_preview();
    };
    view().on_print_page_rendered = [this](u32 page_index, u32 page_count, Gfx::ShareableBitmap const& page, i32 content_top, i32 content_height) {
        auto const* bitmap = page.bitmap();
        if (!m_print_preview || !bitmap)
            return;
        auto image = QImage(bitmap->scanline_u8(0), bitmap->width(), bitmap->height(), bitmap->pitch(), QImage::Format_ARGB32_Premultiplied);
        m_print_preview->add_page(image, content_top, content_height, static_cast<int>(page_index), static_cast<int>(page_count));
    };
    view().on_print_rendering_finished = [this](bool success) {
        if (m_print_preview)
            m_print_preview->finish(success);
    };

    QObject::connect(m_view, &WebContentView::crash_overlay_changed, this, [this] {
        update_tab_icon();
    });

    // NB: A tab that was discarded keeps its view until the event loop deletes it, and messages from the view that were
    //     on their way still arrive, but the tab is no longer one of the window's tabs.
    view().on_activate_tab = [this] {
        if (auto index = tab_index(); index >= 0)
            m_window->activate_tab(index);
    };

    view().on_discard = [this](Optional<u64> freed_memory_bytes) {
        m_window->discard_tab(*this, freed_memory_bytes);
    };
    view().set_pinned(m_is_pinned);
    view().set_current_tab_of_window(m_window->current_tab() == this);

    view().on_close = [this] {
        auto index = tab_index();
        if (index < 0)
            return;
        if (m_tab_to_activate_on_close) {
            if (auto index_to_activate = m_window->tab_index(m_tab_to_activate_on_close); index_to_activate >= 0)
                m_window->activate_tab(index_to_activate);
        }
        if (!m_window_is_closing)
            m_window->definitely_close_tab(index);
    };

    view().on_request_web_compat_report_review = [this](WebCompatReportCapture capture) {
        auto& tab = m_window->new_tab_from_url(URL::about_blank(), Web::HTML::ActivateTab::Yes, BrowserWindow::TabLocation::after_tab(*this));
        tab.view().on_close_web_compat_report_tab = [&tab] {
            tab.m_tab_to_activate_on_close = nullptr;
            tab.view().on_close();
        };
        tab.view().review_web_compat_report(AK::move(capture));
        tab.enter_report_review(this, tr("Seite funktioniert nicht"));
    };

    // A review takes its screenshot on the page it reports, in the tab it was opened from, and comes back once done.
    view().on_request_web_compat_report_screenshot = [this](Function<void(QImage)> on_selected) {
        auto* reported_tab = m_tab_to_activate_on_close.data();
        if (!reported_tab)
            return;
        m_window->activate_tab(m_window->tab_index(reported_tab));
        reported_tab->view().select_web_compat_report_screenshot(AK::move(on_selected), [this, review_tab = QPointer { this }] {
            if (review_tab)
                m_window->activate_tab(m_window->tab_index(this));
        });
    };

    QObject::connect(m_view, &WebContentView::image_overlay_unavailable, this, &Tab::update_hover_label);

    view().on_link_hover = [this](auto const& url) {
        m_hover_text = qstring_from_ak_string(url.to_byte_string());
        update_hover_label();
    };

    view().on_link_unhover = [this]() {
        hide_hover_label();
    };

    // NB: The notice stands where the address of a link does, for a few seconds, as it is about the link just clicked.
    view().on_navigation_refused = [this](URL::URL const& url) {
        auto address = url.scheme() == "data"sv ? QStringLiteral("eine data:-Adresse") : qstring_from_ak_string(url.serialize(URL::ExcludeFragment::Yes).to_byte_string());
        if (address.size() > 60)
            address = address.left(57) + QStringLiteral("…");
        auto notice = QStringLiteral("Webseiten dürfen %1 nicht öffnen.").arg(address);
        show_notice(notice);
    };

    view().on_loading_state_change = [this](bool is_loading) {
        set_loading(is_loading);
    };
    view().on_load_start = [this] {
        // A new load brings the changed settings with it.
        hide_reload_for_settings_bar();
        // NB: The list of saved sign-ins or addresses hangs from a field of the page that is going away.
        if (m_field_suggestions)
            m_field_suggestions->close();
        m_window->on_tab_load_start(*this);
    };
    view().on_load_from_user_input = [this] {
        m_window->on_tab_navigated_by_user(*this);
    };
    set_loading(view().is_loading());

    view().on_load_finish = [this](auto const&) {
        m_suppress_javascript_dialogs_until_navigation = false;
    };

    view().on_top_level_navigation_commit = [this] {
        m_is_waiting_for_response = false;
        m_suppress_javascript_dialogs_until_navigation = false;
        m_javascript_dialogs_shown_by_document = 0;
        m_javascript_dialogs_blocked_for_document = false;
    };

    view().on_browser_history_traversal_complete = [this] {
        m_suppress_javascript_dialogs_until_navigation = false;
        m_javascript_dialogs_shown_by_document = 0;
        m_javascript_dialogs_blocked_for_document = false;
    };

    view().on_url_change = [this](auto const& url) {
        m_location_edit->set_url(url);
        update_banking_site_bar(url);
        update_web_store_bar(url);
        // NB: An offer to save a password belongs to its site, and ends once the tab leaves it.
        if (m_pending_password_offer.has_value()) {
            auto offered_host = QUrl(qstring_from_ak_string(m_pending_password_offer->request.site)).host(QUrl::FullyEncoded);
            auto host = url.host().has_value() ? qstring_from_ak_string(MUST(String::from_utf8(url.serialized_host()))) : QString {};
            if (offered_host != host) {
                if (m_save_password_popover)
                    m_save_password_popover->close();
                resolve_password_offer({});
            }
        }
    };

    m_location_edit->on_navigation = [this](auto input, auto fallback_url, auto destination_kind) {
        location_edit_return_pressed(AK::move(input), AK::move(fallback_url), destination_kind);
    };
    QObject::connect(m_location_edit, &LocationEdit::focus_return_requested, this, [this] {
        view().setFocus();
    });

    view().on_title_change = [this](auto const& title) {
        auto new_title = qstring_from_utf16_string(title);
        if (!m_is_loading && !m_title.isEmpty() && new_title != m_title && m_window->current_tab() != this)
            m_needs_attention = true;
        m_title = AK::move(new_title);
        update_tab_title();
    };

    view().on_favicon_change = [this](auto const& bitmap) {
        if (!bitmap.has_value()) {
            m_favicon = {};
            update_tab_icon();
            return;
        }

        auto qimage = QImage(bitmap->scanline_u8(0), bitmap->width(), bitmap->height(), QImage::Format_ARGB32);
        if (qimage.isNull())
            return;
        auto qpixmap = QPixmap::fromImage(qimage);
        if (qpixmap.isNull())
            return;

        m_favicon = favicon_with_rounded_corners(qpixmap);
        update_tab_icon();
    };

    // A dialog from a page says which site it comes from: its host as the address bar has it (in Punycode, so that
    // look-alike letters cannot pass for another site), with the port where the site names one. A dialog of an embedded
    // page of another origin names that page's site, as in Chrome, so that it cannot pass for one of the tab's site.
    auto javascript_dialog_title = [this] {
        auto host_of = [](URL::Origin const& origin) {
            auto host = qstring_from_ak_string(origin.host().serialize());
            if (auto port = origin.port(); port.has_value())
                return qformatted("{}:{}", host, *port);
            return host;
        };
        if (auto const& embedded_origin = view().javascript_dialog_embedded_origin; embedded_origin.has_value()) {
            if (embedded_origin->is_opaque())
                return QStringLiteral("Eine eingebettete Seite");
            return qformatted("Eingebettete Seite von {}", host_of(*embedded_origin));
        }
        auto const& url = view().url();
        auto origin = url.origin();
        if (!origin.is_opaque())
            return host_of(origin);
        if (url.scheme() == "file"sv)
            return QStringLiteral("Lokale Datei");
        return qformatted("Eine {}:-Seite", qstring_from_ak_string(url.scheme()));
    };
    // NB: The tab's icon belongs to the tab's site, so a dialog of an embedded page of another origin shows none of it.
    auto javascript_dialog_icon = [this] {
        if (view().javascript_dialog_embedded_origin.has_value())
            return create_chrome_icon(ChromeIcon::Globe, Theme::chrome(*this).muted);
        return tab_icon();
    };

    auto offer_to_block_further_dialogs = [this] {
        return m_javascript_dialogs_shown_by_document++ > 0 ? JavaScriptDialog::OfferToBlockFurtherDialogs::Yes : JavaScriptDialog::OfferToBlockFurtherDialogs::No;
    };

    view().on_request_alert = [this, javascript_dialog_title, javascript_dialog_icon, offer_to_block_further_dialogs](auto const& message) {
        if (m_suppress_javascript_dialogs_until_navigation || m_javascript_dialogs_blocked_for_document) {
            view().alert_closed();
            return;
        }
        hide_hover_label();
        javascript_dialog().set_title_icon(javascript_dialog_icon());
        javascript_dialog().show_alert(javascript_dialog_title(), qstring_from_utf16_string(message), offer_to_block_further_dialogs());
    };

    view().on_request_before_unload = [this, javascript_dialog_title](auto const&, auto on_complete) {
        hide_hover_label();
        m_before_unload_completion = AK::move(on_complete);
        m_window->raise_for_close_prompt(*this);
        view().javascript_dialog_embedded_origin = {};
        javascript_dialog().set_title_icon(tab_icon());
        javascript_dialog().show_before_unload(javascript_dialog_title());
    };

    view().on_request_confirm = [this, javascript_dialog_title, javascript_dialog_icon, offer_to_block_further_dialogs](auto const& message) {
        if (m_suppress_javascript_dialogs_until_navigation || m_javascript_dialogs_blocked_for_document) {
            view().confirm_closed(false);
            return;
        }
        hide_hover_label();
        javascript_dialog().set_title_icon(javascript_dialog_icon());
        javascript_dialog().show_confirm(javascript_dialog_title(), qstring_from_utf16_string(message), offer_to_block_further_dialogs());
    };

    view().on_request_prompt = [this, javascript_dialog_title, javascript_dialog_icon, offer_to_block_further_dialogs](auto const& message, auto const& default_) {
        if (m_suppress_javascript_dialogs_until_navigation || m_javascript_dialogs_blocked_for_document) {
            view().prompt_closed({});
            return;
        }
        hide_hover_label();
        javascript_dialog().set_title_icon(javascript_dialog_icon());
        javascript_dialog().show_prompt(javascript_dialog_title(), qstring_from_utf16_string(message), qstring_from_utf16_string(default_), offer_to_block_further_dialogs());
    };

    view().on_request_set_prompt_text = [this](auto const& message) {
        if (m_javascript_dialog)
            m_javascript_dialog->set_prompt_text(qstring_from_utf16_string(message));
    };


    view().on_before_browser_initiated_navigation = [this] {
        m_suppress_javascript_dialogs_until_navigation = true;
        if (m_javascript_dialog)
            m_javascript_dialog->dismiss();
    };

    view().on_web_content_crashed = [this](auto) {
        m_suppress_javascript_dialogs_until_navigation = false;
        if (m_javascript_dialog)
            m_javascript_dialog->reset();

        // Close pickers owned by the crashed renderer with their completion signals disconnected; they
        // must not reply to its replacement.
        if (m_color_picker_dialog) {
            auto* dialog = m_color_picker_dialog.data();
            m_color_picker_dialog = nullptr;
            QObject::disconnect(dialog, nullptr, this, nullptr);
            dialog->close();
            dialog->deleteLater();
        }
        if (m_date_picker_dialog) {
            auto* dialog = m_date_picker_dialog.data();
            m_date_picker_dialog = nullptr;
            QObject::disconnect(dialog, nullptr, this, nullptr);
            dialog->close();
            dialog->deleteLater();
        }
        if (m_file_picker_dialog) {
            auto* dialog = m_file_picker_dialog.data();
            m_file_picker_dialog = nullptr;
            QObject::disconnect(dialog, nullptr, this, nullptr);
            dialog->close();
        }
        if (m_external_url_confirmation_dialog)
            m_external_url_confirmation_dialog->close();
        m_permission_prompts.ignore_all();
    };

    view().on_request_external_url_confirmation = [this](auto const& url, auto const& initiator_origin, String const& handler_name, auto on_complete) {
        if ((m_javascript_dialog && m_javascript_dialog->is_open()) || m_color_picker_dialog || m_external_url_confirmation_dialog) {
            on_complete(false);
            return;
        }

        hide_hover_label();

        auto initiator = initiator_origin.is_opaque() ? "Diese Seite"_string : initiator_origin.serialize();
        auto application_name = handler_name.is_empty() ? "einer anderen Anwendung"sv : handler_name.bytes_as_string_view();
        auto title = handler_name.is_empty() ? "Externe Anwendung öffnen?"_string : MUST(String::formatted("{} öffnen?", application_name));
        auto message = MUST(String::formatted("{} möchte einen {}-Link mit {} öffnen.", initiator, url.scheme(), application_name));
        auto details = MUST(String::formatted("URL: '{}'", url));
        auto open_button_text = handler_name.is_empty() ? "Öffnen"_string : MUST(String::formatted("{} öffnen", application_name));

        auto* dialog = new QMessageBox(&view());
        m_external_url_confirmation_dialog = dialog;
        dialog->setAttribute(Qt::WA_DeleteOnClose);
        dialog->setIcon(QMessageBox::Icon::Question);
        dialog->setWindowTitle(qstring_from_ak_string(title));
        dialog->setTextFormat(Qt::PlainText);
        dialog->setText(qstring_from_ak_string(message));
        dialog->setDetailedText(qstring_from_ak_string(details));
        auto* open_button = dialog->addButton(qstring_from_ak_string(open_button_text), QMessageBox::ButtonRole::AcceptRole);
        dialog->addButton(QMessageBox::StandardButton::Cancel);
        dialog->setDefaultButton(QMessageBox::StandardButton::Cancel);

        QObject::connect(dialog, &QDialog::finished, this, [this, dialog = QPointer<QMessageBox> { dialog }, open_button, on_complete = AK::move(on_complete)](auto) mutable {
            auto accepted = dialog && dialog->clickedButton() == open_button;
            if (m_external_url_confirmation_dialog == dialog)
                m_external_url_confirmation_dialog = nullptr;
            on_complete(accepted);
        });

        dialog->open();
    };

    view().on_request_extension_permission = [this](String const& extension_name, Vector<String> const& access, auto on_complete) {
        if (m_extension_permission_dialog) {
            on_complete(false);
            return;
        }
        auto* dialog = new ModernDialog(this, ModernDialog::Symbol::Lock,
            QStringLiteral("Zusätzliche Berechtigung erlauben?"),
            QStringLiteral("Die Erweiterung „%1“ möchte zusätzlich:").arg(qstring_from_ak_string(extension_name).toHtmlEscaped()));
        m_extension_permission_dialog = dialog;
        dialog->setAttribute(Qt::WA_DeleteOnClose);
        for (auto const& item : access)
            dialog->add_detail(QStringLiteral("• %1").arg(qstring_from_ak_string(item).toHtmlEscaped()));
        dialog->add_detail(QStringLiteral("Zurücknehmen kannst du das jederzeit unter Einstellungen › Erweiterungen."));
        auto* deny = dialog->add_button(QStringLiteral("Ablehnen"), ModernDialog::ButtonRole::Secondary);
        auto* allow = dialog->add_button(QStringLiteral("Erlauben"), ModernDialog::ButtonRole::Primary);
        deny->setDefault(true);
        QObject::connect(allow, &QPushButton::clicked, dialog, &QDialog::accept);
        QObject::connect(deny, &QPushButton::clicked, dialog, &QDialog::reject);
        QObject::connect(dialog, &QDialog::finished, this, [this, dialog, on_complete = AK::move(on_complete)](int result) mutable {
            if (m_extension_permission_dialog == dialog)
                m_extension_permission_dialog = nullptr;
            on_complete(result == QDialog::Accepted);
        });
        dialog->open();
    };

    m_permission_prompts.create_popover = [this](WebView::PermissionPromptRequest const& request) {
        auto* popover = new PermissionPromptPopover(this, request);
        popover->update_chrome_style(palette());
        auto position = [this, popover] {
            move_popover_below(*popover, site_settings_anchor(), PopoverAlignment::Leading);
        };
        popover->adjustSize();
        position();
        popover->on_shown = [this, position = AK::move(position), request] {
            position();
            view().did_show_permission_prompt(request);
        };
        popover->on_open_settings = [name = request.name] {
            if (name == Web::Permissions::PermissionName::Geolocation) {
                open_system_location_settings();
                return;
            }
            if (auto* authorizer = Application::the().microphone_authorizer())
                authorizer->open_system_settings();
        };
        return popover;
    };

    view().on_request_permission = [this](WebView::PermissionPromptRequest const& request, WebView::PermissionPromptCallback on_outcome) {
        // A tab opened in the background, or in a window that was never active, has had nothing hold its prompts yet.
        update_permission_prompts();
        m_permission_prompts.enqueue(request, AK::move(on_outcome));
    };

    view().on_request_passkey_prompt = [this](WebView::PasskeyPromptRequest const& request, WebView::PasskeyPromptCallback on_choice) {
        show_passkey_prompt(request, AK::move(on_choice));
    };

    view().on_request_password_prompt = [this](WebView::PasswordPromptRequest const& request, WebView::PasswordPromptCallback on_answer) {
        show_password_prompt(request, AK::move(on_answer));
    };

    // The site aborted its passkey request: the prompt closes as if the user cancelled it.
    view().on_dismiss_passkey_prompt = [this] {
        if (m_passkey_dialog)
            m_passkey_dialog->reject();
    };

    view().on_dismiss_security_key_prompt = [this] {
        if (m_security_key_dialog) {
            m_security_key_dialog->setProperty("dismissedByBrowser", true);
            m_security_key_dialog->close();
        }
    };

    view().on_cancel_permission_prompt = [this](WebView::PermissionPromptRequest const& request) {
        m_permission_prompts.cancel(request);
    };

    view().on_state_change = [this](Hub::ViewState const& previous_state) {
        if (previous_state.page_mute_state != view().page_mute_state())
            emit audio_state_changed(tab_index());
        m_location_edit->set_reader_view_state(view().reader_view_available(), view().is_showing_reader_view());
        m_location_edit->set_blocked_pop_ups(view().blocked_pop_ups());
        m_location_edit->set_can_install_web_app(view().can_install_web_app());
    };
    m_location_edit->set_reader_view_state(view().reader_view_available(), view().is_showing_reader_view());
    m_location_edit->set_blocked_pop_ups(view().blocked_pop_ups());
    m_location_edit->set_can_install_web_app(view().can_install_web_app());
    m_location_edit->on_install_web_app_requested = [this] {
        view().install_web_app();
    };
    // NB: An installed app opens at once in its own window, and starts from the system's application menu later.
    view().on_web_app_install_finished = [this](Optional<String> error, String id, String name, ByteString icon_path) {
        if (error.has_value()) {
            show_notice(qstring_from_ak_string(*error));
            return;
        }
        auto launcher = create_web_app_launcher(id, name, icon_path);
        Application::the().open_web_app(id);
        show_notice(launcher.is_error()
                ? QStringLiteral("„%1“ ist als App installiert.").arg(qstring_from_ak_string(name))
                : QStringLiteral("„%1“ ist als App installiert und steht im Anwendungsmenü.").arg(qstring_from_ak_string(name)));
    };
    m_location_edit->on_blocked_pop_ups_requested = [this] {
        show_blocked_pop_ups_menu();
    };
    m_location_edit->on_password_offer_requested = [this] {
        open_password_offer();
    };
    m_location_edit->on_reader_view_requested = [this] {
        view().toggle_reader_view();
    };

    // Ctrl+Alt+R opens the reader view, as in Firefox, or leaves it.
    auto* reader_view_shortcut = new QAction(this);
    reader_view_shortcut->setShortcut(QKeySequence(Qt::CTRL | Qt::ALT | Qt::Key_R));
    reader_view_shortcut->setShortcutContext(Qt::WidgetWithChildrenShortcut);
    QObject::connect(reader_view_shortcut, &QAction::triggered, this, [this] {
        if (view().reader_view_available() || view().is_showing_reader_view())
            view().toggle_reader_view();
    });
    addAction(reader_view_shortcut);

    view().on_tab_indicator_change = [this](WebView::TabIndicator indicator, bool visible) {
        switch (indicator) {
        case WebView::TabIndicator::PlayingAudio:
            emit audio_state_changed(tab_index());
            break;
        case WebView::TabIndicator::UsingLocation:
            m_location_edit->set_location_in_use(visible);
            break;
        case WebView::TabIndicator::UsingMicrophone:
            m_location_edit->set_microphone_in_use(visible);
            emit microphone_in_use_changed();
            break;
        case WebView::TabIndicator::UsingCamera:
            m_location_edit->set_camera_in_use(visible);
            emit microphone_in_use_changed();
            break;
        case WebView::TabIndicator::SharingScreen:
            m_location_edit->set_screen_shared(visible);
            emit microphone_in_use_changed();
            break;
        }
    };

    view().on_request_accept_dialog = [this]() {
        if (m_javascript_dialog)
            m_javascript_dialog->accept();
    };

    view().on_request_dismiss_dialog = [this]() {
        if (m_javascript_dialog)
            m_javascript_dialog->dismiss();
    };

    view().on_request_color_picker = [this](Color current_color) {
        m_color_picker_dialog = new QColorDialog(QColor(current_color.red(), current_color.green(), current_color.blue()), &view());

        auto& dialog = *m_color_picker_dialog;
        dialog.setWindowTitle("Dumango Browser");
        dialog.setOption(QColorDialog::ShowAlphaChannel, false);
        QObject::connect(&dialog, &QColorDialog::currentColorChanged, this, [this](QColor const& color) {
            view().color_picker_update(Color(color.red(), color.green(), color.blue()), Web::HTML::ColorPickerUpdateState::Update);
        });

        QObject::connect(m_color_picker_dialog, &QDialog::finished, this, [this](auto result) {
            if (result == QDialog::Accepted) {
                auto& dialog = *m_color_picker_dialog;
                view().color_picker_update(Color(dialog.selectedColor().red(), dialog.selectedColor().green(), dialog.selectedColor().blue()), Web::HTML::ColorPickerUpdateState::Closed);
            } else {
                view().color_picker_update({}, Web::HTML::ColorPickerUpdateState::Closed);
            }

            m_color_picker_dialog = nullptr;
        });

        m_color_picker_dialog->open();
    };

    view().on_request_date_picker = [this](Utf16String const& input_type, Utf16String const& value, Utf16String const& minimum, Utf16String const& maximum) {
        if (m_date_picker_dialog) {
            view().date_picker_closed({});
            return;
        }

        // NB: The values come from the page, so anything that does not parse leaves the picker at its defaults. The
        //     page sanitizes the value the picker sends back.
        auto type = qstring_from_utf16_string(input_type);
        bool const picks_date = type != "time";
        bool const picks_time = type == "time" || type == "datetime-local";

        auto parse_date = [&](QString const& string) -> QDate {
            if (type == "month")
                return QDate::fromString(string + "-01", "yyyy-MM-dd");
            if (type == "week") {
                auto parts = string.split("-W");
                if (parts.size() != 2)
                    return {};
                bool year_ok = false;
                bool week_ok = false;
                auto year = parts[0].toInt(&year_ok);
                auto week = parts[1].toInt(&week_ok);
                if (!year_ok || !week_ok)
                    return {};
                // The first ISO week of a year holds January 4th.
                auto january_fourth = QDate(year, 1, 4);
                return january_fourth.addDays(1 - january_fourth.dayOfWeek() + (week - 1) * 7);
            }
            return QDate::fromString(string.left(10), "yyyy-MM-dd");
        };
        auto current_value = qstring_from_utf16_string(value);
        auto current_time = type == "datetime-local" ? current_value.mid(11) : current_value;
        // NB: A value with seconds or a fraction of a second keeps them, so that confirming the picker does not drop
        //     them. The "z" format reads and writes one to three digits of the fraction.
        bool const picks_seconds = current_time.length() > 5;
        bool const picks_milliseconds = current_time.contains('.');
        auto const time_format = picks_milliseconds ? QStringLiteral("HH:mm:ss.z")
            : picks_seconds                         ? QStringLiteral("HH:mm:ss")
                                                    : QStringLiteral("HH:mm");
        auto* dialog = new QDialog(&view());
        m_date_picker_dialog = dialog;
        dialog->setWindowTitle("Dumango Browser");
        auto* layout = new QVBoxLayout(dialog);

        QCalendarWidget* calendar = nullptr;
        if (picks_date) {
            calendar = new QCalendarWidget(dialog);
            calendar->setGridVisible(false);
            calendar->setVerticalHeaderFormat(type == "week" ? QCalendarWidget::ISOWeekNumbers : QCalendarWidget::NoVerticalHeader);
            calendar->setFirstDayOfWeek(type == "week" ? Qt::Monday : QLocale().firstDayOfWeek());
            // Draw weekends like other days, rather than in Qt's default red.
            calendar->setWeekdayTextFormat(Qt::Saturday, {});
            calendar->setWeekdayTextFormat(Qt::Sunday, {});
            calendar->setStyleSheet(
                "#qt_calendar_navigationbar { background: transparent; }"
                "#qt_calendar_navigationbar QToolButton { background: transparent; border: none; padding: 2px 6px; font-weight: 600; }"
                "#qt_calendar_navigationbar QToolButton::menu-indicator { image: none; width: 0; }"
                "#qt_calendar_navigationbar QToolButton:hover { background: palette(midlight); border-radius: 4px; }"
                "QCalendarWidget QAbstractItemView { selection-background-color: palette(accent); selection-color: palette(highlighted-text); }");
            if (auto* previous_month = calendar->findChild<QToolButton*>("qt_calendar_prevmonth"))
                previous_month->setIcon(calendar_month_chevron_icon(*calendar, ChevronDirection::Left));
            if (auto* next_month = calendar->findChild<QToolButton*>("qt_calendar_nextmonth"))
                next_month->setIcon(calendar_month_chevron_icon(*calendar, ChevronDirection::Right));
            if (auto date = parse_date(current_value); date.isValid())
                calendar->setSelectedDate(date);
            if (auto date = parse_date(qstring_from_utf16_string(minimum)); date.isValid())
                calendar->setMinimumDate(date);
            if (auto date = parse_date(qstring_from_utf16_string(maximum)); date.isValid())
                calendar->setMaximumDate(date);
            layout->addWidget(calendar);
        }

        QTimeEdit* time_edit = nullptr;
        if (picks_time) {
            time_edit = new QTimeEdit(dialog);
            time_edit->setDisplayFormat(picks_milliseconds ? QStringLiteral("HH:mm:ss.zzz") : time_format);
            if (auto time = QTime::fromString(current_time, time_format); time.isValid())
                time_edit->setTime(time);
            layout->addWidget(time_edit);
        }

        auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, dialog);
        QObject::connect(buttons, &QDialogButtonBox::accepted, dialog, &QDialog::accept);
        QObject::connect(buttons, &QDialogButtonBox::rejected, dialog, &QDialog::reject);
        layout->addWidget(buttons);

        QObject::connect(dialog, &QDialog::finished, this, [this, dialog, calendar, time_edit, type, time_format](int result) {
            Optional<Utf16String> picked_value;
            if (result == QDialog::Accepted) {
                QString picked;
                if (calendar) {
                    auto date = calendar->selectedDate();
                    if (type == "month") {
                        picked = date.toString("yyyy-MM");
                    } else if (type == "week") {
                        int week_year = 0;
                        auto week = date.weekNumber(&week_year);
                        picked = QString("%1-W%2").arg(week_year, 4, 10, QChar('0')).arg(week, 2, 10, QChar('0'));
                    } else {
                        picked = date.toString("yyyy-MM-dd");
                    }
                }
                if (time_edit) {
                    if (!picked.isEmpty())
                        picked += "T";
                    picked += time_edit->time().toString(time_format);
                }
                picked_value = utf16_string_from_qstring(picked);
            }
            m_date_picker_dialog = nullptr;
            dialog->deleteLater();
            view().date_picker_closed(AK::move(picked_value));
        });

        dialog->open();
    };

    view().on_request_file_picker = [this](auto const& accepted_file_types, auto allow_multiple_files) {
        QStringList accepted_file_filters;
        QMimeDatabase mime_database;

        for (auto const& filter : accepted_file_types.filters) {
            filter.visit(
                [&](Web::HTML::FileFilter::FileType type) {
                    QString title;
                    QString filter;

                    switch (type) {
                    case Web::HTML::FileFilter::FileType::Audio:
                        title = "Audio files";
                        filter = "audio/";
                        break;
                    case Web::HTML::FileFilter::FileType::Image:
                        title = "Image files";
                        filter = "image/";
                        break;
                    case Web::HTML::FileFilter::FileType::Video:
                        title = "Video files";
                        filter = "video/";
                        break;
                    }

                    QStringList extensions;

                    for (auto const& mime_type : mime_database.allMimeTypes()) {
                        if (mime_type.name().startsWith(filter))
                            extensions.append(mime_type.globPatterns());
                    }

                    accepted_file_filters.append(qformatted("{} ({})", title, extensions.join(" ")));
                },
                [&](Web::HTML::FileFilter::MimeType const& filter) {
                    if (auto mime_type = mime_database.mimeTypeForName(qstring_from_utf16_string(filter.value)); mime_type.isValid())
                        accepted_file_filters.append(mime_type.filterString());
                },
                [&](Web::HTML::FileFilter::Extension const& filter) {
                    accepted_file_filters.append(qformatted("*.{}", qstring_from_utf16_string(filter.value)));
                });
        }

        accepted_file_filters.size() > 1 ? accepted_file_filters.prepend("Alle Dateien (*)") : accepted_file_filters.append("Alle Dateien (*)");
        auto filters = accepted_file_filters.join(";;");

        auto allow_multiple = allow_multiple_files == Web::HTML::AllowMultipleFiles::Yes;
        auto* dialog = new QFileDialog(this, allow_multiple ? "Dateien auswählen" : "Datei auswählen", QDir::homePath(), filters);
        m_file_picker_dialog = dialog;
        dialog->setAttribute(Qt::WA_DeleteOnClose);
        dialog->setFileMode(allow_multiple ? QFileDialog::ExistingFiles : QFileDialog::ExistingFile);

        QObject::connect(dialog, &QDialog::finished, this, [this, dialog = QPointer<QFileDialog> { dialog }](int result) {
            Vector<Web::HTML::SelectedFile> selected_files;

            if (dialog && result == QDialog::Accepted) {
                for (auto const& path : dialog->selectedFiles()) {
                    auto file_path = ak_byte_string_from_qstring(path);

                    if (auto file = WebView::create_selected_file(file_path); file.is_error())
                        warnln("Unable to open file {}: {}", file_path, file.error());
                    else
                        selected_files.append(file.release_value());
                }
            }

            if (m_file_picker_dialog == dialog)
                m_file_picker_dialog = nullptr;
            view().file_picker_closed(std::move(selected_files));
        });

        dialog->open();
    };

    view().on_find_in_page = [this](auto current_match_index, auto const& total_match_count) {
        VERIFY(m_find_in_page);
        m_find_in_page->update_result_label(current_match_index, total_match_count);
    };

    view().on_restore_window = [this]() {
        m_window->showNormal();
    };

    view().on_reposition_window = [this](auto const& position) {
        m_window->move(position.x(), position.y());
    };

    view().on_resize_window = [this](auto const& size) {
        m_window->resize(size.width(), size.height());
    };

    view().on_maximize_window = [this]() {
        m_window->showMaximized();
    };

    view().on_minimize_window = [this]() {
        m_window->showMinimized();
    };

    view().on_fullscreen_window = [this]() {
        // NB: Only the tab on display goes full screen. A request from another tab came after the user moved on. A page
        //     in the banking window never does, so its address and frame always stay in sight.
        if (m_window->current_tab() != this || Application::is_banking_window()) {
            view().deny_fullscreen_window();
            return;
        }
        m_window->fullscreen_mode().enter(this);
    };

    view().on_exit_fullscreen_window = [this]() {
        m_window->fullscreen_mode().exit(FullscreenMode::ExitInitiatedBy::WebContent, this);
    };

    view().on_screen_wake_lock_state_changed = [this](auto wake_lock_state) {
        set_screen_wake_lock_state(wake_lock_state);
    };
}

// Reporting blocks the page on this device at once. Telling a public service about it is up to the user, as only the
// review there can block a page for others.
void Tab::show_report_phishing_dialog()
{
    if (!is_loaded() || !url().scheme().is_one_of("http"sv, "https"sv) || !url().host().has_value())
        return;

    auto page_url = url();
    auto host = qstring_from_ak_string(MUST(String::from_utf8(page_url.serialized_host())));

    auto* dialog = new ModernDialog(this, ModernDialog::Symbol::Phishing, QStringLiteral("Als Phishing melden?"),
        QStringLiteral("Dumango Browser sperrt die Website sofort auf diesem Gerät und warnt beim nächsten Besuch. "
                       "Zurücknehmen kannst du die Meldung unter Datenschutz und Sicherheit."));
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->add_chip(host);

    auto* service_label = new QLabel(QStringLiteral("Zusätzlich öffentlich melden"), dialog);
    service_label->setObjectName("LadybirdDialogSection");
    dialog->content().addSpacing(6);
    dialog->content().addWidget(service_label);
    auto* service = new QComboBox(dialog);
    service->setAccessibleName(QStringLiteral("Öffentlicher Meldedienst"));
    service->addItem(QStringLiteral("Niemandem"));
    service->addItem(QStringLiteral("Phishing.Database (GitHub, Konto nötig)"));
    service->addItem(QStringLiteral("Netcraft"));
    service->addItem(QStringLiteral("Google Safe Browsing"));
    dialog->content().addWidget(service);
    dialog->add_detail(QStringLiteral("Der Dienst öffnet sich in einem neuen Tab, die Adresse liegt dann in der Zwischenablage. "
                                      "Erst die Prüfung dort sperrt die Seite auch für andere."));

    auto* cancel = dialog->add_button(QStringLiteral("Abbrechen"), ModernDialog::ButtonRole::Secondary);
    auto* report = dialog->add_button(QStringLiteral("Melden und sperren"), ModernDialog::ButtonRole::Primary);
    report->setDefault(true);
    QObject::connect(cancel, &QPushButton::clicked, dialog, &QDialog::reject);
    QObject::connect(report, &QPushButton::clicked, dialog, [this, dialog, service, page_url] {
        dialog->accept();
        if (!is_loaded())
            return;
        view().report_phishing();

        auto address = page_url.serialize();
        Optional<String> report_url;
        switch (service->currentIndex()) {
        case 1:
            report_url = "https://github.com/Phishing-Database/Phishing.Database/issues/new/choose"_string;
            break;
        case 2:
            report_url = "https://report.netcraft.com/report"_string;
            break;
        case 3:
            report_url = MUST(String::formatted("https://safebrowsing.google.com/safebrowsing/report_phish/?url={}", URL::percent_encode(address.bytes_as_string_view(), URL::PercentEncodeSet::Component)));
            break;
        default:
            return;
        }
        QGuiApplication::clipboard()->setText(qstring_from_ak_string(address));
        if (auto parsed = URL::Parser::basic_parse(*report_url); parsed.has_value())
            m_window->new_tab_from_url(*parsed, Web::HTML::ActivateTab::Yes, BrowserWindow::TabLocation::after_current_tab());
    });
    dialog->open();
}

void Tab::show_delete_site_data_dialog()
{
    if (!is_loaded() || !url().scheme().is_one_of("http"sv, "https"sv) || !url().host().has_value())
        return;

    // NB: The data goes for the whole site, so the dialog names it rather than the page's host.
    auto site = url().host()->registrable_domain();
    auto site_name = qstring_from_ak_string(site.has_value() ? *site : MUST(String::from_utf8(url().serialized_host())));

    auto* dialog = new QMessageBox(QMessageBox::Warning, "Website-Daten löschen",
        QString("Website-Daten von %1 löschen?").arg(site_name), QMessageBox::NoButton, this);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setInformativeText(QString("Dumango Browser löscht die Cookies und den Website-Speicher (localStorage und sessionStorage) "
                                       "von %1, auch auf den Subdomains. Du wirst dort abgemeldet. Die Seite wird danach neu "
                                       "geladen.")
                                   .arg(site_name));
    auto* delete_button = dialog->addButton("Löschen", QMessageBox::DestructiveRole);
    auto* cancel_button = dialog->addButton("Abbrechen", QMessageBox::RejectRole);
    dialog->setDefaultButton(cancel_button);
    QObject::connect(dialog, &QMessageBox::finished, this, [this, dialog, delete_button] {
        if (dialog->clickedButton() != delete_button || !is_loaded())
            return;
        view().delete_site_data();
        view().reload();
    });
    dialog->open();
}

void Tab::show_delete_cookies_dialog()
{
    auto cookies = view().cookies_of_page();
    auto host = url().serialized_host().to_byte_string();

    if (cookies.is_empty()) {
        // NB: Only cookies that this address receives are looked up. The host can still have cookies for other paths.
        QMessageBox::information(this, "Cookies löschen",
            QString("An diese Adresse von %1 sendet Dumango Browser keine Cookies. Cookies für andere Bereiche der Website "
                    "können trotzdem gespeichert sein; sie lassen sich über „Website-Daten löschen…“ entfernen.")
                .arg(qstring_from_ak_string(host)));
        return;
    }

    auto* dialog = new QDialog(this);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setWindowTitle("Cookies dieser Seite löschen");
    dialog->setModal(true);
    dialog->resize(640, 380);

    auto* layout = new QVBoxLayout(dialog);
    auto* header = new QLabel(QString("Diese %1 Cookies von %2, die an diese Adresse gesendet werden, werden gelöscht:").arg(static_cast<qulonglong>(cookies.size())).arg(qstring_from_ak_string(host)), dialog);
    header->setWordWrap(true);
    layout->addWidget(header);

    auto* tree = new QTreeWidget(dialog);
    tree->setRootIsDecorated(false);
    tree->setUniformRowHeights(true);
    tree->setSelectionMode(QAbstractItemView::NoSelection);
    tree->setHeaderLabels({ "Name", "Domain", "Pfad", "Eigenschaften" });
    for (auto const& cookie : cookies) {
        QStringList properties;
        properties << (cookie.persistent ? "gespeichert" : "Sitzung");
        if (cookie.secure)
            properties << "Sicher";
        if (cookie.http_only)
            properties << "HttpOnly";
        auto* item = new QTreeWidgetItem(tree, { qstring_from_ak_string(cookie.name), qstring_from_ak_string(cookie.domain), qstring_from_ak_string(cookie.path), properties.join(", ") });
        item->setToolTip(0, qstring_from_ak_string(cookie.name));
    }
    tree->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    tree->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    tree->header()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
    tree->header()->setSectionResizeMode(3, QHeaderView::ResizeToContents);
    layout->addWidget(tree, 1);

    auto* buttons = new QDialogButtonBox(dialog);
    auto* delete_button = buttons->addButton("Löschen", QDialogButtonBox::AcceptRole);
    buttons->addButton("Abbrechen", QDialogButtonBox::RejectRole);
    layout->addWidget(buttons);
    QObject::connect(buttons, &QDialogButtonBox::rejected, dialog, &QDialog::reject);

    // The list fades out before the dialog closes, which shows what is going away without making the user wait.
    QObject::connect(delete_button, &QPushButton::clicked, dialog, [this, dialog, tree, header, buttons, cookies = AK::move(cookies)]() mutable {
        buttons->setEnabled(false);
        view().delete_cookies(AK::move(cookies));
        header->setText("Cookies werden gelöscht …");

        auto* effect = new QGraphicsOpacityEffect(tree);
        tree->setGraphicsEffect(effect);
        auto* animation = new QPropertyAnimation(effect, "opacity", dialog);
        animation->setDuration(220);
        animation->setStartValue(1.0);
        animation->setEndValue(0.0);
        animation->setEasingCurve(QEasingCurve::OutCubic);
        QObject::connect(animation, &QPropertyAnimation::finished, dialog, &QDialog::accept);
        animation->start();
    });

    dialog->open();
}

void Tab::create_tab_context_menu()
{
    auto& application = ApplicationActions::the();

    auto* duplicate_tab_action = new QAction("Tab &duplizieren", this);
    QObject::connect(duplicate_tab_action, &QAction::triggered, this, [this]() {
        m_window->duplicate_tab(*this);
    });

    m_pin_tab_action = new QAction("Tab &anheften", this);
    QObject::connect(m_pin_tab_action, &QAction::triggered, this, [this]() {
        if (m_is_pinned)
            m_window->unpin_tab(*this);
        else
            m_window->pin_tab(*this);
    });

    auto* new_tab_action = new QAction(this);
    QObject::connect(new_tab_action, &QAction::triggered, this, [this]() {
        m_window->new_tab_from_url(Application::settings().new_tab_page_url(), Web::HTML::ActivateTab::Yes, BrowserWindow::TabLocation::after_tab(*this));
    });

    auto* mute_tab_action = new QAction("Tab stumm&schalten", this);
    QObject::connect(mute_tab_action, &QAction::triggered, this, [this]() {
        if (is_loaded())
            view().toggle_page_mute_state();
    });

    auto* move_to_new_window_action = new QAction("In neues &Fenster verschieben", this);
    QObject::connect(move_to_new_window_action, &QAction::triggered, this, [this]() {
        m_window->detach_tab_to_new_window(tab_index(), m_window->mapToGlobal(QPoint(m_window->width() / 4, m_window->height() / 4)));
    });

    auto* copy_link_action = new QAction("&Link kopieren", this);
    QObject::connect(copy_link_action, &QAction::triggered, this, [this]() {
        QGuiApplication::clipboard()->setText(qstring_from_ak_string(url().serialize()));
    });

    auto* delete_cookies_action = new QAction("&Cookies dieser Seite löschen…", this);
    QObject::connect(delete_cookies_action, &QAction::triggered, this, [this]() {
        if (!is_loaded() || !url().scheme().is_one_of("http"sv, "https"sv))
            return;
        show_delete_cookies_dialog();
    });

    auto* close_tab_action = new QAction("Tab &schließen", this);
    // NB: The shortcuts belong to the application's actions. The menu only shows them.
    close_tab_action->setShortcut(QKeySequence(QKeySequence::Close));
    close_tab_action->setShortcutContext(Qt::WidgetShortcut);
    close_tab_action->setShortcutVisibleInContextMenu(true);
    QObject::connect(close_tab_action, &QAction::triggered, this, [this]() {
        request_close();
    });

    auto* close_following_tabs_action = new QAction(this);
    QObject::connect(close_following_tabs_action, &QAction::triggered, this, [this]() {
        // Closing the current tab selects a neighbor, which may be a tab about to close too, and selecting a tab that
        // hasn't loaded loads it. So, this tab, which stays open, becomes the current tab first.
        if (auto* current = m_window->current_tab(); current && m_window->tab_index(current) > tab_index() && !current->is_pinned())
            m_window->activate_tab(tab_index());
        for (auto i = m_window->tab_count() - 1; i > tab_index(); i--) {
            if (!m_window->tab_at(i)->is_pinned())
                m_window->request_to_close_tab(i);
        }
    });

    auto* close_other_tabs_action = new QAction("Andere Tabs sch&ließen", this);
    QObject::connect(close_other_tabs_action, &QAction::triggered, this, [this]() {
        // As with closing the following tabs, activate this tab first if the current tab is among those closing.
        if (auto* current = m_window->current_tab(); current && current != this && !current->is_pinned())
            m_window->activate_tab(tab_index());
        for (auto i = m_window->tab_count() - 1; i >= 0; i--) {
            if (i == tab_index() || m_window->tab_at(i)->is_pinned())
                continue;

            m_window->request_to_close_tab(i);
        }
    });

    // NB: Like Brave, a new group is one entry away; the menu below lists the groups the tab can join.
    auto* add_to_new_group_action = new QAction("Zu &neuer Gruppe hinzufügen", this);
    QObject::connect(add_to_new_group_action, &QAction::triggered, this, [this]() {
        m_window->add_tab_to_new_group(*this);
    });
    auto* add_to_group_menu = new QMenu("Zu &Gruppe hinzufügen", this);
    auto* remove_from_group_action = new QAction("Aus Gruppe ent&fernen", this);
    QObject::connect(remove_from_group_action, &QAction::triggered, this, [this]() {
        m_window->remove_tab_from_group(*this);
    });

    m_context_menu = new QMenu("Kontextmenü", this);
    m_context_menu->addAction(new_tab_action);
    m_context_menu->addSeparator();
    m_context_menu->addAction(create_application_action(*this, application.reload_action(), IncludeActionIcon::No));
    m_context_menu->addAction(duplicate_tab_action);
    m_context_menu->addAction(m_pin_tab_action);
    m_context_menu->addAction(mute_tab_action);
    m_context_menu->addSeparator();
    m_context_menu->addAction(add_to_new_group_action);
    m_context_menu->addMenu(add_to_group_menu);
    m_context_menu->addAction(remove_from_group_action);
    m_context_menu->addSeparator();
    m_context_menu->addAction(move_to_new_window_action);
    m_context_menu->addAction(copy_link_action);
    m_context_menu->addAction(delete_cookies_action);
    m_context_menu->addSeparator();
    m_context_menu->addAction(close_tab_action);
    m_context_menu->addAction(close_other_tabs_action);
    m_context_menu->addAction(close_following_tabs_action);
    m_context_menu->addSeparator();
    m_context_menu->addAction(Application::the().reopen_recently_closed_tab_action());

    QObject::connect(m_context_menu, &QMenu::aboutToShow, this, [this, add_to_group_menu, remove_from_group_action]() {
        // NB: A pinned tab that joins a group is unpinned, so the menu is there for it too. Without groups to join, the
        //     entry above is all there is.
        add_to_group_menu->menuAction()->setVisible(any_of(m_window->tab_widget().tab_groups_in_order(), [this](auto id) { return id != m_group_id; }));
        remove_from_group_action->setVisible(m_group_id.has_value());

        add_to_group_menu->clear();

        auto& tabs = m_window->tab_widget();
        auto dark = Theme::is_dark(*this);
        for (auto id : tabs.tab_groups_in_order()) {
            if (id == m_group_id)
                continue;
            auto group = tabs.tab_group(id);
            if (!group.has_value())
                continue;
            QPixmap dot(12 * devicePixelRatioF(), 12 * devicePixelRatioF());
            dot.setDevicePixelRatio(devicePixelRatioF());
            dot.fill(Qt::transparent);
            {
                QPainter painter(&dot);
                painter.setRenderHint(QPainter::Antialiasing);
                painter.setPen(Qt::NoPen);
                painter.setBrush(tab_group_color(group->color, dark));
                painter.drawEllipse(QRectF(1, 1, 10, 10));
            }
            auto title = group->title.isEmpty() ? QString("Gruppe (%1)").arg(tab_group_color_name(group->color)) : group->title;
            auto* action = add_to_group_menu->addAction(QIcon(dot), title);
            QObject::connect(action, &QAction::triggered, this, [this, id]() {
                m_window->add_tab_to_group(*this, id);
            });
        }
    });

    QObject::connect(m_context_menu, &QMenu::aboutToShow, this, [this, new_tab_action, close_following_tabs_action, mute_tab_action, move_to_new_window_action, delete_cookies_action]() {
        auto is_horizontal = m_window->tab_widget().tab_bar()->tab_layout() == TabLayout::Horizontal;
        new_tab_action->setText(is_horizontal ? "Neuer Tab &rechts" : "Neuer Tab &unten");
        close_following_tabs_action->setText(is_horizontal ? "Tabs rechts sch&ließen" : "Tabs unten sch&ließen");

        // A tab that hasn't loaded has no page to mute yet.
        mute_tab_action->setEnabled(is_loaded());
        mute_tab_action->setText(is_loaded() && view().page_mute_state() == Web::HTML::MuteState::Muted ? "Stummschaltung auf&heben" : "Tab stumm&schalten");
        move_to_new_window_action->setEnabled(m_window->tab_count() > 1);

        // Only a page that was loaded over HTTP or HTTPS has cookies.
        delete_cookies_action->setEnabled(is_loaded() && url().scheme().is_one_of("http"sv, "https"sv));
    });
}

// The window's toolbar can hold the address field while the tab goes away with the window.
Tab::~Tab()
{
    // NB: The offer to save a password is answered while the tab still stands.
    delete m_save_password_popover.data();
    resolve_password_offer({});
    if (m_deferred_tab.has_value() && m_deferred_tab->discarded_tab_state_id.has_value())
        WebContentView::forget_state_of_discarded_tab(*m_deferred_tab->discarded_tab_state_id);
    delete m_location_edit;
}

void Tab::park_location_editing()
{
    // A tab that hasn't loaded has no omnibox yet, so it has no editing session to park.
    if (!is_loaded())
        return;
    m_location_edit->park_editing_session();
}

// NB: Most tabs never show a dialog, so a tab builds its dialog only once a page asks for one.
JavaScriptDialog& Tab::javascript_dialog()
{
    if (m_javascript_dialog)
        return *m_javascript_dialog;
    m_javascript_dialog = new JavaScriptDialog(m_view);
    m_javascript_dialog->on_page_dim_change = [this](qreal dim) { m_view->set_page_dim(dim); };
    m_javascript_dialog->on_complete = [this](auto type, bool accepted, auto const& prompt_text) {
        if (m_javascript_dialog->blocks_further_dialogs())
            m_javascript_dialogs_blocked_for_document = true;
        switch (type) {
        case JavaScriptDialog::Type::Alert:
            view().alert_closed();
            break;
        case JavaScriptDialog::Type::BeforeUnload: {
            auto on_complete = AK::move(m_before_unload_completion);
            VERIFY(on_complete);
            on_complete(accepted);
            if (!accepted) {
                if (!m_preserve_close_retry_state_on_dialog_dismissal)
                    m_already_requested_close = false;
                m_suppress_javascript_dialogs_until_navigation = false;
            }
            break;
        }
        case JavaScriptDialog::Type::Confirm:
            view().confirm_closed(accepted);
            break;
        case JavaScriptDialog::Type::Prompt:
            if (accepted)
                view().prompt_closed(utf16_string_from_qstring(prompt_text));
            else
                view().prompt_closed({});
            break;
        }
    };
    return *m_javascript_dialog;
}

void Tab::warm_up_before_loading()
{
    // NB: A tab warms up once: pointing at it again starts nothing more.
    if (is_loaded() || m_window->is_private() == WebView::IsPrivate::Yes || m_has_warmed_up)
        return;
    m_has_warmed_up = true;
    HubConnection::the().async_warm_up_for_url(m_deferred_tab->url);
}

void Tab::ensure_loaded()
{
    if (is_loaded())
        return;

    // Until initialize() has built the view, url() reads the deferred tab's URL, so the deferred tab stays until then.
    auto deferred_url = m_deferred_tab->url;
    auto history = AK::move(m_deferred_tab->history);
    auto discarded_tab_state_id = m_deferred_tab->discarded_tab_state_id;
    auto freed_memory_bytes = m_deferred_tab->freed_memory_bytes;
    HangWatchdog::Activity activity { "einen angehefteten oder wiederhergestellten Tab laden" };
    initialize({});
    m_deferred_tab.clear();

    if (discarded_tab_state_id.has_value()) {
        view().restore_state_of_discarded_tab(*discarded_tab_state_id);
        show_discarded_tab_bar(freed_memory_bytes);
    }

    if (m_session_tab_id.has_value())
        view().set_session_tab_id(*m_session_tab_id);
    emit loaded();

    if (!history.has_value() && m_session_tab_id.has_value())
        history = m_window->session().load_tab_history(*m_session_tab_id);
    if (history.has_value())
        view().restore_session_history_or_load(history.release_value(), deferred_url);
    else
        navigate(deferred_url);
}

URL::URL Tab::url() const
{
    if (!is_loaded())
        return m_deferred_tab->url;
    return view().url();
}

Optional<SessionTabId> Tab::session_tab_id() const
{
    // A loaded tab's view holds the ID it reports its state under.
    if (is_loaded())
        return view().session_tab_id();
    return m_session_tab_id;
}

void Tab::set_session_tab_id(SessionTabId session_tab_id)
{
    m_session_tab_id = session_tab_id;
    if (is_loaded())
        view().set_session_tab_id(session_tab_id);
}

void Tab::clear_session_tab_id()
{
    m_session_tab_id.clear();
    if (is_loaded())
        view().clear_session_tab_id();
}

void Tab::focus_location_editor(FocusRingTransition focus_ring_transition)
{
    if (!is_loaded())
        return;

#if defined(AK_OS_MACOS)
    make_appkit_window_first_responder(*m_location_edit);
#endif
    m_location_edit->setFocus();
    if (focus_ring_transition == FocusRingTransition::Immediate)
        m_location_edit->show_focus_ring_at_once();
    m_location_edit->selectAll();
    m_location_edit->show_autocomplete();
}

void Tab::set_window(BrowserWindow& window)
{
    if (&window == m_window)
        return;

    if (!is_loaded()) {
        m_window = &window;
        return;
    }

    m_window = &window;
    recreate_location_edit_icons();

    // The tab's pages hold the geometry of the window that hosted them until now.
    m_view->set_window_position({ window.x(), window.y() });
    m_view->set_window_size({ window.width(), window.height() });
}

void Tab::set_pinned(bool pinned)
{
    m_is_pinned = pinned;
    m_pin_tab_action->setText(pinned ? "Anheften auf&heben" : "Tab &anheften");
    if (is_loaded())
        view().set_pinned(pinned);
}

void Tab::navigate(URL::URL const& url)
{
    view().load_from_user_input(url);
}

void Tab::load_html(StringView html)
{
    view().load_html(html);
}

void Tab::location_edit_return_pressed(String input, Optional<URL::URL> fallback_url, WebView::OmniboxDestinationKind destination_kind)
{
    if (input.is_empty())
        return;

    // NB: An address the user types of a bank or payment service is offered for the banking window before anything of it
    //     loads here; the check uses the local list and the user's own banks only.
    if (destination_kind == WebView::OmniboxDestinationKind::URL) {
        auto url = WebView::sanitize_url(input);
        if (!url.has_value() && fallback_url.has_value())
            url = fallback_url;
        if (url.has_value() && ask_about_banking_window(*url, [this, input, fallback_url, destination_kind] { location_edit_return_pressed_after_banking_check(input, fallback_url, destination_kind); }))
            return;
    }
    location_edit_return_pressed_after_banking_check(AK::move(input), AK::move(fallback_url), destination_kind);
}

void Tab::location_edit_return_pressed_after_banking_check(String input, Optional<URL::URL> fallback_url, WebView::OmniboxDestinationKind destination_kind)
{
    view().set_next_history_visit_transition(WebView::HistoryVisitTransition::Omnibox);
    if (destination_kind == WebView::OmniboxDestinationKind::Search) {
        m_window->on_tab_navigated_by_user(*this);
        if (fallback_url.has_value())
            view().load(*fallback_url);
        else
            view().load_navigation_error_page(input);
    } else {
        view().load_from_user_input(input, AK::move(fallback_url));
    }

    auto is_external_url = destination_kind == WebView::OmniboxDestinationKind::URL
        && WebView::classify_user_input(input).classification == WebView::UserInputClassification::ExternalURL;
    if (is_external_url)
        m_location_edit->set_url(view().displayed_url());

    view().setFocus();
}

void Tab::open_in_banking_window(URL::URL const& url)
{
    QProcess::startDetached(QCoreApplication::applicationFilePath(), { QStringLiteral("--profile"), qstring_from_ak_string(MUST(String::from_utf8(WebView::BANKING_PROFILE_NAME))), qstring_from_ak_string(url.serialize()) });
    // NB: A click on a bar or dialog of this tab may lead here, so the tab goes only once the click is over. A tab that
    //     shows something else than the bank stays.
    QTimer::singleShot(0, this, [this] {
        auto shows_bank = view().url().scheme().is_one_of("http"sv, "https"sv) && WebView::suggests_banking_window_for(view().url(), Application::settings(), Application::the().banking_settings_path());
        auto is_empty = view().url().scheme() == "about"sv;
        if (!shows_bank && !is_empty)
            return;
        if (m_window->tab_count() > 1)
            m_window->close_tab_without_keeping_it(m_window->tab_index(this));
        else
            view().load(Application::settings().new_tab_page_url());
    });
}

// Asks, before a bank's site loads in a normal window, whether it should open in the banking window. Returns whether the
// question was asked; the navigation then waits for the answer, and goes on here only on "Hier fortfahren".
bool Tab::ask_about_banking_window(URL::URL const& url, Function<void()> continue_here)
{
    if (Application::is_banking_window() || !WebView::suggests_banking_window_for(url, Application::settings(), Application::the().banking_settings_path()))
        return false;
    auto site = qstring_from_ak_string(url.host()->registrable_domain().value_or(MUST(String::from_utf8(url.serialized_host()))));
    if (site == m_banking_window_hint_closed_for)
        return false;

    // NB: A site that only looks like a bank by its name may be a look-alike, so the dialog says so.
    auto known = WebView::is_known_banking_site(url, Application::the().banking_settings_path());
    auto escaped_site = site.toHtmlEscaped();
    auto text = known
        ? QStringLiteral("Wie möchtest du <b>%1</b> öffnen?").arg(escaped_site)
        : QStringLiteral("<b>%1</b> ist keine bekannte Bank, der Name ähnelt aber einer. Das kann eine gefälschte Seite sein: "
                         "Prüfe die Adresse genau, bevor du dort Daten eingibst.")
              .arg(escaped_site);
    auto* dialog = new ModernDialog(this, known ? ModernDialog::Symbol::Bank : ModernDialog::Symbol::Phishing,
        known ? QStringLiteral("Bank- oder Finanzseite erkannt") : QStringLiteral("Unbekannte Seite mit Banknamen"), text);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->show_browser_header();
    // NB: Only a known bank gets the banking window as the suggested way; for a look-alike no answer is the obvious one.
    auto* banking = dialog->add_option(ModernDialog::Symbol::BankingWindow, QStringLiteral("Im Banking-Fenster öffnen"),
        known ? QStringLiteral("Nur HTTPS, keine Erweiterungen, nichts bleibt gespeichert")
              : QStringLiteral("Markiert die Seite als unbekannt, nur HTTPS"),
        known);
    auto* private_window = dialog->add_option(ModernDialog::Symbol::PrivateWindow, QStringLiteral("Im privaten Fenster öffnen"),
        QStringLiteral("Kein Verlauf, Website-Daten gehen beim Schließen"));
    auto* here = dialog->add_option(ModernDialog::Symbol::Continue, QStringLiteral("Hier im Tab fortfahren"),
        QStringLiteral("Mit deinem Profil, Erweiterungen und Cookies"));
    auto* never = dialog->add_link_button(QStringLiteral("Nicht mehr fragen für diese Seite"));
    auto* cancel = dialog->add_button(QStringLiteral("Abbrechen"), ModernDialog::ButtonRole::Secondary);
    auto shared_continue = std::make_shared<Function<void()>>(AK::move(continue_here));
    QObject::connect(banking, &QAbstractButton::clicked, dialog, [this, dialog, url] {
        dialog->accept();
        open_in_banking_window(url);
    });
    QObject::connect(private_window, &QAbstractButton::clicked, dialog, [dialog, url] {
        dialog->accept();
        Application::the().new_window({ url }, {}, BrowserWindow::IsPopupWindow::No, WebView::IsPrivate::Yes);
    });
    QObject::connect(here, &QAbstractButton::clicked, dialog, [this, dialog, site, shared_continue] {
        dialog->accept();
        m_banking_window_hint_closed_for = site;
        (*shared_continue)();
    });
    QObject::connect(never, &QPushButton::clicked, dialog, [dialog, site, shared_continue] {
        dialog->accept();
        Application::settings().dismiss_banking_window_hint(ak_string_from_qstring(site));
        (*shared_continue)();
    });
    QObject::connect(cancel, &QPushButton::clicked, dialog, &QDialog::reject);
    dialog->open();
    (known ? banking : here)->setFocus();
    return true;
}

// The banking window marks every page that is not one of the user's banks, whether the user opened it or the bank went
// there. The user confirms a bank by its exact origin, or takes the page to a normal window.
void Tab::update_banking_site_bar(URL::URL const& url)
{
    update_banking_window_hint_bar(url);

    auto is_web_page = url.scheme().is_one_of("http"sv, "https"sv);
    if (!Application::is_banking_window() || !is_web_page || Application::settings().is_banking_url(url)) {
        if (m_banking_site_bar) {
            layout()->removeWidget(m_banking_site_bar);
            m_banking_site_bar->hide();
            m_banking_site_bar->deleteLater();
            m_banking_site_bar = nullptr;
        }
        return;
    }
    if (m_banking_site_bar && m_banking_site_bar->property("origin").toString() == qstring_from_ak_string(url.origin().serialize()))
        return;
    if (m_banking_site_bar) {
        layout()->removeWidget(m_banking_site_bar);
        m_banking_site_bar->deleteLater();
    }

    auto origin = url.origin().serialize();
    Vector<NotificationBar::Button> buttons;
    // NB: A search engine is never a bank, even when the search was for one.
    if (url.scheme() == "https"sv && !WebView::is_search_engine_page(url, Application::settings().custom_search_engines())) {
        buttons.append({ QStringLiteral("Als Bank speichern"), [this, origin] {
                            Application::settings().add_banking_site(origin);
                            update_banking_site_bar(view().url());
                        } });
    }
    buttons.append({ QStringLiteral("Im normalen Fenster öffnen"), [this] {
                        auto url = view().url();
                        QProcess::startDetached(QCoreApplication::applicationFilePath(), { qstring_from_ak_string(url.serialize()) });
                    } });
    auto message = QStringLiteral("%1 ist keine deiner Banken. Daten nur eingeben, wenn du ihr vertraust.").arg(qstring_from_ak_string(MUST(String::from_utf8(url.serialized_host()))));
    m_banking_site_bar = new NotificationBar(*this, message, AK::move(buttons), {});
    m_banking_site_bar->setProperty("origin", qstring_from_ak_string(origin));
    auto* tab_layout = static_cast<QBoxLayout*>(layout());
    tab_layout->insertWidget(tab_layout->indexOf(m_view), m_banking_site_bar);
}

// A normal window points the user to the banking window on the site of a bank, which the banking window keeps apart from
// everything else the user does on the web.
void Tab::update_banking_window_hint_bar(URL::URL const& url)
{
    auto site = QString {};
    if (url.host().has_value()) {
        if (auto domain = url.host()->registrable_domain(); domain.has_value())
            site = qstring_from_ak_string(*domain);
        else
            site = qstring_from_ak_string(MUST(String::from_utf8(url.serialized_host())));
    }
    if (Application::is_banking_window() || site.isEmpty() || site == m_banking_window_hint_closed_for || !WebView::suggests_banking_window_for(url, Application::settings(), Application::the().banking_settings_path())) {
        remove_banking_window_hint_bar();
        return;
    }
    if (m_banking_window_hint_bar && m_banking_window_hint_bar->property("site").toString() == site)
        return;
    remove_banking_window_hint_bar();

    Vector<NotificationBar::Button> buttons;
    buttons.append({ QStringLiteral("Im Banking-Fenster öffnen"), [this] {
                        open_in_banking_window(view().url());
                    } });
    buttons.append({ QStringLiteral("Nicht mehr für diese Seite fragen"), [this, site] {
                        Application::settings().dismiss_banking_window_hint(ak_string_from_qstring(site));
                        remove_banking_window_hint_bar();
                    } });
    auto message = WebView::is_known_banking_site(url, Application::the().banking_settings_path())
        ? QStringLiteral("%1 ist eine Bankseite. Sicherer im Banking-Fenster.").arg(site)
        : QStringLiteral("%1 ähnelt einer Bank: Mögliche Fälschung, Adresse prüfen.").arg(site);
    m_banking_window_hint_bar = new NotificationBar(*this, message, AK::move(buttons), [this, site] {
        m_banking_window_hint_closed_for = site;
        remove_banking_window_hint_bar();
    });
    m_banking_window_hint_bar->setProperty("site", site);
    auto* tab_layout = static_cast<QBoxLayout*>(layout());
    tab_layout->insertWidget(tab_layout->indexOf(m_view), m_banking_window_hint_bar);
}

void Tab::remove_banking_window_hint_bar()
{
    if (!m_banking_window_hint_bar)
        return;
    layout()->removeWidget(m_banking_window_hint_bar);
    m_banking_window_hint_bar->hide();
    m_banking_window_hint_bar->deleteLater();
    m_banking_window_hint_bar = nullptr;
}

// A page keeps what it was allowed when it loaded, so after the user changed the settings of its site, a bar above it
// offers to load it again, as other browsers do.
void Tab::show_reload_for_settings_bar()
{
    if (m_reload_for_settings_bar)
        return;
    Vector<NotificationBar::Button> buttons;
    buttons.append({ QStringLiteral("Neu laden"), [this] {
                        hide_reload_for_settings_bar();
                        view().reload();
                    } });
    m_reload_for_settings_bar = new NotificationBar(*this, QStringLiteral("Neu laden, damit die Einstellungen gelten."), AK::move(buttons), [this] {
        hide_reload_for_settings_bar();
    });
    auto* tab_layout = static_cast<QBoxLayout*>(layout());
    tab_layout->insertWidget(tab_layout->indexOf(m_view), m_reload_for_settings_bar);
}

// Megabytes as German writes them, such as 142 MB or 1,2 GB.
QString Tab::memory_text(u64 bytes)
{
    QLocale locale(QLocale::German);
    if (bytes >= 1'000'000'000)
        return QStringLiteral("%1 GB").arg(locale.toString(bytes / 1'000'000'000.0, 'f', 1));
    return QStringLiteral("%1 MB").arg(locale.toString(bytes / 1'000'000.0, 'f', bytes >= 100'000'000 ? 0 : 1));
}

// A tab that the memory saver unloaded tells the user once it is back why it loaded again, and how much memory it gave
// the system meanwhile, as other browsers do. The bar goes by itself after a while.
static constexpr int DISCARDED_TAB_BAR_TIMEOUT_MS = 5'000;

void Tab::show_discarded_tab_bar(Optional<u64> freed_memory_bytes)
{
    hide_discarded_tab_bar();
    auto message = freed_memory_bytes.has_value() && *freed_memory_bytes > 0
        ? QStringLiteral("Zum Speichersparen entladen, %1 frei.").arg(memory_text(*freed_memory_bytes))
        : QStringLiteral("Zum Speichersparen entladen.");
    Vector<NotificationBar::Button> buttons;
    buttons.append({ QStringLiteral("Einstellungen"), [this] {
                        hide_discarded_tab_bar();
                        m_window->new_tab_from_url(URL::Parser::basic_parse("about:settings#memory"sv).release_value(), Web::HTML::ActivateTab::Yes, BrowserWindow::TabLocation::after_current_tab());
                    } });
    m_discarded_tab_bar = new NotificationBar(*this, message, AK::move(buttons), [this] {
        hide_discarded_tab_bar();
    });
    auto* tab_layout = static_cast<QBoxLayout*>(layout());
    tab_layout->insertWidget(tab_layout->indexOf(m_view), m_discarded_tab_bar);
    QTimer::singleShot(DISCARDED_TAB_BAR_TIMEOUT_MS, m_discarded_tab_bar, [this] {
        hide_discarded_tab_bar();
    });
}

void Tab::hide_discarded_tab_bar()
{
    if (!m_discarded_tab_bar)
        return;
    layout()->removeWidget(m_discarded_tab_bar);
    m_discarded_tab_bar->hide();
    m_discarded_tab_bar->deleteLater();
    m_discarded_tab_bar = nullptr;
}

// What "Element blockieren" hid, or what the user showed again, can be taken back at once from a bar above the page, as
// other blockers offer it. The bar goes by itself after a while; the site settings keep the way back after that.
static constexpr int ELEMENT_HIDING_BAR_TIMEOUT_MS = 20'000;

void Tab::show_element_hiding_bar(Vector<String> rules, bool hidden)
{
    hide_element_hiding_bar();
    if (rules.is_empty())
        return;

    auto site = MUST(String::from_utf8(view().url().serialized_host()));
    if (site.starts_with_bytes("www."sv))
        site = MUST(site.substring_from_byte_offset(4));
    // NB: The rules that let a page scroll again go along with a hidden layer, but are no element of their own.
    size_t elements = 0;
    for (auto const& rule : rules) {
        if (!WebView::Settings::is_scroll_unlock_rule(rule))
            ++elements;
    }
    elements = max<size_t>(elements, 1);
    QString message;
    if (hidden)
        message = elements == 1 ? qformatted("Element auf {} ausgeblendet.", site) : qformatted("{} Elemente auf {} ausgeblendet.", elements, site);
    else
        message = elements == 1 ? qformatted("Ausgeblendetes Element auf {} wird wieder angezeigt.", site) : qformatted("{} ausgeblendete Elemente auf {} werden wieder angezeigt.", elements, site);

    Vector<NotificationBar::Button> buttons;
    buttons.append({ QStringLiteral("Rückgängig"), [this, rules, hidden] {
                        hide_element_hiding_bar();
                        auto result = hidden
                            ? Application::settings().remove_custom_content_blocker_filters(rules)
                            : Application::settings().add_custom_content_blocker_filters(rules);
                        if (result.is_error())
                            return;
                        if (m_site_settings_popover && m_site_settings_popover->isVisible() && m_site_settings_popover_origin.has_value())
                            m_site_settings_popover->set_content_blocking(view().content_blocking_snapshot());
                    } });
    if (hidden) {
        buttons.append({ QStringLiteral("Verwalten"), [this] {
                            hide_element_hiding_bar();
                            m_window->new_tab_from_url(URL::Parser::basic_parse("about:settings#blocking"sv).release_value(), Web::HTML::ActivateTab::Yes, BrowserWindow::TabLocation::after_current_tab());
                        } });
    }
    m_element_hiding_bar = new NotificationBar(*this, message, AK::move(buttons), [this] {
        hide_element_hiding_bar();
    });
    auto* tab_layout = static_cast<QBoxLayout*>(layout());
    tab_layout->insertWidget(tab_layout->indexOf(m_view), m_element_hiding_bar);
    QTimer::singleShot(ELEMENT_HIDING_BAR_TIMEOUT_MS, m_element_hiding_bar, [this] {
        hide_element_hiding_bar();
    });
}

void Tab::hide_element_hiding_bar()
{
    if (!m_element_hiding_bar)
        return;
    layout()->removeWidget(m_element_hiding_bar);
    m_element_hiding_bar->hide();
    m_element_hiding_bar->deleteLater();
    m_element_hiding_bar = nullptr;
}

void Tab::hide_reload_for_settings_bar()
{
    if (!m_reload_for_settings_bar)
        return;
    layout()->removeWidget(m_reload_for_settings_bar);
    m_reload_for_settings_bar->hide();
    m_reload_for_settings_bar->deleteLater();
    m_reload_for_settings_bar = nullptr;
}

// The browser's own pages, such as a new tab, show the logo in gray and a little faded, so that it does not stand out
// among the tabs of the sites.
static QIcon subdued_icon(QIcon const& icon)
{
    QIcon subdued;
    for (auto size : icon.availableSizes()) {
        auto image = icon.pixmap(size).toImage().convertToFormat(QImage::Format_ARGB32);
        for (int y = 0; y < image.height(); ++y) {
            auto* line = reinterpret_cast<QRgb*>(image.scanLine(y));
            for (int x = 0; x < image.width(); ++x) {
                auto gray = qGray(line[x]);
                line[x] = qRgba(gray, gray, gray, qAlpha(line[x]) * 3 / 4);
            }
        }
        subdued.addPixmap(QPixmap::fromImage(image));
    }
    return subdued;
}

// A tab whose page crashed shows a warning in place of its favicon.
QIcon Tab::tab_icon() const
{
    if (is_loaded() && view().crash_overlay_active())
        return create_chrome_icon(ChromeIcon::Warning, Theme::chrome(*this).warning);
    // NB: A restored tab that has not loaded yet has no view, but knows the address it will load.
    if (!m_favicon.isNull() && url().scheme() == "about"sv)
        return subdued_icon(m_favicon);
    return m_favicon;
}

QString Tab::title() const
{
    auto title = m_fixed_title.value_or(m_title);
    // A blank page is what a new tab shows, so it is called a new tab.
    if (!m_fixed_title.has_value() && is_loaded() && view().url() == URL::about_blank() && (title.isEmpty() || title == QStringLiteral("about:blank")))
        title = "Neuer Tab";
    if (!is_loaded() || !Application::settings().config_variable_as_bool(WebView::ConfigVariableID::ShowWebContentProcessIDInTabTitle))
        return title;

    return QString("%1 [%2]").arg(title).arg(view().web_content_pid());
}

// A tab opened only for a review shows it over a blank page, under the review's own title if it has one, and closing it
// goes back to the tab it was opened from. That lasts until the user takes the tab somewhere else. The tab starts out
// loading about:blank, which is not somewhere else, but any page loaded after that is, about:blank included.
void Tab::enter_report_review(Tab* tab_to_activate_on_close, Optional<QString> title)
{
    VERIFY(!m_report_review_navigation_listener.has_value());
    m_tab_to_activate_on_close = tab_to_activate_on_close;
    m_fixed_title = AK::move(title);
    update_tab_title();

    WebView::ViewImplementation::NavigationListener listener;
    listener.on_load_start = [this](URL::URL const& url) {
        if (m_has_loaded_report_review_page || url != URL::about_blank())
            leave_report_review();
    };
    listener.on_load_finish = [this](URL::URL const&) { m_has_loaded_report_review_page = true; };
    m_report_review_navigation_listener = view().add_navigation_listener(AK::move(listener));
}

void Tab::did_replace_tab(Tab const& old_tab, Tab& new_tab)
{
    if (m_tab_to_activate_on_close == &old_tab)
        m_tab_to_activate_on_close = &new_tab;
}

// A report on its way keeps being sent, as it does when the tab closes.
void Tab::leave_report_review()
{
    if (!m_report_review_navigation_listener.has_value())
        return;

    view().leave_report_review();
    m_tab_to_activate_on_close = nullptr;
    m_fixed_title.clear();
    update_tab_title();

    // The view is still telling its listeners about this navigation, so the listener goes once it is done.
    QTimer::singleShot(0, this, [this, listener = m_report_review_navigation_listener.release_value()] {
        view().remove_navigation_listener(listener);
    });
}

void Tab::update_tab_title()
{
    emit title_changed(tab_index(), title());
}

void Tab::tab_settings_changed()
{
    if (!is_loaded())
        return;

    recreate_location_edit_icons();
}

void Tab::config_variable_changed(WebView::ConfigVariableID variable)
{
    if (!is_loaded())
        return;

    if (variable == WebView::ConfigVariableID::ShowWebContentProcessIDInTabTitle)
        update_tab_title();
}

qreal Tab::loading_ring_opacity() const
{
    if (m_is_loading)
        return 1;
    if (!m_load_finished_clock.isValid())
        return 0;
    auto elapsed = static_cast<qreal>(m_load_finished_clock.elapsed());
    return max(0.0, 1 - (elapsed / Motion::FAST));
}

qreal Tab::loading_favicon_shrink() const
{
    if (!m_is_loading)
        return loading_ring_opacity();
    auto elapsed = static_cast<qreal>(m_load_started_clock.elapsed());
    return Motion::enter_easing().valueForProgress(min(1.0, elapsed / Motion::BASE));
}

void Tab::set_loading(bool is_loading)
{
    if (m_is_loading == is_loading)
        return;

    m_is_loading = is_loading;
    m_is_waiting_for_response = is_loading;
    if (is_loading)
        m_load_started_clock.start();
    else
        m_load_finished_clock.start();
    emit loading_changed();
}

void Tab::update_tab_icon()
{
    auto index = tab_index();
    if (index < 0)
        return;
    emit favicon_changed(index, tab_icon());
}

void Tab::open_file()
{
    auto filename = QFileDialog::getOpenFileUrl(this, "Datei öffnen", QDir::homePath(), "Alle Dateien (*.*)");
    if (filename.isValid()) {
        navigate(ak_url_from_qurl(filename));
    }
}

int Tab::tab_index()
{
    return m_window->tab_index(this);
}

void Tab::set_screen_wake_lock_state(Web::ScreenWakeLockState wake_lock_state)
{
    switch (wake_lock_state) {
    case Web::ScreenWakeLockState::Released:
        m_screen_display_sleep_inhibitor.clear();
        break;
    case Web::ScreenWakeLockState::Acquired:
        if (m_screen_display_sleep_inhibitor.has_value())
            break;
        m_screen_display_sleep_inhibitor = WakeLock::DisplaySleepInhibitor::create(WebView::sleep_inhibition_reason("Video wird abgespielt"sv, url(), view().is_private()));
        break;
    }
}

void Tab::resizeEvent(QResizeEvent* event)
{
    QWidget::resizeEvent(event);
    if (isVisible())
        did_get_real_size();
    if (!is_loaded())
        return;

    if (!m_hover_text.isEmpty())
        update_hover_label();
}

void Tab::hideEvent(QHideEvent* event)
{
    QWidget::hideEvent(event);
    if (!is_loaded())
        return;

    hide_hover_label();
    update_permission_prompts();
}

void Tab::showEvent(QShowEvent* event)
{
    QWidget::showEvent(event);
    update_permission_prompts();
}

// A tab's permission prompt waits, unanswered, while another tab is shown or another window is active. A popup that
// comes up over an inactive window is closed by the next click or activation anywhere else.
void Tab::update_permission_prompts()
{
    if (isVisible() && isActiveWindow())
        m_permission_prompts.resume();
    else
        m_permission_prompts.suspend();
}

void Tab::update_hover_label()
{
    if (m_hover_text.isEmpty())
        return;
    // Once the card shows, it follows the pointer from link to link at once.
    if (!m_hover_text_is_over_page && !m_hover_label->isVisible()) {
        if (!m_hover_text_delay->isActive())
            m_hover_text_delay->start();
        return;
    }
    show_hover_text();
}

void Tab::show_hover_text()
{
    if (m_hover_text.isEmpty())
        return;
    m_hover_text_is_on_right = hover_text_belongs_on_right(m_view->mapFromGlobal(QCursor::pos()));

    // NB: Where the view can stack the text above the page itself, it stays inside the window and costs the page
    //     nothing. A tooltip is a window of its own instead, which can stick out of the browser window.
    auto image = render_hover_text(m_hover_text);
    auto size = image.deviceIndependentSize().toSize();
    QPoint position {
        m_hover_text_is_on_right ? m_view->width() - size.width() - HOVER_TEXT_MARGIN : HOVER_TEXT_MARGIN,
        m_view->height() - size.height() - HOVER_TEXT_MARGIN,
    };
    if (m_view->show_image_over_page(image, position)) {
        m_hover_text_is_over_page = true;
        m_hover_label->hide();
        return;
    }
    if (m_hover_text_is_over_page) {
        m_view->hide_image_over_page();
        m_hover_text_is_over_page = false;
    }

    m_hover_label->setPixmap(QPixmap::fromImage(image));
    m_hover_label->resize(size);
    m_hover_label->move(m_view->mapToGlobal(position));
    m_hover_label->raise();
    m_hover_label->show();
}

// NB: The notice is a window of its own at the bottom of the page, as no pointer movement brings it and the page may draw
//     no new frame to show it in.
void Tab::show_notice(QString const& text)
{
    if (!m_notice_label) {
        m_notice_label = new HyperlinkLabel(this);
        m_notice_label->setAttribute(Qt::WA_TranslucentBackground);
        m_notice_timer = new QTimer(this);
        m_notice_timer->setSingleShot(true);
        m_notice_timer->setInterval(4000);
        QObject::connect(m_notice_timer, &QTimer::timeout, m_notice_label, &QWidget::hide);
    }
    auto image = render_hover_text(text);
    auto size = image.deviceIndependentSize().toSize();
    QPoint position { HOVER_TEXT_MARGIN, m_view->height() - size.height() - HOVER_TEXT_MARGIN };
    m_notice_label->setPixmap(QPixmap::fromImage(image));
    m_notice_label->resize(size);
    m_notice_label->move(m_view->mapToGlobal(position));
    m_notice_label->raise();
    m_notice_label->show();
    m_notice_timer->start();
}

void Tab::hide_hover_label()
{
    m_hover_text = {};
    m_hover_text_delay->stop();
    if (m_hover_text_is_over_page) {
        m_view->hide_image_over_page();
        m_hover_text_is_over_page = false;
    }
    m_hover_label->hide();
}

// NB: This looks only at the pointer and not at the width of the text, so that links with URLs of different lengths
//     all put the text on the same side. The text is at most half as wide as the tab, so it stays clear of the
//     pointer.
bool Tab::hover_text_belongs_on_right(QPoint pointer) const
{
    // NB: Text on the right returns only when the pointer is clearly away, so it can't flip at the edge of the strip.
    auto text_height = QFontMetrics { m_hover_label->font() }.height() + 2 * HOVER_TEXT_VERTICAL_PADDING + HOVER_TEXT_MARGIN;
    auto strip_height = m_hover_text_is_on_right ? 2 * text_height : text_height;
    return pointer.y() >= m_view->height() - strip_height && pointer.x() < m_view->width() / 2;
}

// Paints the hover text the way the hover label's style sheet does. It sits in a bottom corner of the page, and only
// its corner toward the page is rounded.
QImage Tab::render_hover_text(QString const& text) const
{
    // The address as the address bar shows it: without the scheme of a web page, its domain apart from the rest.
    QString leading;
    QString domain;
    QString trailing = text;
    if (auto url = URL::Parser::basic_parse(ak_string_from_qstring(text)); url.has_value() && url->scheme().is_one_of("http"sv, "https"sv)) {
        auto serialized = url->serialize();
        if (auto parts = WebView::break_url_into_parts(serialized); parts.has_value()) {
            auto subdomain = parts->scheme_and_subdomain.substring_view(min(parts->scheme_and_subdomain.length(), url->scheme().length() + "://"sv.length()));
            if (subdomain.starts_with("www."sv, CaseSensitivity::CaseInsensitive))
                subdomain = subdomain.substring_view(4);
            leading = qstring_from_ak_string(MUST(String::from_utf8(subdomain)));
            domain = qstring_from_ak_string(MUST(String::from_utf8(parts->effective_tld_plus_one)));
            trailing = parts->remainder == "/"sv ? QString {} : qstring_from_ak_string(MUST(String::from_utf8(parts->remainder)));
        }
    }

    QFontMetrics metrics { m_hover_label->font() };
    auto maximum_text_width = max(120, m_view->width() / 2 - 2 * HOVER_TEXT_MARGIN - 2 * HOVER_TEXT_HORIZONTAL_PADDING);
    // The domain is what the user needs to see, so the rest of the address gives way first.
    leading = metrics.elidedText(leading, Qt::ElideLeft, max(0, maximum_text_width - metrics.horizontalAdvance(domain)));
    domain = metrics.elidedText(domain, Qt::ElideMiddle, maximum_text_width);
    trailing = metrics.elidedText(trailing, Qt::ElideRight, max(0, maximum_text_width - metrics.horizontalAdvance(leading + domain)));
    auto text_width = metrics.horizontalAdvance(leading) + metrics.horizontalAdvance(domain) + metrics.horizontalAdvance(trailing);

    // The card keeps a margin for its shadow, so that it stands out from any page below it.
    static constexpr int shadow = 3;
    QSize card_size { text_width + 2 * HOVER_TEXT_HORIZONTAL_PADDING, metrics.height() + 2 * HOVER_TEXT_VERTICAL_PADDING };
    QSize size { card_size.width() + 2 * shadow, card_size.height() + 2 * shadow };
    auto device_pixel_ratio = devicePixelRatioF();
    QImage image { size * device_pixel_ratio, QImage::Format_ARGB32_Premultiplied };
    image.setDevicePixelRatio(device_pixel_ratio);
    image.fill(Qt::transparent);

    auto const& panel = Theme::panel();
    QPainter painter { &image };
    painter.setRenderHint(QPainter::Antialiasing);
    auto card = QRectF { QPointF { shadow, shadow }, card_size };
    painter.setPen(Qt::NoPen);
    for (int ring = shadow; ring > 0; --ring) {
        painter.setBrush(QColor(0, 0, 0, 14));
        painter.drawRoundedRect(card.adjusted(-ring, -ring + 1, ring, ring + 1), HOVER_TEXT_CORNER_RADIUS + ring, HOVER_TEXT_CORNER_RADIUS + ring);
    }
    painter.setPen(QPen(ChromeStyle::opaque_panel_edge(), 1));
    painter.setBrush(panel.surface);
    painter.drawRoundedRect(card.adjusted(0.5, 0.5, -0.5, -0.5), HOVER_TEXT_CORNER_RADIUS, HOVER_TEXT_CORNER_RADIUS);

    painter.setFont(m_hover_label->font());
    auto x = shadow + HOVER_TEXT_HORIZONTAL_PADDING;
    auto baseline = shadow + HOVER_TEXT_VERTICAL_PADDING + metrics.ascent();
    auto draw_run = [&](QString const& run, QColor const& color) {
        if (run.isEmpty())
            return;
        painter.setPen(color);
        painter.drawText(x, baseline, run);
        x += metrics.horizontalAdvance(run);
    };
    // The rest of the address is quieter than the domain, but stays easy to read.
    auto secondary = panel.text;
    secondary.setAlpha(185);
    draw_run(leading, secondary);
    draw_run(domain, panel.text);
    draw_run(trailing, secondary);
    return image;
}

bool Tab::event(QEvent* event)
{
    if ((event->type() == QEvent::WindowActivate || event->type() == QEvent::WindowDeactivate) && is_loaded()) {
        // An inactive window's toolbar icons drop to the muted color.
        recreate_location_edit_icons();
        update_permission_prompts();
    }

    if (event->type() == QEvent::PaletteChange && is_loaded()) {
        update_chrome_style();
        recreate_location_edit_icons();
        if (m_is_loading)
            update_tab_icon();
        return QWidget::event(event);
    }

    return QWidget::event(event);
}

bool Tab::eventFilter(QObject* watched, QEvent* event)
{
    // NB: The hover text lets the pointer through, so it moves aside when the pointer comes near it.
    if (watched == m_view && event->type() == QEvent::MouseMove && !m_hover_text.isEmpty()
        && hover_text_belongs_on_right(static_cast<QMouseEvent*>(event)->position().toPoint()) != m_hover_text_is_on_right)
        update_hover_label();
    if (watched == m_view && (event->type() == QEvent::Resize || event->type() == QEvent::Move)) {
        if (m_find_in_page && m_find_in_page->isVisible())
            m_find_in_page->reposition();
        m_window->reposition_page_cards();
    }
    if (watched == m_location_edit && event->type() == QEvent::DynamicPropertyChange && static_cast<QDynamicPropertyChangeEvent*>(event)->propertyName() == "autocompleteOpen")
        m_view->set_suggestions_over_page(m_location_edit->property("autocompleteOpen").toBool());
    return QWidget::eventFilter(watched, event);
}

void Tab::update_chrome_style()
{
    if (m_is_updating_chrome_style)
        return;
    m_is_updating_chrome_style = true;
    // The card of a hovered link is drawn in the colors of the appearance, so a change of it draws the card again.
    if (!m_hover_text.isEmpty() && (m_hover_text_is_over_page || m_hover_label->isVisible()))
        show_hover_text();
    m_is_updating_chrome_style = false;
}

void Tab::recreate_location_edit_icons()
{
    if (auto* action = m_location_edit->trailing_action()) {
        auto engaged = view().toggle_bookmark_action().engaged();
        action->setIcon(create_chrome_icon(engaged ? ChromeIcon::StarFilled : ChromeIcon::Star, Theme::chrome_palette(*this), ChromeStyle::window_activity(*this)));
    }
    if (m_translate_action)
        m_translate_action->setIcon(create_translate_icon(Theme::chrome_palette(*this), view().is_translated()));
}

void Tab::show_translation_menu()
{
    if (!m_translation_menu) {
        m_translation_menu = create_application_menu(*this, view().translation_menu());
        m_location_edit->follow_translation_menu(*m_translation_menu);
    }
    auto& button = m_location_edit->translate_button();
    m_translation_menu->popup(button.mapToGlobal(QPoint { 0, button.height() }));
}

void Tab::show_screenshot_menu()
{
    if (!m_screenshot_menu) {
        m_screenshot_menu = create_application_menu(*this, view().screenshot_menu());
        m_location_edit->follow_screenshot_menu(*m_screenshot_menu);
    }
    auto& button = m_location_edit->screenshot_button();
    m_screenshot_menu->popup(button.mapToGlobal(QPoint { 0, button.height() }));
}

// The pop-ups a page opened without the user's input stay blocked. The menu says so, and lets the user allow them for
// the site from now on, which the next pop-up the page opens then needs no click for.
void Tab::show_blocked_pop_ups_menu()
{
    auto* menu = new QMenu(this->window());
    menu->setAttribute(Qt::WA_DeleteOnClose);
    menu->setAccessibleName(QStringLiteral("Blockierte Pop-ups"));
    auto count = view().blocked_pop_ups();
    auto* heading = menu->addAction(count == 1 ? QStringLiteral("Diese Seite wollte ein Pop-up öffnen.") : QStringLiteral("Diese Seite wollte %1 Pop-ups öffnen.").arg(count));
    heading->setEnabled(false);
    menu->addSeparator();
    auto host = qstring_from_ak_string(view().current_host_for_settings());
    if (!host.isEmpty()) {
        // NB: A private window keeps the choice only until the last private window closes.
        auto* allow = menu->addAction(m_window->is_private() == WebView::IsPrivate::Yes
                ? QStringLiteral("Pop-ups für %1 in dieser privaten Sitzung erlauben").arg(host)
                : QStringLiteral("Pop-ups für %1 immer erlauben").arg(host));
        QObject::connect(allow, &QAction::triggered, this, [this] {
            view().allow_pop_ups_for_current_site();
        });
    }
    auto* manage = menu->addAction(QStringLiteral("Pop-up-Einstellungen verwalten"));
    QObject::connect(manage, &QAction::triggered, this, [this] {
        m_window->new_tab_from_url(URL::Parser::basic_parse("about:settings#privacy"sv).release_value(), Web::HTML::ActivateTab::Yes, BrowserWindow::TabLocation::after_current_tab());
    });
    auto& button = m_location_edit->blocked_pop_ups_button();
    menu->popup(button.mapToGlobal(QPoint { 0, button.height() }));
}

void Tab::show_zoom_popover(QAction& zoom_level)
{
    if (!m_zoom_popover) {
        auto* popover = new ZoomPopover(this, zoom_level);
        popover->on_zoom_in = [this] { view().zoom_in(); };
        popover->on_zoom_out = [this] { view().zoom_out(); };
        popover->on_reset = [this] {
            view().reset_zoom();
            m_zoom_popover->close();
        };
        m_zoom_popover = popover;
    }

    auto& popover = *m_zoom_popover;
    popover.setStyleSheet(ChromeStyle::zoom_popover_style_sheet(Theme::chrome_palette(*this)));
    popover.adjustSize();
    // The panel hangs from the address field, lined up with its right edge.
    move_popover_below(popover, *m_location_edit);
    popover.show();
    move_popover_below(popover, *m_location_edit);
}

void Tab::show_bookmark_popover()
{
    auto& store = Application::bookmark_store();
    auto just_added = BookmarkPopover::JustAdded::No;
    auto bookmark = store.find_bookmark_by_url(view().url());
    if (!bookmark.has_value()) {
        Optional<String> title;
        if (auto page_title = view().title().to_utf8(); !page_title.is_empty())
            title = AK::move(page_title);
        m_location_edit->animate_trailing_action_change(LocationEdit::TrailingActionMotion::Pop, [&] {
            store.add_bookmark(view().url(), AK::move(title), view().favicon_hash());
        });
        bookmark = store.find_bookmark_by_url(view().url());
        just_added = BookmarkPopover::JustAdded::Yes;
    }
    if (!bookmark.has_value())
        return;

    if (!m_bookmark_popover) {
        m_bookmark_popover = new BookmarkPopover(this);
        m_bookmark_popover->on_remove = [this](Function<void()> const& remove) {
            m_location_edit->animate_trailing_action_change(LocationEdit::TrailingActionMotion::Fade, remove);
        };
        m_location_edit->follow_bookmark_popover(*m_bookmark_popover);
    }
    m_bookmark_popover->update_chrome_style(palette());
    m_bookmark_popover->set_bookmark(bookmark->id, just_added);
    auto& anchor = m_location_edit->trailing_action_button();
    move_popover_below(*m_bookmark_popover, anchor);
    m_bookmark_popover->show();
    move_popover_below(*m_bookmark_popover, anchor);
}

void Tab::close_popovers()
{
    for (auto* popover : { static_cast<QWidget*>(m_private_session_popover), static_cast<QWidget*>(m_site_settings_popover), static_cast<QWidget*>(m_zoom_popover), static_cast<QWidget*>(m_bookmark_popover) }) {
        if (popover)
            popover->close();
    }
}

// Settings are kept for websites, so a page that is not from one says why it has none.
static QString explanation_for_page_without_site(URL::URL const& url)
{
    if (url.scheme() == "about"sv)
        return QStringLiteral("Dumango Browser-Seiten haben keine Website-Einstellungen.");
    if (url.scheme() == "file"sv)
        return QStringLiteral("Dateien auf diesem Computer haben keine Website-Einstellungen.");
    // NB: A page from a website can still have no origin of its own to keep settings for, for example when its
    //     Content-Security-Policy sandboxes it.
    if (url.scheme().is_one_of("http"sv, "https"sv))
        return QStringLiteral("Diese Seite hat keine Website-Einstellungen.");
    return QStringLiteral("Seiten, die nicht von einer Website stammen, haben keine Website-Einstellungen.");
}

void Tab::show_site_settings_popover()
{
    auto origin = view().permission_origin();

    if (!m_site_settings_popover) {
        m_site_settings_popover = new SiteSettingsPopover(this, Application::settings());
        m_location_edit->follow_site_settings_popover(*m_site_settings_popover);
        m_site_settings_popover->on_content_blocking_toggle = [this](bool enabled) {
            auto snapshot = view().content_blocking_snapshot();
            if (!snapshot.site.has_value() || !snapshot.can_toggle())
                return;
            if (Application::settings().set_content_blocker_enabled_for_site(*snapshot.site, enabled).is_error())
                return;
            view().reload();
        };
        // NB: A site's own settings are all in the popover; this opens the list of every site's permissions.
        m_site_settings_popover->on_open_all_site_settings = [this] {
            m_window->new_tab_from_url(URL::Parser::basic_parse("about:settings#permissions"sv).release_value(), Web::HTML::ActivateTab::Yes, BrowserWindow::TabLocation::after_current_tab());
        };
        m_site_settings_popover->on_report_broken_site = [] {
            ApplicationActions::the().report_website_issue_action().activate();
        };
        m_site_settings_popover->on_blocked_host_allowance_change = [this](String const& host, bool allowed) {
            auto snapshot = view().content_blocking_snapshot();
            if (!snapshot.site.has_value())
                return;
            if (Application::settings().set_content_blocker_host_allowed_on_site(host, *snapshot.site, allowed).is_error())
                return;
            view().reload();
        };
        m_site_settings_popover->on_show_hidden_elements = [this](Vector<String> const& shown_rules) {
            // NB: A rule that lets the page scroll again goes once no hidden layer is left for it.
            auto rules = shown_rules;
            auto remaining = Application::settings().element_hiding_rules_for_host(view().url().serialized_host());
            remaining.remove_all_matching([&](auto const& rule) { return rules.contains_slow(rule); });
            if (all_of(remaining, [](auto const& rule) { return WebView::Settings::is_scroll_unlock_rule(rule); }))
                rules.extend(AK::move(remaining));
            if (Application::settings().remove_custom_content_blocker_filters(rules).is_error())
                return;
            show_element_hiding_bar(rules, false);
            m_site_settings_popover->set_content_blocking(view().content_blocking_snapshot());
        };
        m_site_settings_popover->on_open_filter_lists = [this] {
            m_window->new_tab_from_url(URL::Parser::basic_parse("about:settings#blocking"sv).release_value(), Web::HTML::ActivateTab::Yes, BrowserWindow::TabLocation::after_current_tab());
        };
        // A change reaches every page of the site at once, and the panel shows it right away. It applies to the site
        // the panel was opened for: its menu runs a nested event loop, during which the tab may move on to another.
        m_site_settings_popover->on_permission_change = [this](Web::Permissions::PermissionName name, Optional<WebView::PermissionDecision> decision) {
            view().set_site_permission(*m_site_settings_popover_origin, name, decision);
            refresh_site_settings_popover();
            show_reload_for_settings_bar();
        };
        m_site_settings_popover->on_reset_permissions = [this] {
            view().reset_site_permissions(*m_site_settings_popover_origin);
            refresh_site_settings_popover();
            show_reload_for_settings_bar();
        };
        m_site_settings_popover->on_delete_site_data = [this] {
            show_delete_site_data_dialog();
        };
        m_site_settings_popover->on_report_phishing = [this] {
            show_report_phishing_dialog();
        };
    }

    m_site_settings_popover->update_chrome_style(palette());
    if (origin.is_opaque()) {
        // NB: The popover no longer shows the site it was last opened for.
        m_site_settings_popover_origin = {};
        m_site_settings_popover->set_page_without_site(title(), explanation_for_page_without_site(url()), m_favicon);
    } else {
        m_site_settings_popover_origin = origin;
        m_site_settings_popover->set_site({
            .origin = AK::move(origin),
            .host_for_settings = view().current_host_for_settings(),
            .is_private = view().is_private() == WebView::IsPrivate::Yes,
            .favicon = m_favicon,
            .content_blocking = view().content_blocking_snapshot(),
            .permissions = view().site_permission_rows(),
            .certificate = view().page_certificate(),
        });
    }
    move_popover_below(*m_site_settings_popover, site_settings_anchor(), PopoverAlignment::Leading);
    m_site_settings_popover->show();
    move_popover_below(*m_site_settings_popover, site_settings_anchor(), PopoverAlignment::Leading);
    m_site_settings_popover->raise();
}

SiteSettingsPopover& Tab::open_site_settings_popover_for_testing()
{
    show_site_settings_popover();
    return *m_site_settings_popover;
}

Optional<QString> Tab::element_hiding_bar_message_for_testing() const
{
    if (!m_element_hiding_bar)
        return {};
    return m_element_hiding_bar->accessibleName();
}

bool Tab::press_element_hiding_bar_button_for_testing(QString const& label)
{
    if (!m_element_hiding_bar)
        return false;
    for (auto* button : m_element_hiding_bar->findChildren<QPushButton*>()) {
        if (button->text() == label) {
            button->click();
            return true;
        }
    }
    return false;
}

bool Tab::shows_not_secure_warning() const
{
    auto& button = m_location_edit->site_settings_button();
    return button.isVisibleTo(m_location_edit) && button.property("notSecure").toBool();
}

// The browser's own authenticator asks before it creates a passkey for a site, or which account to sign in with.
void Tab::show_passkey_prompt(WebView::PasskeyPromptRequest const& request, WebView::PasskeyPromptCallback on_choice)
{
    auto site = qstring_from_ak_string(request.rp_id).toHtmlEscaped();
    QString title;
    QString text;
    if (request.is_create) {
        auto account = qstring_from_ak_string(request.user_display_name.is_empty() ? request.user_name : request.user_display_name).toHtmlEscaped();
        title = QStringLiteral("Passkey erstellen");
        text = QStringLiteral("<b>%1</b> möchte einen Passkey für <b>%2</b> anlegen. Damit meldest du dich dort künftig ohne Passwort an.").arg(site, account);
    } else {
        title = QStringLiteral("Mit Passkey anmelden");
        text = QStringLiteral("Mit welchem Konto möchtest du dich bei <b>%1</b> anmelden?").arg(site);
    }
    auto* dialog = new ModernDialog(this, ModernDialog::Symbol::Passkey, title, text);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    m_passkey_dialog = dialog;

    QListWidget* accounts = nullptr;
    if (!request.is_create) {
        accounts = new QListWidget(dialog);
        accounts->setAccessibleName(QStringLiteral("Konten mit Passkey"));
        for (auto const& account : request.accounts)
            accounts->addItem(qstring_from_ak_string(account));
        accounts->setCurrentRow(0);
        accounts->setMaximumHeight(min(180, 34 * static_cast<int>(request.accounts.size()) + 10));
        dialog->content().addWidget(accounts);
    } else {
        dialog->add_chip(QStringLiteral("Verschlüsselt in deinem Profil"));
    }

    // The origin is the one the browser itself knows the page shows, so a page cannot pass itself off as another site.
    auto details = QStringLiteral("Angefragt von %1").arg(qstring_from_ak_string(request.origin).toHtmlEscaped());
    if (request.user_verification != 0)
        details += QStringLiteral("<br>Danach bestätigst du deine Identität mit dem Passwort deines Benutzerkontos.");
    dialog->add_detail(details);

    auto* cancel = dialog->add_button(QStringLiteral("Abbrechen"), ModernDialog::ButtonRole::Secondary);
    QPushButton* security_key = nullptr;
    if (request.is_create && request.offers_security_key)
        security_key = dialog->add_button(QStringLiteral("Sicherheitsschlüssel verwenden"), ModernDialog::ButtonRole::Secondary);
    auto* confirm = dialog->add_button(request.is_create ? QStringLiteral("Passkey erstellen") : QStringLiteral("Anmelden"), ModernDialog::ButtonRole::Primary);

    // NB: The callback is answered exactly once, whether the dialog is confirmed, declined or closed.
    struct Answer : RefCounted<Answer> {
        WebView::PasskeyPromptCallback callback;
    };
    auto answer = adopt_ref(*new Answer);
    answer->callback = AK::move(on_choice);
    QObject::connect(confirm, &QPushButton::clicked, dialog, [this, dialog, accounts, answer, user_verification = request.user_verification] {
        auto callback = AK::move(answer->callback);
        auto choice = static_cast<u32>(accounts ? max(accounts->currentRow(), 0) : 0);
        dialog->accept();
        if (!callback)
            return;
        // https://w3c.github.io/webauthn/#user-verification
        // The confirmation shows that the user is present; only the system can check who the user is.
        if (user_verification == 0) {
            callback(choice, false);
            return;
        }
        verify_user(*this, [this, callback = AK::move(callback), choice, user_verification](UserVerificationResult result) {
            switch (result) {
            case UserVerificationResult::Verified:
                callback(choice, true);
                return;
            case UserVerificationResult::Declined:
                callback(OptionalNone {}, false);
                return;
            case UserVerificationResult::Unavailable:
                if (user_verification == 2) {
                    QMessageBox::warning(this, QStringLiteral("Passkey"), QStringLiteral("Die Website verlangt, dass du deine Identität bestätigst. Dieses System bietet dafür keine Prüfung an, daher wurde der Passkey nicht verwendet."));
                    callback(OptionalNone {}, false);
                    return;
                }
                callback(choice, false);
                return;
            }
        });
    });
    QObject::connect(cancel, &QPushButton::clicked, dialog, &QDialog::reject);
    // NB: The second choice of a passkey to create is a security key, which asks the user to touch it itself.
    if (security_key) {
        QObject::connect(security_key, &QPushButton::clicked, dialog, [dialog, answer] {
            auto callback = AK::move(answer->callback);
            dialog->accept();
            if (callback)
                callback(1u, false);
        });
    }
    if (accounts) {
        QObject::connect(accounts, &QListWidget::itemDoubleClicked, dialog, [confirm] { confirm->click(); });
    }
    QObject::connect(dialog, &QDialog::finished, dialog, [answer] {
        if (auto callback = AK::move(answer->callback))
            callback(OptionalNone {}, false);
    });
    dialog->open();
}

void Tab::open_field_suggestions(QMenu& menu, QPoint global_position)
{
    if (m_field_suggestions)
        m_field_suggestions->close();
    m_field_suggestions = &menu;
    new FieldSuggestionList(menu, view());
    menu.popup(global_position);
}

void Tab::open_password_offer()
{
    if (!m_pending_password_offer.has_value())
        return;
    if (m_save_password_popover)
        m_save_password_popover->close();
    QPointer<Tab> tab = this;
    auto* popover = new SavePasswordPopover(this, m_pending_password_offer->request, m_pending_password_offer->site, [tab](WebView::PasswordPromptAnswer reply) {
        if (!tab)
            return;
        // NB: Putting the offer off keeps it behind the key in the address bar.
        if (!reply.choice.has_value()) {
            if (tab->m_pending_password_offer.has_value() && tab->m_location_edit)
                tab->m_location_edit->set_password_offer_pending(true);
            return;
        }
        tab->resolve_password_offer(AK::move(reply));
    });
    popover->setAttribute(Qt::WA_DeleteOnClose);
    m_save_password_popover = popover;
    if (m_location_edit)
        m_location_edit->set_password_offer_pending(false);
    move_popover_below(*popover, site_settings_anchor(), PopoverAlignment::Leading);
    popover->show();
    move_popover_below(*popover, site_settings_anchor(), PopoverAlignment::Leading);
    popover->raise();
}

// Answers the offer to save a password, which ends it: the key leaves the address bar.
void Tab::resolve_password_offer(WebView::PasswordPromptAnswer reply)
{
    if (!m_pending_password_offer.has_value())
        return;
    auto offer = m_pending_password_offer.release_value();
    if (m_location_edit)
        m_location_edit->set_password_offer_pending(false);
    if (offer.callback)
        offer.callback(AK::move(reply));
}

void Tab::show_password_prompt(WebView::PasswordPromptRequest const& request, WebView::PasswordPromptCallback on_answer)
{
    // NB: The callback is answered exactly once, whatever the user does.
    struct Answer : RefCounted<Answer> {
        WebView::PasswordPromptCallback callback;
        void send(WebView::PasswordPromptAnswer answer)
        {
            if (auto callback = AK::move(this->callback))
                callback(AK::move(answer));
        }
    };
    auto answer = adopt_ref(*new Answer);
    answer->callback = AK::move(on_answer);

    auto site = qstring_from_ak_string(request.site);
    if (auto url = QUrl(site); url.isValid() && !url.host().isEmpty())
        site = url.host();
    site = site.toHtmlEscaped();

    // The suggestions of a field belong to the page the user looks at and hang from the field itself: a tab in the
    // background, a window the user is not in, or a field outside the visible page gets none, so no page can open them
    // over another page or away from its own field.
    if (request.kind == WebView::PasswordPromptKind::Choose || request.kind == WebView::PasswordPromptKind::ChooseAddress
        || request.kind == WebView::PasswordPromptKind::SuggestPassword) {
        auto& content = view();
        auto anchor = content.map_point_to_global_position(request.position);
        auto visible_page = QRect(content.mapToGlobal(QPoint(0, 0)), content.size());
        if (m_window->current_tab() != this || !isVisible() || !content.isVisible() || !isActiveWindow() || !visible_page.contains(anchor)) {
            answer->send({});
            return;
        }
    }

    if (request.kind == WebView::PasswordPromptKind::SuggestPassword) {
        auto* menu = new QMenu(this);
        menu->setAttribute(Qt::WA_DeleteOnClose);
        auto* action = menu->addAction(QStringLiteral("Sicheres Passwort verwenden"));
        action->setToolTip(qstring_from_ak_string(request.username));
        auto* preview = menu->addAction(qstring_from_ak_string(request.username));
        preview->setEnabled(false);
        QObject::connect(action, &QAction::triggered, menu, [answer] { answer->send({ 0u, {}, {} }); });
        QObject::connect(menu, &QMenu::aboutToHide, menu, [answer] {
            // NB: The chosen action is triggered after the menu hides, so a choice is not answered as a dismissal.
            QTimer::singleShot(0, [answer] { answer->send({}); });
        });
        open_field_suggestions(*menu, view().map_point_to_global_position(request.position));
        return;
    }

    if (request.kind == WebView::PasswordPromptKind::ChooseAddress) {
        auto* menu = new QMenu(this->window());
        menu->setAttribute(Qt::WA_DeleteOnClose);
        menu->setAccessibleName(QStringLiteral("Gespeicherte Adressen"));
        auto* heading = menu->addAction(QStringLiteral("Adresse einsetzen für %1").arg(site));
        heading->setEnabled(false);
        for (size_t i = 0; i < request.accounts.size(); ++i) {
            auto* action = menu->addAction(qstring_from_ak_string(request.accounts[i]));
            QObject::connect(action, &QAction::triggered, menu, [answer, i] { answer->send({ static_cast<u32>(i), {}, {} }); });
        }
        menu->addSeparator();
        auto* manage = menu->addAction(QStringLiteral("Adressen verwalten…"));
        QObject::connect(manage, &QAction::triggered, this, [this] {
            m_window->new_tab_from_url(URL::Parser::basic_parse("about:settings#passwords"sv).release_value(), Web::HTML::ActivateTab::Yes, BrowserWindow::TabLocation::after_current_tab());
        });
        QObject::connect(menu, &QMenu::aboutToHide, menu, [answer] {
            // NB: The chosen action is triggered after the menu hides, so a choice is not answered as a dismissal.
            QTimer::singleShot(0, [answer] { answer->send({}); });
        });
        open_field_suggestions(*menu, view().map_point_to_global_position(request.position));
        return;
    }

    if (request.kind == WebView::PasswordPromptKind::Choose) {
        auto* menu = new QMenu(this->window());
        menu->setAttribute(Qt::WA_DeleteOnClose);
        menu->setAccessibleName(QStringLiteral("Gespeicherte Anmeldungen"));
        auto* heading = menu->addAction(QStringLiteral("Gespeicherte Anmeldung für %1").arg(site));
        heading->setEnabled(false);
        for (size_t i = 0; i < request.accounts.size(); ++i) {
            auto name = qstring_from_ak_string(request.accounts[i]);
            auto* action = menu->addAction(name.isEmpty() ? QStringLiteral("Ohne Benutzername") : name);
            QObject::connect(action, &QAction::triggered, menu, [answer, i] { answer->send({ static_cast<u32>(i), {}, {} }); });
        }
        menu->addSeparator();
        auto* manage = menu->addAction(QStringLiteral("Passwörter verwalten…"));
        QObject::connect(manage, &QAction::triggered, this, [this] {
            m_window->new_tab_from_url(URL::Parser::basic_parse("about:settings#passwords"sv).release_value(), Web::HTML::ActivateTab::Yes, BrowserWindow::TabLocation::after_current_tab());
        });
        QObject::connect(menu, &QMenu::aboutToHide, menu, [answer] {
            // NB: The chosen action is triggered after the menu hides, so a choice is not answered as a dismissal.
            QTimer::singleShot(0, [answer] { answer->send({}); });
        });
        open_field_suggestions(*menu, view().map_point_to_global_position(request.position));
        return;
    }

    // Saving and updating ask at the address bar, as other browsers do, with the account's name and the password
    // editable. An offer the user puts off stays behind the key in the address bar, and a newer one replaces it.
    if (request.kind == WebView::PasswordPromptKind::Save || request.kind == WebView::PasswordPromptKind::Update) {
        resolve_password_offer({});
        m_pending_password_offer = PendingPasswordOffer {
            .request = request,
            .callback = [answer](WebView::PasswordPromptAnswer reply) { answer->send(AK::move(reply)); },
            .site = site,
        };
        open_password_offer();
        return;
    }

    // The password the browser suggested was kept: the address bar says so, with the way to the saved passwords.
    if (request.kind == WebView::PasswordPromptKind::PasswordSaved) {
        if (m_save_password_popover)
            m_save_password_popover->close();
        auto* popover = new SavePasswordPopover(this, request, site, [this, answer](WebView::PasswordPromptAnswer reply) {
            if (reply.choice == 1u) {
                m_window->new_tab_from_url(URL::Parser::basic_parse("about:settings#passwords"sv).release_value(), Web::HTML::ActivateTab::Yes, BrowserWindow::TabLocation::after_current_tab());
            }
            answer->send(AK::move(reply));
        });
        popover->setAttribute(Qt::WA_DeleteOnClose);
        m_save_password_popover = popover;
        move_popover_below(*popover, site_settings_anchor(), PopoverAlignment::Leading);
        popover->show();
        move_popover_below(*popover, site_settings_anchor(), PopoverAlignment::Leading);
        popover->raise();
        return;
    }

    // While a site asks a security key, the browser says what to do with it, as Chrome and Firefox do, and the user can
    // stop the request. The browser closes the notice itself once the key has answered.
    if (request.kind == WebView::PasswordPromptKind::TouchSecurityKey) {
        if (m_security_key_dialog) {
            m_security_key_dialog->setProperty("dismissedByBrowser", true);
            m_security_key_dialog->close();
        }
        auto* dialog = new ModernDialog(this, ModernDialog::Symbol::SecurityKey, QStringLiteral("Sicherheitsschlüssel verwenden"),
            QStringLiteral("<b>%1</b> möchte deinen Sicherheitsschlüssel verwenden. Stecke ihn ein, falls noch nicht geschehen, und berühre ihn, sobald er blinkt.").arg(site));
        dialog->setAttribute(Qt::WA_DeleteOnClose);
        auto* cancel = dialog->add_button(QStringLiteral("Abbrechen"), ModernDialog::ButtonRole::Secondary);
        QObject::connect(cancel, &QPushButton::clicked, dialog, &QDialog::reject);
        QObject::connect(dialog, &QDialog::finished, dialog, [dialog, answer] {
            if (!dialog->property("dismissedByBrowser").toBool())
                answer->send({});
        });
        m_security_key_dialog = dialog;
        dialog->open();
        return;
    }

    if (request.kind == WebView::PasswordPromptKind::OfferMasterPassword) {
        auto* dialog = new ModernDialog(this, ModernDialog::Symbol::Lock, QStringLiteral("Passwörter zusätzlich schützen?"),
            QStringLiteral("Dein erstes Passwort ist gespeichert. Sein Schlüssel liegt in einer Datei deines Profils. Mit einem Master-Passwort kann niemand die Passwörter lesen, der an diese Datei kommt."));
        dialog->setAttribute(Qt::WA_DeleteOnClose);
        auto* later = dialog->add_button(QStringLiteral("Später"), ModernDialog::ButtonRole::Secondary);
        auto* set = dialog->add_button(QStringLiteral("Master-Passwort festlegen"), ModernDialog::ButtonRole::Primary);
        QObject::connect(later, &QPushButton::clicked, dialog, &QDialog::reject);
        QObject::connect(set, &QPushButton::clicked, dialog, [this, dialog] {
            dialog->accept();
            m_window->new_tab_from_url(URL::Parser::basic_parse("about:settings#passwords"sv).release_value(), Web::HTML::ActivateTab::Yes, BrowserWindow::TabLocation::after_current_tab());
        });
        QObject::connect(dialog, &QDialog::finished, dialog, [answer] { answer->send({}); });
        dialog->open();
        return;
    }

    // NB: Saving and updating ask in the popover above, so the dialog unlocks the passwords or asks for a security key's PIN.
    VERIFY(request.kind == WebView::PasswordPromptKind::Unlock || request.kind == WebView::PasswordPromptKind::SecurityKeyPin);
    auto is_pin = request.kind == WebView::PasswordPromptKind::SecurityKeyPin;
    auto* dialog = new ModernDialog(this, is_pin ? ModernDialog::Symbol::SecurityKey : ModernDialog::Symbol::Lock,
        is_pin ? QStringLiteral("PIN des Sicherheitsschlüssels") : QStringLiteral("Passwörter entsperren"),
        is_pin ? QStringLiteral("<b>%1</b> möchte prüfen, dass du es bist. Gib die PIN deines Sicherheitsschlüssels ein und berühre ihn danach.").arg(site)
               : QStringLiteral("Gib dein Master-Passwort ein, um deine gespeicherten Passwörter und Passkeys zu entsperren."));
    dialog->setAttribute(Qt::WA_DeleteOnClose);

    dialog->show_browser_header();
    auto* secret = dialog->add_secret_field(is_pin ? QStringLiteral("PIN") : QStringLiteral("Master-Passwort"));
    // How long the passwords stay unlocked after their last use, remembered for the next time and in the settings.
    QComboBox* unlock_duration = nullptr;
    if (!is_pin && !Application::is_banking_window()) {
        unlock_duration = new QComboBox(dialog);
        unlock_duration->setAccessibleName(QStringLiteral("Entsperrt lassen für"));
        for (auto [minutes, text] : { std::pair { 1, "1 Minute" }, { 15, "15 Minuten" }, { 60, "1 Stunde" }, { 240, "4 Stunden" }, { 0, "bis der Browser geschlossen wird" } })
            unlock_duration->addItem(QString::fromUtf8(text), minutes);
        auto current = Application::settings().config_variable_as_integer<u32>(WebView::ConfigVariableID::LockSecretsAfterMinutes);
        auto index = unlock_duration->findData(static_cast<int>(current));
        unlock_duration->setCurrentIndex(index >= 0 ? index : 1);
        dialog->add_labeled_row(ModernDialog::Symbol::Clock, QStringLiteral("Entsperrt lassen für"), unlock_duration);
    }
    if (request.retry) {
        dialog->add_error(is_pin ? QStringLiteral("Die PIN war nicht richtig. Nach mehreren Fehlversuchen sperrt sich der Schlüssel.")
                                 : QStringLiteral("Das Master-Passwort war nicht richtig. Versuche es noch einmal."));
    }
    auto* cancel = dialog->add_button(QStringLiteral("Abbrechen"), ModernDialog::ButtonRole::Secondary);
    // The system can confirm the user instead, with a fingerprint or the user's password, where the user allowed it.
    if (!is_pin && !Application::is_banking_window() && Application::settings().unlock_with_system()) {
        auto* system = dialog->add_button(QStringLiteral("Mit Fingerabdruck entsperren"), ModernDialog::ButtonRole::Secondary);
        QObject::connect(system, &QPushButton::clicked, dialog, [dialog, answer] {
            answer->send({ 1u, {}, {} });
            dialog->accept();
        });
    }
    auto* confirm = dialog->add_button(is_pin ? QStringLiteral("Weiter") : QStringLiteral("Entsperren"), ModernDialog::ButtonRole::Primary);

    QObject::connect(confirm, &QPushButton::clicked, dialog, [dialog, answer, secret, unlock_duration] {
        if (unlock_duration) {
            auto minutes = static_cast<u32>(unlock_duration->currentData().toInt());
            if (minutes != Application::settings().config_variable_as_integer<u32>(WebView::ConfigVariableID::LockSecretsAfterMinutes))
                Application::settings().set_config_variable(WebView::ConfigVariableID::LockSecretsAfterMinutes, JsonValue { minutes });
        }
        answer->send({ 0u, ak_string_from_qstring(secret->text()), {} });
        dialog->accept();
    });
    QObject::connect(secret, &QLineEdit::returnPressed, confirm, &QPushButton::click);
    QObject::connect(cancel, &QPushButton::clicked, dialog, &QDialog::reject);
    QObject::connect(dialog, &QDialog::finished, dialog, [answer] { answer->send({}); });
    dialog->open();
    secret->setFocus();
}

// What the popovers about a site hang from: the site settings button, or the field before the button is first shown.
QWidget& Tab::site_settings_anchor() const
{
    auto& button = m_location_edit->site_settings_button();
    return button.isVisible() ? button : static_cast<QWidget&>(*m_location_edit);
}

// The rows are read again for the site the panel was opened for; a panel whose tab has moved on to another site closes
// instead, since its rows would be the new site's.
void Tab::refresh_site_settings_popover()
{
    if (!m_site_settings_popover || !m_site_settings_popover_origin.has_value())
        return;
    if (!view().permission_origin().is_same_origin(*m_site_settings_popover_origin)) {
        m_site_settings_popover->close();
        return;
    }
    m_site_settings_popover->set_permissions(view().site_permission_rows());
}

void Tab::show_private_session_popover()
{
    if (m_window->is_private() == WebView::IsPrivate::No)
        return;

    if (!m_private_session_popover) {
        m_private_session_popover = new MessagePopover(this, PRIVATE_SESSION_POPOVER_WIDTH, "Neue private Sitzung starten?",
            "Dies schließt alle privaten Fenster und löscht Verlauf und andere Website-Daten der aktuellen privaten Sitzung.",
            "Abbrechen", "Neu starten");
        m_private_session_popover->on_accept = [] {
            Application::the().restart_private_browsing_session();
        };
    }

    m_private_session_popover->update_chrome_style(palette());
    position_private_session_popover();
    m_private_session_popover->show();
    position_private_session_popover();
    m_private_session_popover->raise();
}

void Tab::show_qr_code_popover()
{
    auto url = m_view->url();
    if (!url.scheme().is_one_of("http"sv, "https"sv) || !m_location_edit)
        return;

    if (!m_qr_code_popover)
        m_qr_code_popover = new QRCodePopover(this);
    m_qr_code_popover->update_chrome_style(palette());
    if (!m_qr_code_popover->set_address(qstring_from_ak_string(url.serialize()), title())) {
        // NB: Only an address of several kilobytes is too long for a code.
        return;
    }
    m_qr_code_popover->adjustSize();
    move_popover_below(*m_qr_code_popover, *m_location_edit, PopoverAlignment::Trailing);
    m_qr_code_popover->show();
    m_qr_code_popover->raise();
}

void Tab::position_private_session_popover()
{
    if (!m_private_session_popover)
        return;

    m_private_session_popover->adjustSize();

    move_popover_below(*m_private_session_popover, m_window->ladybird_button(), PopoverAlignment::Leading, m_window->ladybird_button().tile_rect());
}

FindInPageWidget& Tab::ensure_find_in_page()
{
    if (!m_find_in_page) {
        m_find_in_page = new FindInPageWidget(this, m_view);
        m_view->add_floating_surface(*m_find_in_page);
        m_find_in_page->setVisible(false);
    }
    return *m_find_in_page;
}

void Tab::print()
{
    if (m_print_preview)
        return;
    view().print();
}

// The page is paused in its printing steps until the preview is closed, which lets it go on.
void Tab::show_print_preview()
{
    if (m_print_preview) {
        view().print_dialog_closed();
        return;
    }
    auto* dialog = new PrintPreviewDialog(this->window(), title(), qstring_from_ak_string(view().url().serialize()));
    m_print_preview = dialog;
    QObject::connect(dialog, &QDialog::finished, this, [this] {
        view().print_dialog_closed();
    });
    dialog->open();
    auto page_size = PrintPreviewDialog::page_content_size_in_css_pixels();
    view().render_for_print({ page_size.width(), page_size.height() }, PrintPreviewDialog::render_scale);
}

void Tab::show_find_in_page()
{
    auto& find_in_page = ensure_find_in_page();
    find_in_page.setVisible(true);
    find_in_page.focus_search_field();
}

void Tab::find_previous()
{
    ensure_find_in_page().find_previous();
}

void Tab::find_next()
{
    ensure_find_in_page().find_next();
}

void Tab::request_close()
{
    m_window->cancel_window_close_preflight();

    // A tab that hasn't loaded has no page to ask, so it closes at once.
    if (!is_loaded()) {
        m_window->definitely_close_tab(tab_index());
        return;
    }

    m_suppress_javascript_dialogs_until_navigation = true;
    m_preserve_close_retry_state_on_dialog_dismissal = m_already_requested_close;
    if (m_javascript_dialog)
        m_javascript_dialog->dismiss();
    m_preserve_close_retry_state_on_dialog_dismissal = false;

    if (!view().needs_beforeunload_check()) {
        view().prepare_for_immediate_close();
        m_window->definitely_close_tab(tab_index());
        return;
    }

    // Prevent closing on first request so WebContent can cleanly shutdown (e.g. asking if the user is sure they want
    // to leave, closing WebSocket connections, etc.)
    if (!m_already_requested_close) {
        m_already_requested_close = true;
        view().request_close();
        return;
    }

    // If the user has already requested a close, then respect the user's request and just close the tab.
    // For example, the WebContent process may not be responding.
    m_window->definitely_close_tab(tab_index());
}

void Tab::request_window_close_preflight(Function<void(bool)> on_complete)
{
    if (!is_loaded()) {
        on_complete(true);
        return;
    }

    m_suppress_javascript_dialogs_until_navigation = true;

    if (m_javascript_dialog && m_javascript_dialog->type() != JavaScriptDialog::Type::BeforeUnload)
        m_javascript_dialog->dismiss();

    if (!view().needs_beforeunload_check()) {
        on_complete(true);
        return;
    }

    // NB: A page that does not answer within a few seconds, and asks nothing meanwhile, is taken to hang, and does not
    //     keep the window from closing. A page that asks waits for the user's answer, however long it takes.
    static constexpr int unresponsive_page_timeout_ms = 5000;
    auto answer = make_ref_counted<RefCountedOnce>();
    auto shared_on_complete = make_ref_counted<RefCountedFunction>(AK::move(on_complete));
    auto weak_this = QPointer<Tab>(this);
    view().request_close_preflight([weak_this, answer, shared_on_complete](bool approved) {
        if (answer->answered)
            return;
        answer->answered = true;
        shared_on_complete->function(weak_this ? approved : true);
    });
    QTimer::singleShot(unresponsive_page_timeout_ms, this, [weak_this, answer, shared_on_complete] {
        if (answer->answered || !weak_this)
            return;
        if (weak_this->m_javascript_dialog && weak_this->m_javascript_dialog->type() == JavaScriptDialog::Type::BeforeUnload)
            return;
        answer->answered = true;
        shared_on_complete->function(true);
    });
}

void Tab::cancel_window_close_preflight()
{
    if (!is_loaded())
        return;

    if (m_javascript_dialog && m_javascript_dialog->type() == JavaScriptDialog::Type::BeforeUnload)
        m_javascript_dialog->dismiss();
    m_already_requested_close = false;
    m_suppress_javascript_dialogs_until_navigation = false;
}

Function<void()> Tab::prepare_for_window_close()
{
    if (!is_loaded())
        return [] { };

    m_window_is_closing = true;
    m_suppress_javascript_dialogs_until_navigation = true;
    if (m_javascript_dialog)
        m_javascript_dialog->dismiss();
    return view().prepare_for_close_without_prompting();
}

}
