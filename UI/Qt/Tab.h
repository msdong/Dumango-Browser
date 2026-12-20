/*
 * Copyright (c) 2022, Andreas Kling <andreas@ladybird.org>
 * Copyright (c) 2022, Matthew Costa <ucosty@gmail.com>
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/Function.h>
#include <AK/HashMap.h>
#include <AK/Optional.h>
#include <AK/String.h>
#include <AK/Vector.h>
#include <AK/kmalloc.h>
#include <LibCompositing/Types.h>
#include <LibWakeLock/DisplaySleepInhibitor.h>
#include <LibWebCommon/Page/PageId.h>
#include <LibWebCommon/Page/ScreenWakeLockState.h>
#include <LibWebView/FileDownloader.h>
#include <LibWebView/Settings.h>
#include <LibWebView/TabPerformanceStats.h>
#include <UI/Qt/FindInPageWidget.h>
#include <UI/Qt/LocationEdit.h>
#include <UI/Qt/PermissionPromptPopover.h>
#include <UI/Qt/SessionStore.h>
#include <UI/Qt/TabGroup.h>
#include <UI/Qt/WebContentView.h>

#include <QBoxLayout>
#include <QElapsedTimer>
#include <QLabel>
#include <QMenu>
#include <QPointer>
#include <QPushButton>
#include <QToolButton>
#include <QWidget>

class QAction;
class QColorDialog;
class QDialog;
class QFileDialog;
class QMessageBox;
class QTimer;
class QVariantAnimation;

namespace Ladybird {

class BookmarkPopover;
class BrowserWindow;
enum class ChromeIcon;
class JavaScriptDialog;
class MessagePopover;

class HyperlinkLabel final : public QLabel {
public:
    AK_ALLOC_WITH_KMALLOC;

    explicit HyperlinkLabel(QWidget* parent = nullptr)
        : QLabel(parent, Qt::ToolTip | Qt::FramelessWindowHint | Qt::NoDropShadowWindowHint | Qt::WindowTransparentForInput)
    {
        setAttribute(Qt::WA_ShowWithoutActivating);
    }
};

// What a restored tab shows until it's selected: It has no view, and so no WebContent process, until then.
struct DeferredTab {
    SessionTabId session_tab_id { 0 };
    URL::URL url;
    QString title;
    QIcon favicon;
    // The history of a discarded tab, which it restores once it is selected, and the state the Hub keeps for it.
    Optional<WebView::SessionHistorySnapshot> history;
    Optional<u64> discarded_tab_state_id;
    // The memory that unloading the tab freed, which its preview and the bar it shows once it is back tell the user.
    Optional<u64> freed_memory_bytes;
};

class NotificationBar;
class Popover;
class QRCodePopover;
class PrintPreviewDialog;
class SiteSettingsPopover;
class Tab final
    : public QWidget
    , public WebView::SettingsObserver {
    Q_OBJECT

public:
    AK_ALLOC_WITH_KMALLOC;

    Tab(BrowserWindow* window, Optional<u64> hub_view_id = {});
    Tab(BrowserWindow* window, DeferredTab);
    virtual ~Tab() override;

    WebContentView& view()
    {
        VERIFY(m_view);
        return *m_view;
    }
    WebContentView const& view() const
    {
        VERIFY(m_view);
        return *m_view;
    }

    bool is_loaded() const { return m_view != nullptr; }
    // A tab that the browser unloaded to free memory, which loads again once it is selected.
    bool is_discarded() const { return !is_loaded() && m_deferred_tab->discarded_tab_state_id.has_value(); }
    Optional<u64> freed_memory_bytes() const { return is_loaded() ? Optional<u64> {} : m_deferred_tab->freed_memory_bytes; }
    // Builds the tab's view and toolbar, and restores its history, if it hasn't loaded yet.
    void ensure_loaded();
    // Has the Hub start what the tab's page needs, as the user points at the tab before selecting it.
    void warm_up_before_loading();

    URL::URL url() const;

    Optional<SessionTabId> session_tab_id() const;
    void set_session_tab_id(SessionTabId);
    void clear_session_tab_id();

    // A page that has never had a real size must be sized while hidden, so that it doesn't load into Qt's placeholder
    // geometry. Once it has had one, it keeps its size while hidden and takes the window's when it is shown again.
    bool has_had_real_size() const { return m_has_had_real_size; }
    void did_get_real_size() { m_has_had_real_size = true; }

    void navigate(URL::URL const&);
    void load_html(StringView);

    void open_file();

    void show_find_in_page();
    void print();
    void find_previous();
    void find_next();

    void request_close();
    void request_window_close_preflight(Function<void(bool)> on_complete);
    void cancel_window_close_preflight();
    Function<void()> prepare_for_window_close();

    QIcon const& favicon() const { return m_favicon; }
    QIcon tab_icon() const;
    bool is_loading() const { return m_is_loading; }
    // Whether the page being loaded has yet to respond.
    bool is_waiting_for_response() const { return m_is_loading && m_is_waiting_for_response; }
    // How strongly the tab's loading ring shows: fully while the tab loads, then fading out once it has loaded.
    qreal loading_ring_opacity() const;
    // How far the favicon has shrunk to sit inside the loading ring: it shrinks as the tab starts loading, and grows back
    // as the ring fades out.
    qreal loading_favicon_shrink() const;
    // A tab in the background whose title changes after it has loaded has news, until it is selected.
    bool needs_attention() const { return m_needs_attention; }
    void clear_attention() { m_needs_attention = false; }
    void set_needs_attention(bool needs_attention) { m_needs_attention = needs_attention; }
    QString title() const;

    QMenu* context_menu() const { return m_context_menu; }

    LocationEdit& location_edit() { return *m_location_edit; }
    WebView::TabPerformanceStats const& performance_stats() const { return m_performance_stats; }
    // The memory of the processes that render the tab, as last asked for.
    Optional<u64> memory_usage() const { return m_memory_usage; }
    // The memory the tab's processes gave back while the tab was in the background, without unloading it.
    Optional<u64> memory_released_in_background() const { return m_memory_released_in_background; }
    static QString memory_text(u64 bytes);
    // When the tab was last the selected one, for the list of open tabs.
    UnixDateTime last_activated() const { return m_last_activated; }
    void set_last_activated(UnixDateTime time) { m_last_activated = time; }
    Optional<Compositing::CompositorLayersDescription> const& compositor_layers() const { return m_compositor_layers; }

    void set_window(BrowserWindow&);
    void update_hover_label();

    void enter_report_review(Tab* tab_to_activate_on_close, Optional<QString> title = {});
    bool is_in_report_review() const { return m_report_review_navigation_listener.has_value(); }
    // Another tab stands in for one that was discarded, and takes its place wherever this tab refers to it.
    void did_replace_tab(Tab const& old_tab, Tab& new_tab);

    bool is_pinned() const { return m_is_pinned; }
    // BrowserWindow pins and unpins tabs, since it keeps each window's pinned tabs at the start of its strip.
    void set_pinned(bool);

    // BrowserWindow puts tabs in groups and takes them out, since it keeps each group's tabs side by side.
    Optional<TabGroupId> group_id() const { return m_group_id; }
    void set_group_id(Optional<TabGroupId> group_id) { m_group_id = group_id; }

    bool url_is_hidden() const { return m_location_edit->url_is_hidden(); }
    void set_url_is_hidden(bool url_is_hidden) { m_location_edit->set_url_is_hidden(url_is_hidden); }

public:
    void show_private_session_popover();
    // A QR code of the page's address, to open it on another device.
    void show_qr_code_popover();
    void show_bookmark_popover();
    void close_popovers();
    // The site settings popover, opened for the page shown, for tests to read and work.
    SiteSettingsPopover& open_site_settings_popover_for_testing();
    // What the bar after "Element blockieren" says, if it shows, and a press of one of its buttons.
    Optional<QString> element_hiding_bar_message_for_testing() const;
    bool press_element_hiding_bar_button_for_testing(QString const& label);
    // Whether the address field warns that the connection is not secure.
    bool shows_not_secure_warning() const;

    enum class FocusRingTransition : u8 {
        FadeIn,
        Immediate,
    };

public slots:
    void focus_location_editor(FocusRingTransition = FocusRingTransition::FadeIn);
    void park_location_editing();
    LocationEdit* location_edit_with_parked_editing() const { return is_loaded() && m_location_edit->has_parked_editing_session() ? m_location_edit : nullptr; }

signals:
    void title_changed(int id, QString const&);
    void favicon_changed(int id, QIcon const&);
    void audio_state_changed(int id);
    void microphone_in_use_changed();
    void loading_changed();
    void performance_stats_changed();
    void memory_usage_changed();
    void loaded();

private:
    JavaScriptDialog& javascript_dialog();

    void create_tab_shell();
    void create_tab_context_menu();
    void show_delete_cookies_dialog();
    void show_delete_site_data_dialog();
    void show_report_phishing_dialog();
    void show_passkey_prompt(WebView::PasskeyPromptRequest const&, WebView::PasskeyPromptCallback);
    void show_password_prompt(WebView::PasswordPromptRequest const&, WebView::PasswordPromptCallback);
    void open_password_offer();
    void resolve_password_offer(WebView::PasswordPromptAnswer);
    void open_field_suggestions(QMenu&, QPoint global_position);
    void initialize(Optional<u64> hub_view_id);
    FindInPageWidget& ensure_find_in_page();

    void location_edit_return_pressed(String, Optional<URL::URL>, WebView::OmniboxDestinationKind);
    void location_edit_return_pressed_after_banking_check(String, Optional<URL::URL>, WebView::OmniboxDestinationKind);
    virtual void resizeEvent(QResizeEvent*) override;
    virtual void hideEvent(QHideEvent*) override;
    virtual void showEvent(QShowEvent*) override;
    virtual bool event(QEvent*) override;
    virtual bool eventFilter(QObject*, QEvent*) override;

    virtual void tab_settings_changed() override;
    virtual void config_variable_changed(WebView::ConfigVariableID) override;

    void show_site_settings_popover();
    void refresh_site_settings_popover();
    void show_zoom_popover(QAction& zoom_level);
    void show_translation_menu();
    void show_screenshot_menu();
    void show_blocked_pop_ups_menu();

    void recreate_location_edit_icons();
    void update_chrome_style();
    void update_tab_title();
    void leave_report_review();
    void position_private_session_popover();
    QWidget& site_settings_anchor() const;
    void update_permission_prompts();
    void hide_hover_label();
    bool hover_text_belongs_on_right(QPoint pointer) const;
    QImage render_hover_text(QString const& text) const;
    void show_reload_for_settings_bar();
    void update_banking_site_bar(URL::URL const&);
    void update_web_store_bar(URL::URL const&);
    void remove_web_store_bar();
    void update_banking_window_hint_bar(URL::URL const&);
    bool ask_about_banking_window(URL::URL const&, Function<void()> continue_here);
    void open_in_banking_window(URL::URL const&);
    void remove_banking_window_hint_bar();
    void hide_reload_for_settings_bar();
    void show_hover_text();
    void show_notice(QString const&);
    void set_loading(bool);
    void update_tab_icon();
    int tab_index();
    void set_screen_wake_lock_state(Web::ScreenWakeLockState);

    QPointer<MessagePopover> m_private_session_popover;
    QPointer<SiteSettingsPopover> m_site_settings_popover;
    QPointer<PrintPreviewDialog> m_print_preview;
    void show_print_preview();
    // The site the open popover shows, which its changes apply to whatever the tab shows by then.
    Optional<URL::Origin> m_site_settings_popover_origin;
    QTimer* m_content_blocking_update_timer { nullptr };
    QTimer* m_hover_text_delay { nullptr };
    NotificationBar* m_reload_for_settings_bar { nullptr };
    NotificationBar* m_discarded_tab_bar { nullptr };
    NotificationBar* m_element_hiding_bar { nullptr };
    void show_discarded_tab_bar(Optional<u64> freed_memory_bytes);
    void hide_discarded_tab_bar();
    void show_element_hiding_bar(Vector<String> rules, bool hidden);
    void hide_element_hiding_bar();
    NotificationBar* m_banking_site_bar { nullptr };
    NotificationBar* m_web_store_bar { nullptr };
    QString m_web_store_bar_closed_for;
    NotificationBar* m_banking_window_hint_bar { nullptr };
    // The site the user closed the banking window hint on in this tab, which it is not shown again for.
    QString m_banking_window_hint_closed_for;
    QPointer<Popover> m_zoom_popover;
    QPointer<QAction> m_translate_action;
    QPointer<QMenu> m_translation_menu;
    QPointer<QMenu> m_screenshot_menu;
    QPointer<QMenu> m_field_suggestions;
    QPointer<QDialog> m_security_key_dialog;
    // The offer to save or update a password the user put off, which the key in the address bar opens again until the
    // tab leaves the site, as in Brave.
    struct PendingPasswordOffer {
        WebView::PasswordPromptRequest request;
        WebView::PasswordPromptCallback callback;
        QString site;
    };
    Optional<PendingPasswordOffer> m_pending_password_offer;
    QPointer<Popover> m_save_password_popover;
    QPointer<QDialog> m_passkey_dialog;
    QPointer<BookmarkPopover> m_bookmark_popover;
    QPointer<Tab> m_tab_to_activate_on_close;
    QPointer<LocationEdit> m_location_edit;
    QPointer<QRCodePopover> m_qr_code_popover;
    WebContentView* m_view { nullptr };
    FindInPageWidget* m_find_in_page { nullptr };
    Optional<WakeLock::DisplaySleepInhibitor> m_screen_display_sleep_inhibitor;
    BrowserWindow* m_window { nullptr };
    QString m_title;
    Optional<QString> m_fixed_title;
    Optional<u64> m_report_review_navigation_listener;
    bool m_has_loaded_report_review_page { false };
    HyperlinkLabel* m_hover_label { nullptr };
    // A short notice where link addresses show, such as that the page may not open an address. It has a label of its
    // own, which the pointer moving over links leaves alone.
    HyperlinkLabel* m_notice_label { nullptr };
    QTimer* m_notice_timer { nullptr };
    // The address of the hovered link, which shows over the bottom corner of the page that the pointer is not over.
    QString m_hover_text;
    bool m_hover_text_is_on_right { false };
    // Whether the view stacks the hover text above the page itself, in place of the hover label.
    bool m_hover_text_is_over_page { false };
    QIcon m_favicon;
    bool m_is_loading { false };
    bool m_needs_attention { false };
    bool m_is_waiting_for_response { false };
    QElapsedTimer m_load_started_clock;
    QElapsedTimer m_load_finished_clock;
    bool m_has_had_real_size { false };
    bool m_is_updating_chrome_style { false };

    QMenu* m_context_menu { nullptr };
    QMenu* m_select_dropdown { nullptr };

    QAction* m_pin_tab_action { nullptr };
    WebView::TabPerformanceStats m_performance_stats;
    Optional<u64> m_memory_usage;
    Optional<u64> m_memory_released_in_background;
    UnixDateTime m_last_activated { UnixDateTime::now() };
    Optional<Compositing::CompositorLayersDescription> m_compositor_layers;

    JavaScriptDialog* m_javascript_dialog { nullptr };
    Function<void(bool)> m_before_unload_completion;
    QPointer<QColorDialog> m_color_picker_dialog;
    QPointer<QDialog> m_date_picker_dialog;
    QPointer<QFileDialog> m_file_picker_dialog;
    QPointer<QMessageBox> m_external_url_confirmation_dialog;
    QPointer<QDialog> m_extension_permission_dialog;
    PermissionPromptQueue m_permission_prompts;

    bool m_suppress_javascript_dialogs_until_navigation { false };
    // The dialogs the current document has shown, and whether the user stopped it from showing more.
    u64 m_javascript_dialogs_shown_by_document { 0 };
    bool m_javascript_dialogs_blocked_for_document { false };
    bool m_already_requested_close { false };
    bool m_preserve_close_retry_state_on_dialog_dismissal { false };
    bool m_window_is_closing { false };
    bool m_is_pinned { false };
    Optional<TabGroupId> m_group_id;

    Optional<SessionTabId> m_session_tab_id;
    Optional<DeferredTab> m_deferred_tab;
    bool m_has_warmed_up { false };
};

}
