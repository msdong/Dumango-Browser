/*
 * Copyright (c) 2023, Cameron Youell <cameronyouell@gmail.com>
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/ScopeGuard.h>
#include <AK/StringView.h>
#include <AK/kmalloc.h>
#include <LibURL/InternalURLs.h>
#include <LibURL/URL.h>
#include <LibWebView/BankingSites.h>
#include <LibWebView/URL.h>
#include <UI/Qt/Application.h>
#include <UI/Qt/Autocomplete.h>
#include <UI/Qt/ChromeStyle.h>
#include <UI/Qt/Icon.h>
#include <LibWebView/OmniboxAnswer.h>
#include <UI/Qt/LocationEdit.h>
#include <UI/Qt/Menu.h>
#include <UI/Qt/Motion.h>
#include <UI/Qt/StringUtils.h>
#include <UI/Qt/SystemAppearance.h>
#include <UI/Qt/Theme.h>

#include <QAction>
#include <QApplication>
#include <QClipboard>
#include <QDynamicPropertyChangeEvent>
#include <QEasingCurve>
#include <QGraphicsEffect>
#include <QGuiApplication>
#include <QKeyEvent>
#include <QLabel>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QPalette>
#include <QResizeEvent>
#include <QStyle>
#include <QStyleHints>
#include <QTextLayout>
#include <QTimer>
#include <QToolButton>
#include <QVariantAnimation>

namespace Ladybird {

static constexpr qreal LOCATION_BUTTON_RADIUS = 5;
static constexpr int SITE_SETTINGS_KNOB_SLIDE_DURATION_MS = 240;

// A button in the field looks pressed while the panel it opened is up. The property also selects that look in the style
// sheet of the site settings button.
static constexpr char const* PANEL_OPEN_PROPERTY = "panelOpen";

// The popover or menu that a button in the field opened knows that button by this property.
static constexpr char const* PANEL_BUTTON_PROPERTY = "ladybirdPanelButton";

// A button in the field, or the "Not secure" pill in place of the site settings button, looks pressed for as long as
// its panel is open.
// NB: It is not a checkable button, as a click would toggle it on its own while the panel closes on that same press.
static void set_panel_open(QToolButton& button, bool open)
{
    if (button.property(PANEL_OPEN_PROPERTY).toBool() == open)
        return;
    button.setProperty(PANEL_OPEN_PROPERTY, open);
    button.style()->unpolish(&button);
    button.style()->polish(&button);
    button.update();
}

class LocationActionButton final : public QToolButton {
public:
    AK_ALLOC_WITH_KMALLOC;

    explicit LocationActionButton(QWidget* parent)
        : QToolButton(parent)
    {
        QObject::connect(&m_motion_animation, &QVariantAnimation::valueChanged, this, [this] { update(); });
    }

    void play_motion(LocationEdit::TrailingActionMotion motion, QIcon previous_icon)
    {
        m_motion = motion;
        m_previous_icon = AK::move(previous_icon);
        m_motion_animation.stop();
        m_motion_animation.setStartValue(0.0);
        m_motion_animation.setEndValue(1.0);
        m_motion_animation.setDuration(motion == LocationEdit::TrailingActionMotion::Pop ? POP_DURATION_MS : FADE_DURATION_MS);
        m_motion_animation.start();
    }

private:
    static constexpr int POP_DURATION_MS = 220;
    static constexpr qreal POP_SCALE = 0.12;
    static constexpr qreal POP_PEAK_AT = 0.45;
    static constexpr int FADE_DURATION_MS = 160;

    virtual void paintEvent(QPaintEvent*) override
    {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing, true);

        auto looks_pressed = isDown() || property(PANEL_OPEN_PROPERTY).toBool();
        if (looks_pressed || underMouse()) {
            painter.setPen(Qt::NoPen);
            painter.setBrush(looks_pressed ? Theme::panel().pressed : Theme::chrome(*this).hover);
            painter.drawRoundedRect(QRectF(rect()), LOCATION_BUTTON_RADIUS, LOCATION_BUTTON_RADIUS);
        }

        auto icon_rect = QRect(
            (width() - iconSize().width()) / 2,
            (height() - iconSize().height()) / 2,
            iconSize().width(),
            iconSize().height());
        auto mode = isEnabled() ? QIcon::Normal : QIcon::Disabled;
        auto state = isDown() ? QIcon::On : QIcon::Off;

        if (m_motion_animation.state() == QAbstractAnimation::Running) {
            auto progress = m_motion_animation.currentValue().toReal();
            if (m_motion == LocationEdit::TrailingActionMotion::Fade) {
                painter.setOpacity(1 - progress);
                m_previous_icon.paint(&painter, icon_rect, Qt::AlignCenter, mode, state);
                painter.setOpacity(progress);
            } else {
                painter.setRenderHint(QPainter::SmoothPixmapTransform, true);
                auto scale = 1 + (POP_SCALE * Motion::there_and_back(progress, POP_PEAK_AT));
                auto center = QRectF(icon_rect).center();
                painter.translate(center);
                painter.scale(scale, scale);
                painter.translate(-center);
            }
        }
        icon().paint(&painter, icon_rect, Qt::AlignCenter, mode, state);
    }

    LocationEdit::TrailingActionMotion m_motion { LocationEdit::TrailingActionMotion::Pop };
    QIcon m_previous_icon;
    QVariantAnimation m_motion_animation;
};

// The focused field is ringed in the accent color: a crisp line right outside its edge, inside a wider, softer ring.
// The effect draws outside the field's bounds, where a style sheet cannot.
class FocusRingEffect final : public QGraphicsEffect {
public:
    AK_ALLOC_WITH_KMALLOC;

    using QGraphicsEffect::QGraphicsEffect;

    void set_opacity(qreal opacity)
    {
        m_opacity = opacity;
        // NB: An enabled effect renders the field offscreen on every repaint, even when the ring is invisible.
        setEnabled(opacity > 0);
        update();
    }

private:
    static constexpr qreal OUTER_RING_WIDTH = 2;

    virtual QRectF boundingRectFor(QRectF const& rect) const override
    {
        auto outset = 1 + OUTER_RING_WIDTH;
        return rect.adjusted(-outset, -outset, outset, outset);
    }

    virtual void draw(QPainter* painter) override
    {
        QPoint offset;
        auto source = sourcePixmap(Qt::LogicalCoordinates, &offset);
        painter->drawPixmap(offset, source);

        auto field_rect = sourceBoundingRect(Qt::LogicalCoordinates);
        auto radius = static_cast<qreal>(ChromeStyle::LOCATION_EDIT_CORNER_RADIUS);

        painter->save();
        painter->setRenderHint(QPainter::Antialiasing, true);
        painter->setOpacity(m_opacity);
        painter->setBrush(Qt::NoBrush);

        auto outer_rect = field_rect.adjusted(-1 - (OUTER_RING_WIDTH / 2), -1 - (OUTER_RING_WIDTH / 2), 1 + (OUTER_RING_WIDTH / 2), 1 + (OUTER_RING_WIDTH / 2));
        auto outer_radius = radius + 1 + (OUTER_RING_WIDTH / 2);
        painter->setPen(QPen(Theme::focus_ring(), OUTER_RING_WIDTH));
        painter->drawRoundedRect(outer_rect, outer_radius, outer_radius);

        auto inner_rect = field_rect.adjusted(-0.5, -0.5, 0.5, 0.5);
        painter->setPen(QPen(Theme::focus_edge(), 1));
        painter->drawRoundedRect(inner_rect, radius + 0.5, radius + 0.5);
        painter->restore();
    }

    qreal m_opacity { 0 };
};

static int qstring_offset_for_byte_offset(String const& text, size_t byte_offset)
{
    auto prefix = text.bytes_as_string_view().substring_view(0, byte_offset);
    return static_cast<int>(qstring_from_ak_string(prefix).length());
}

// The leading icon and the text start this far in from the field's leading edge, so the text stays in place, except
// after the wider "Not secure" pill, which the text follows. The suggestion rows draw their icons and titles on the
// same columns.
static constexpr int LOCATION_LEADING_ICON_X = 10;
static constexpr int LOCATION_TEXT_X = 36;
static constexpr int LOCATION_TRAILING_EDGE_MARGIN = 3;
// The style sheet pads the field by this much.
static constexpr int LOCATION_TEXT_PADDING = 8;
// NB: QLineEdit draws its text inside its 1 px border, its padding and its text margins, and 2 px further in.
static constexpr int LOCATION_TEXT_MARGIN_FOR_TEXT_X = LOCATION_TEXT_X - 1 - LOCATION_TEXT_PADDING - 2;
static constexpr int LOCATION_TRAILING_ITEM_GAP = 6;
static constexpr int LOCATION_LEADING_ITEM_GAP = 6;
static constexpr int LOCATION_TRAILING_ACTION_WIDTH = 24;
static constexpr int LOCATION_SITE_SETTINGS_BUTTON_WIDTH = 26;
static constexpr int LOCATION_TRAILING_ACTION_HEIGHT = 22;
static constexpr int LOCATION_PILL_HEIGHT = 22;
static constexpr int LOCATION_PILL_HORIZONTAL_PADDING = 16;
// The zoom chip is at least wide enough for any zoom level up to 999%, so it keeps its width as the level changes.
static constexpr int LOCATION_ZOOM_CHIP_MIN_WIDTH = 54;
static constexpr int LOCATION_ZOOM_CHIP_GAP = 3;
// The translate button's pulse while a download runs: one breath, and how far it fades.
static constexpr int TRANSLATE_PULSE_DURATION_MS = 1600;
static constexpr qreal TRANSLATE_PULSE_MINIMUM_OPACITY = 0.3;
static constexpr int IN_USE_CHIP_COLLAPSE_DELAY_MS = 4000;
static constexpr int IN_USE_CHIP_ICON_ONLY_WIDTH = 30;
static constexpr int IN_USE_CHIP_ICON_SIZE = 16;
static constexpr int IN_USE_CHIP_ICON_TEXT_GAP = 4;

// A chip that says the page is using something of the user's, such as their location. It says so in words at first,
// then shrinks to its icon. While the field has no room for its words, it shows only its icon, and its text stays its
// accessible name.
class InUseChip final : public QToolButton {
public:
    AK_ALLOC_WITH_KMALLOC;

    InUseChip(QWidget* parent, ChromeIcon icon, QString const& text, QString const& tool_tip)
        : QToolButton(parent)
        , m_icon(icon)
        , m_collapse_timer(new QTimer(this))
    {
        setObjectName("LadybirdInUseChip");
        setIconSize({ IN_USE_CHIP_ICON_SIZE, IN_USE_CHIP_ICON_SIZE });
        setText(text);
        setToolTip(tool_tip);
        setFixedHeight(LOCATION_PILL_HEIGHT);
        setAutoRaise(true);
        setFocusPolicy(Qt::NoFocus);
        setCursor(Qt::ArrowCursor);
        update_form();
        hide();

        m_collapse_timer->setSingleShot(true);
        m_collapse_timer->setInterval(IN_USE_CHIP_COLLAPSE_DELAY_MS);
        QObject::connect(m_collapse_timer, &QTimer::timeout, this, [this] {
            m_says_in_words = false;
            update_form();
            if (on_size_change)
                on_size_change();
        });
    }

    void set_in_use(bool in_use)
    {
        if (in_use == !isHidden())
            return;

        m_says_in_words = in_use;
        update_form();
        setVisible(in_use);
        if (in_use)
            m_collapse_timer->start();
        else
            m_collapse_timer->stop();

        if (on_size_change)
            on_size_change();
    }

    void set_words_fit(bool words_fit)
    {
        m_words_fit = words_fit;
        update_form();
    }

    // How much wider the chip would be, were it to say what it means in words where it now shows only its icon.
    int width_missing_for_words() const
    {
        if (isHidden() || !m_says_in_words)
            return 0;
        return width_in_words() - width();
    }

    // How much wider the chip is than its icon alone.
    int width_beyond_icon() const
    {
        if (isHidden())
            return 0;
        return width() - IN_USE_CHIP_ICON_ONLY_WIDTH;
    }

    void update_icon(QPalette const& palette)
    {
        setIcon(create_chrome_icon(m_icon, palette));
    }

    // Asks the field to make room for the chip as it shows, shrinks or hides.
    Function<void()> on_size_change;

private:
    int width_in_words() const
    {
        ensurePolished();
        return fontMetrics().horizontalAdvance(text()) + IN_USE_CHIP_ICON_SIZE + IN_USE_CHIP_ICON_TEXT_GAP + LOCATION_PILL_HORIZONTAL_PADDING;
    }

    void update_form()
    {
        if (m_says_in_words && m_words_fit) {
            setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
            setFixedWidth(width_in_words());
        } else {
            setToolButtonStyle(Qt::ToolButtonIconOnly);
            setFixedWidth(IN_USE_CHIP_ICON_ONLY_WIDTH);
        }
    }

    ChromeIcon m_icon;
    QTimer* m_collapse_timer { nullptr };
    bool m_says_in_words { false };
    bool m_words_fit { true };
};

LocationEdit::LocationEdit(QWidget* parent, WebView::Settings& settings, NonnullOwnPtr<WebView::OmniboxSuggestionProvider> suggestion_provider)
    : NativeTextEditingLineEdit(parent)
    , WebView::SettingsObserver(settings)
    , m_settings(settings)
    , m_omnibox(AK::move(suggestion_provider))
    , m_autocomplete(new Autocomplete(this))
{
    setObjectName("LadybirdLocationEdit");
    setMinimumHeight(28);
    update_chrome_style();

    m_focus_ring_effect = new FocusRingEffect(this);
    setGraphicsEffect(m_focus_ring_effect);
    update_focus_ring(0);

    m_focus_ring_animation = new QVariantAnimation(this);
    m_focus_ring_animation->setDuration(Motion::FAST);
    m_focus_ring_animation->setEasingCurve(Motion::enter_easing());
    connect(m_focus_ring_animation, &QVariantAnimation::valueChanged, this, [this](QVariant const& value) {
        update_focus_ring(value.toReal());
    });

    m_leading_icon_button = new QToolButton(this);
    m_leading_icon_button->setObjectName("LadybirdLocationIcon");
    m_leading_icon_button->setIconSize({ 16, 16 });
    m_leading_icon_button->setFixedSize(LOCATION_SITE_SETTINGS_BUTTON_WIDTH, LOCATION_PILL_HEIGHT);
    m_leading_icon_button->setAutoRaise(true);
    m_leading_icon_button->setFocusPolicy(Qt::NoFocus);
    m_leading_icon_button->setCursor(Qt::ArrowCursor);
    m_leading_icon_button->hide();
    connect(m_leading_icon_button, &QToolButton::clicked, this, [this] {
        if (on_site_settings_requested)
            on_site_settings_requested();
    });

    m_trailing_action_button = new LocationActionButton(this);
    m_trailing_action_button->setObjectName("LadybirdLocationAction");
    m_trailing_action_button->setToolButtonStyle(Qt::ToolButtonIconOnly);
    m_trailing_action_button->setIconSize({ 16, 16 });
    m_trailing_action_button->setFixedSize(LOCATION_TRAILING_ACTION_WIDTH, LOCATION_TRAILING_ACTION_HEIGHT);
    m_trailing_action_button->setAutoRaise(true);
    m_trailing_action_button->setFocusPolicy(Qt::NoFocus);
    m_trailing_action_button->setCursor(Qt::ArrowCursor);
    m_trailing_action_button->hide();

    m_translate_button = new LocationActionButton(this);
    m_translate_button->setObjectName("LadybirdLocationTranslate");
    m_translate_button->setToolButtonStyle(Qt::ToolButtonIconOnly);
    m_translate_button->setIconSize({ 16, 16 });
    m_translate_button->setFixedSize(LOCATION_TRAILING_ACTION_WIDTH, LOCATION_TRAILING_ACTION_HEIGHT);
    m_translate_button->setAutoRaise(true);
    m_translate_button->setFocusPolicy(Qt::NoFocus);
    m_translate_button->setCursor(Qt::ArrowCursor);
    m_translate_button->hide();
    // The button pulses while a download it needs runs, since the download doesn't say how far along it is.
    m_translate_opacity = new QGraphicsOpacityEffect(m_translate_button);
    m_translate_opacity->setEnabled(false);
    m_translate_button->setGraphicsEffect(m_translate_opacity);
    m_translate_pulse = new QVariantAnimation(this);
    m_translate_pulse->setDuration(TRANSLATE_PULSE_DURATION_MS);
    m_translate_pulse->setKeyValueAt(0, 1.0);
    m_translate_pulse->setKeyValueAt(0.5, TRANSLATE_PULSE_MINIMUM_OPACITY);
    m_translate_pulse->setKeyValueAt(1, 1.0);
    m_translate_pulse->setEasingCurve(QEasingCurve::InOutSine);
    m_translate_pulse->setLoopCount(-1);
    connect(m_translate_pulse, &QVariantAnimation::valueChanged, this, [this](QVariant const& value) {
        m_translate_opacity->setOpacity(value.toReal());
    });
    connect(m_translate_button, &QToolButton::clicked, this, [this] {
        if (on_translate_requested)
            on_translate_requested();
    });

    m_screenshot_button = new LocationActionButton(this);
    m_screenshot_button->setObjectName("LadybirdLocationScreenshot");
    m_screenshot_button->setToolButtonStyle(Qt::ToolButtonIconOnly);
    m_screenshot_button->setIconSize({ 16, 16 });
    m_screenshot_button->setFixedSize(LOCATION_TRAILING_ACTION_WIDTH, LOCATION_TRAILING_ACTION_HEIGHT);
    m_screenshot_button->setAutoRaise(true);
    m_screenshot_button->setFocusPolicy(Qt::NoFocus);
    m_screenshot_button->setCursor(Qt::ArrowCursor);
    m_screenshot_button->setToolTip(QStringLiteral("Screenshot aufnehmen"));
    m_screenshot_button->setAccessibleName(QStringLiteral("Screenshot aufnehmen"));
    m_screenshot_button->hide();
    connect(m_screenshot_button, &QToolButton::clicked, this, [this] {
        if (on_screenshot_requested)
            on_screenshot_requested();
    });

    m_install_app_button = new LocationActionButton(this);
    m_install_app_button->setObjectName("LadybirdLocationInstallApp");
    m_install_app_button->setToolButtonStyle(Qt::ToolButtonIconOnly);
    m_install_app_button->setIconSize({ 16, 16 });
    m_install_app_button->setFixedSize(LOCATION_TRAILING_ACTION_WIDTH, LOCATION_TRAILING_ACTION_HEIGHT);
    m_install_app_button->setAutoRaise(true);
    m_install_app_button->setFocusPolicy(Qt::NoFocus);
    m_install_app_button->setCursor(Qt::ArrowCursor);
    m_install_app_button->setToolTip(QStringLiteral("Als App installieren"));
    m_install_app_button->setAccessibleName(QStringLiteral("Als App installieren"));
    m_install_app_button->hide();
    connect(m_install_app_button, &QToolButton::clicked, this, [this] {
        if (on_install_web_app_requested)
            on_install_web_app_requested();
    });

    // A key that reopens the offer to save the password the user signed in with, after they put it off, as in Brave.
    m_password_offer_button = new LocationActionButton(this);
    m_password_offer_button->setObjectName("LadybirdLocationPasswordOffer");
    m_password_offer_button->setToolButtonStyle(Qt::ToolButtonIconOnly);
    m_password_offer_button->setIconSize({ 16, 16 });
    m_password_offer_button->setFixedSize(LOCATION_TRAILING_ACTION_WIDTH, LOCATION_TRAILING_ACTION_HEIGHT);
    m_password_offer_button->setAutoRaise(true);
    m_password_offer_button->setFocusPolicy(Qt::NoFocus);
    m_password_offer_button->setCursor(Qt::ArrowCursor);
    m_password_offer_button->setToolTip(QStringLiteral("Passwort speichern"));
    m_password_offer_button->setAccessibleName(QStringLiteral("Passwort speichern"));
    m_password_offer_button->hide();
    connect(m_password_offer_button, &QToolButton::clicked, this, [this] {
        if (on_password_offer_requested)
            on_password_offer_requested();
    });

    m_blocked_pop_ups_button = new LocationActionButton(this);
    m_blocked_pop_ups_button->setObjectName("LadybirdLocationBlockedPopUps");
    m_blocked_pop_ups_button->setToolButtonStyle(Qt::ToolButtonIconOnly);
    m_blocked_pop_ups_button->setIconSize({ 16, 16 });
    m_blocked_pop_ups_button->setFixedSize(LOCATION_TRAILING_ACTION_WIDTH, LOCATION_TRAILING_ACTION_HEIGHT);
    m_blocked_pop_ups_button->setAutoRaise(true);
    m_blocked_pop_ups_button->setFocusPolicy(Qt::NoFocus);
    m_blocked_pop_ups_button->setCursor(Qt::ArrowCursor);
    m_blocked_pop_ups_button->hide();
    connect(m_blocked_pop_ups_button, &QToolButton::clicked, this, [this] {
        if (on_blocked_pop_ups_requested)
            on_blocked_pop_ups_requested();
    });

    m_reader_view_button = new LocationActionButton(this);
    m_reader_view_button->setObjectName("LadybirdLocationReaderView");
    m_reader_view_button->setToolButtonStyle(Qt::ToolButtonIconOnly);
    m_reader_view_button->setIconSize({ 16, 16 });
    m_reader_view_button->setFixedSize(LOCATION_TRAILING_ACTION_WIDTH, LOCATION_TRAILING_ACTION_HEIGHT);
    m_reader_view_button->setAutoRaise(true);
    m_reader_view_button->setFocusPolicy(Qt::NoFocus);
    m_reader_view_button->setCursor(Qt::ArrowCursor);
    m_reader_view_button->hide();
    connect(m_reader_view_button, &QToolButton::clicked, this, [this] {
        if (on_reader_view_requested)
            on_reader_view_requested();
    });

    // While the text is inline completed to a page, the page's title stands where the bookmark star does.
    m_completion_title = new QLabel(this);
    m_completion_title->setObjectName("LadybirdLocationCompletionTitle");
    m_completion_title->setAttribute(Qt::WA_TransparentForMouseEvents);
    auto completion_title_font = m_completion_title->font();
    completion_title_font.setPixelSize(13);
    m_completion_title->setFont(completion_title_font);
    m_completion_title->hide();

    m_zoom_indicator_button = new QToolButton(this);
    m_zoom_indicator_button->setObjectName("LadybirdLocationZoomIndicator");
    m_zoom_indicator_button->setToolButtonStyle(Qt::ToolButtonTextOnly);
    m_zoom_indicator_button->setFixedHeight(LOCATION_PILL_HEIGHT);
    m_zoom_indicator_button->setAutoRaise(true);
    m_zoom_indicator_button->setFocusPolicy(Qt::NoFocus);
    m_zoom_indicator_button->setCursor(Qt::ArrowCursor);
    m_zoom_indicator_button->hide();
    m_zoom_indicator_opacity = new QGraphicsOpacityEffect(m_zoom_indicator_button);
    m_zoom_indicator_button->setGraphicsEffect(m_zoom_indicator_opacity);
    m_zoom_indicator_fade = new QVariantAnimation(this);
    m_zoom_indicator_fade->setDuration(Motion::FAST);
    m_zoom_indicator_fade->setEndValue(1.0);
    connect(m_zoom_indicator_fade, &QVariantAnimation::valueChanged, this, [this](QVariant const& value) {
        m_zoom_indicator_opacity->setOpacity(value.toReal());
    });
    connect(m_zoom_indicator_fade, &QVariantAnimation::finished, this, [this] {
        if (m_zoom_indicator_opacity->opacity() > 0)
            return;
        m_zoom_indicator_button->hide();
        update_text_margins();
        update_trailing_item_positions();
    });
    connect(m_zoom_indicator_button, &QToolButton::clicked, this, [this] {
        if (on_zoom_requested)
            on_zoom_requested();
    });

    m_location_in_use_chip = new InUseChip(this, ChromeIcon::Location, "Standort wird verwendet", "Diese Seite verwendet Ihren Standort");
    m_microphone_in_use_chip = new InUseChip(this, ChromeIcon::Microphone, "Mikrofon wird verwendet", "Diese Seite verwendet Ihr Mikrofon");
    m_camera_in_use_chip = new InUseChip(this, ChromeIcon::Camera, "Kamera wird verwendet", "Diese Seite verwendet Ihre Kamera");
    m_screen_shared_chip = new InUseChip(this, ChromeIcon::ScreenShare, "Bildschirm wird geteilt", "Diese Seite sieht Ihren Bildschirm");
    for (auto* chip : { m_location_in_use_chip, m_microphone_in_use_chip, m_camera_in_use_chip, m_screen_shared_chip }) {
        chip->on_size_change = [this] {
            update_text_margins();
            update_trailing_item_positions();
        };
        connect(chip, &QToolButton::clicked, this, [this] {
            if (on_site_settings_requested)
                on_site_settings_requested();
        });
    }
    update_in_use_chip_icons();

    for (auto* button : { m_leading_icon_button, m_trailing_action_button, m_translate_button, m_reader_view_button, m_screenshot_button, m_blocked_pop_ups_button, m_install_app_button, m_password_offer_button, m_zoom_indicator_button, static_cast<QToolButton*>(m_location_in_use_chip), static_cast<QToolButton*>(m_microphone_in_use_chip), static_cast<QToolButton*>(m_camera_in_use_chip), static_cast<QToolButton*>(m_screen_shared_chip) })
        button->installEventFilter(this);

    update_text_margins();
    setPlaceholderText("Suchen oder Adresse eingeben");
    update_location_icon();

    m_omnibox.on_display_change = [this](WebView::Omnibox::Display const& display) {
        auto display_text = qstring_from_ak_string(display.text);
        if (text() != display_text)
            setText(display_text);

        if (display.selection_start.has_value()) {
            auto selection_start = qstring_offset_for_byte_offset(display.text, *display.selection_start);
            auto selection_length = static_cast<int>(display_text.length()) - selection_start;
            setCursorPosition(static_cast<int>(display_text.length()));
            cursorBackward(true, selection_length);
        } else {
            deselect();
            setCursorPosition(static_cast<int>(display_text.length()));
        }
        update_completion_title();
    };

    m_omnibox.on_suggestions_change = [this] {
        update_completion_title();
    };

    m_omnibox.on_popup_change = [this] {
        auto const& popup = m_omnibox.popup();
        if (!popup.is_visible) {
            m_autocomplete->close();
            return;
        }
        m_autocomplete->show_with_suggestions(popup.suggestions, popup.selected_suggestion);
    };

    m_omnibox.on_selection_change = [this] {
        m_autocomplete->set_selected_suggestion(m_omnibox.popup().selected_suggestion);
        update_location_icon();
    };

    m_omnibox.on_commit = [this](String const& input) {
        auto destination_kind = m_omnibox.destination_kind_for_last_commit();
        auto input_text = qstring_from_ak_string(input);
        if (text() != input_text)
            setText(input_text);

        clearFocus();

        auto ctrl_held = QApplication::keyboardModifiers() & Qt::ControlModifier;
        auto append_tld = ctrl_held ? WebView::AppendTLD::Yes : WebView::AppendTLD::No;

        auto url = WebView::url_for_omnibox_destination(input, destination_kind, m_settings.search_engine_settings().engine, append_tld);
        auto classified_input = WebView::classify_user_input(input, append_tld);
        if (destination_kind == WebView::OmniboxDestinationKind::Search
            || classified_input.classification != WebView::UserInputClassification::ExternalURL)
            set_url(url);

        if (on_navigation)
            on_navigation(input, AK::move(url), destination_kind);
    };

    connect(m_autocomplete, &Autocomplete::suggestion_clicked, this, [this](int suggestion_index) {
        m_omnibox.suggestion_clicked(static_cast<size_t>(suggestion_index));
    });

    connect(m_autocomplete, &Autocomplete::dismissed, this, [this] {
        m_omnibox.popup_dismissed();
    });

    connect(this, &QLineEdit::textEdited, this, [this] {
        if (m_url_is_hidden)
            m_has_user_edited_hidden_url = true;

        bool cursor_at_end = !hasSelectedText() && cursorPosition() == text().length();
        m_omnibox.text_edited(ak_string_from_qstring(text()), cursor_at_end);
        // NB: Calculations and conversions are worked out here, on this device, for the text as typed.
        m_autocomplete->set_answer(WebView::omnibox_answer_for(ak_string_from_qstring(text())));
        update_completion_title();
    });

    connect(this, &QLineEdit::textChanged, this, [this] {
        highlight_location();
        update_location_icon();
    });

    connect(this, &QLineEdit::cursorPositionChanged, this, [this](int, int new_position) {
        // A selection reaching the end of the text (an inline completion, select-all on focus) still
        // counts as "at the end": replacing it appends, and completions may be applied over it.
        bool at_end = new_position == text().length()
            || (hasSelectedText() && selectionEnd() == text().length());
        m_omnibox.cursor_moved(at_end);
    });

    connect(&SystemAppearance::the(), &SystemAppearance::interface_appearance_changed, this, [this] {
        schedule_chrome_style_update();
    });
}

QWidget& LocationEdit::trailing_action_button() const
{
    return *m_trailing_action_button;
}

QWidget& LocationEdit::site_settings_button() const
{
    return *m_leading_icon_button;
}

void LocationEdit::set_trailing_action(QAction* action)
{
    m_trailing_action_button->setDefaultAction(action);
    update_trailing_action_visibility();
}

void LocationEdit::animate_trailing_action_change(TrailingActionMotion motion, Function<void()> const& change)
{
    auto previous_icon = m_trailing_action_button->icon();
    change();
    // NB: The action's icon is replaced as the change takes effect, and the button takes it up at once.
    if (SystemAppearance::prefers_reduced_motion() || m_trailing_action_button->icon().cacheKey() == previous_icon.cacheKey())
        return;
    static_cast<LocationActionButton*>(m_trailing_action_button)->play_motion(motion, AK::move(previous_icon));
}

void LocationEdit::follow_site_settings_popover(QWidget& popover)
{
    if (m_site_settings_popover == &popover)
        return;
    m_site_settings_popover = &popover;
    popover.installEventFilter(this);
}

static void follow_panel(LocationEdit& edit, QWidget& panel, QToolButton& button)
{
    if (panel.property(PANEL_BUTTON_PROPERTY).value<QObject*>() == &button)
        return;
    panel.setProperty(PANEL_BUTTON_PROPERTY, QVariant::fromValue<QObject*>(&button));
    panel.installEventFilter(&edit);
    set_panel_open(button, panel.isVisible());
}

void LocationEdit::follow_bookmark_popover(QWidget& popover)
{
    follow_panel(*this, popover, *m_trailing_action_button);
}

void LocationEdit::follow_translation_menu(QWidget& menu)
{
    follow_panel(*this, menu, *m_translate_button);
}

void LocationEdit::follow_screenshot_menu(QWidget& menu)
{
    follow_panel(*this, menu, *m_screenshot_button);
}

void LocationEdit::slide_site_settings_knobs(qreal travel)
{
    if (!m_site_settings_knob_animation) {
        m_site_settings_knob_animation = new QVariantAnimation(this);
        m_site_settings_knob_animation->setDuration(SITE_SETTINGS_KNOB_SLIDE_DURATION_MS);
        m_site_settings_knob_animation->setEasingCurve(Motion::move_easing());
        QObject::connect(m_site_settings_knob_animation, &QVariantAnimation::valueChanged, this, [this](QVariant const& value) {
            m_site_settings_knob_travel = value.toReal();
            if (m_shows_site_settings_button)
                m_leading_icon_button->setIcon(create_site_settings_icon(Theme::chrome_palette(*this), m_site_settings_knob_travel));
        });
    }

    m_site_settings_knob_animation->stop();
    if (SystemAppearance::prefers_reduced_motion()) {
        m_site_settings_knob_travel = travel;
        update_location_icon();
        return;
    }
    m_site_settings_knob_animation->setStartValue(m_site_settings_knob_travel);
    m_site_settings_knob_animation->setEndValue(travel);
    m_site_settings_knob_animation->start();
}

// The bookmark star is about the page, so it stands aside while the text is being edited, and for a new tab, which has
// no page yet.
void LocationEdit::update_trailing_action_visibility()
{
    m_trailing_action_button->setVisible(m_trailing_action_button->defaultAction() && !m_is_editing_location && !m_url_is_hidden);
    update_translate_button();
    update_reader_view_button();
    update_screenshot_button();
    update_blocked_pop_ups_button();
    update_install_app_button();
    update_password_offer_button();
    update_zoom_indicator();
    update_text_margins();
    update_trailing_item_positions();
}

void LocationEdit::update_completion_title()
{
    auto title = m_is_editing_location ? m_omnibox.completion_title() : OptionalNone {};
    if (title.has_value()) {
        // NB: The field's style sheet would color the title as the text it follows.
        m_completion_title->setStyleSheet(qformatted("color: {}; background: transparent;", ChromeStyle::style_sheet_color(Theme::chrome(*this).muted)));
        auto maximum_width = width() / 3;
        m_completion_title->setText(m_completion_title->fontMetrics().elidedText(qstring_from_ak_string(*title), Qt::ElideRight, maximum_width));
        m_completion_title->adjustSize();
    }
    m_completion_title->setVisible(title.has_value());
    update_location_icon();
    update_text_margins();
    update_trailing_item_positions();
}

QAction* LocationEdit::trailing_action() const
{
    return m_trailing_action_button->defaultAction();
}

void LocationEdit::set_translate_action(QAction* action)
{
    if (m_translate_action == action)
        return;
    if (m_translate_action)
        QObject::disconnect(m_translate_action, nullptr, this, nullptr);
    m_translate_action = action;
    if (m_translate_action)
        connect(m_translate_action, &QAction::changed, this, &LocationEdit::update_translate_button);
    update_translate_button();
}

void LocationEdit::set_reader_view_state(bool available, bool active)
{
    if (m_reader_view_available == available && m_reader_view_active == active)
        return;
    m_reader_view_available = available;
    m_reader_view_active = active;
    update_reader_view_button();
}

// Like the translate button, the reader view's button is about the page, so it stands aside while the text is edited.
void LocationEdit::update_reader_view_button()
{
    if (!m_reader_view_button)
        return;

    auto visible = (m_reader_view_available || m_reader_view_active) && !m_is_editing_location && !m_url_is_hidden;
    auto color = m_reader_view_active ? Theme::accent() : Theme::chrome(*this).icon;
    m_reader_view_button->setIcon(create_chrome_icon(ChromeIcon::Document, color));
    m_reader_view_button->setToolTip(m_reader_view_active ? QStringLiteral("Leseansicht beenden (Strg+Alt+R)") : QStringLiteral("Leseansicht (Strg+Alt+R)"));
    m_reader_view_button->setAccessibleName(m_reader_view_active ? QStringLiteral("Leseansicht beenden") : QStringLiteral("Leseansicht"));

    if (m_reader_view_button->isHidden() != visible)
        return;
    m_reader_view_button->setVisible(visible);
    update_text_margins();
    update_trailing_item_positions();
}

QWidget& LocationEdit::translate_button() const
{
    return *m_translate_button;
}

QWidget& LocationEdit::screenshot_button() const
{
    return *m_screenshot_button;
}

QWidget& LocationEdit::blocked_pop_ups_button() const
{
    return *m_blocked_pop_ups_button;
}

void LocationEdit::set_can_install_web_app(bool can_install)
{
    if (m_can_install_web_app == can_install)
        return;
    m_can_install_web_app = can_install;
    update_install_app_button();
}

// The install button is about the page too, and stands aside while the text is edited.
void LocationEdit::update_install_app_button()
{
    if (!m_install_app_button)
        return;

    auto visible = m_can_install_web_app && !m_is_editing_location && !m_url_is_hidden;
    m_install_app_button->setIcon(create_chrome_icon(ChromeIcon::InstallApp, Theme::chrome(*this).icon));

    if (m_install_app_button->isHidden() != visible)
        return;
    m_install_app_button->setVisible(visible);
    update_text_margins();
    update_trailing_item_positions();
}

void LocationEdit::set_password_offer_pending(bool pending)
{
    if (m_password_offer_pending == pending)
        return;
    m_password_offer_pending = pending;
    update_password_offer_button();
}

QWidget& LocationEdit::password_offer_button() const
{
    return *m_password_offer_button;
}

// The key is about the page as well, and stands aside while the text is edited.
void LocationEdit::update_password_offer_button()
{
    if (!m_password_offer_button)
        return;

    auto visible = m_password_offer_pending && !m_is_editing_location && !m_url_is_hidden;
    m_password_offer_button->setIcon(create_chrome_icon(ChromeIcon::Key, Theme::chrome(*this).icon));

    if (m_password_offer_button->isHidden() != visible)
        return;
    m_password_offer_button->setVisible(visible);
    update_text_margins();
    update_trailing_item_positions();
}

void LocationEdit::set_blocked_pop_ups(u32 count)
{
    if (m_blocked_pop_ups == count)
        return;
    m_blocked_pop_ups = count;
    update_blocked_pop_ups_button();
}

// The pop-up button is about the page as well, and stands aside while the text is edited.
void LocationEdit::update_blocked_pop_ups_button()
{
    if (!m_blocked_pop_ups_button)
        return;

    auto visible = m_blocked_pop_ups > 0 && !m_is_editing_location && !m_url_is_hidden;
    m_blocked_pop_ups_button->setIcon(create_chrome_icon(ChromeIcon::PopUpBlocked, Theme::chrome(*this).icon));
    auto text = m_blocked_pop_ups == 1 ? QStringLiteral("Pop-up blockiert") : QStringLiteral("%1 Pop-ups blockiert").arg(m_blocked_pop_ups);
    m_blocked_pop_ups_button->setToolTip(text);
    m_blocked_pop_ups_button->setAccessibleName(text);

    if (m_blocked_pop_ups_button->isHidden() != visible)
        return;
    m_blocked_pop_ups_button->setVisible(visible);
    update_text_margins();
    update_trailing_item_positions();
}

// The screenshot button is about the page too, and stands quietly before the others while the page is shown.
void LocationEdit::update_screenshot_button()
{
    if (!m_screenshot_button)
        return;

    auto visible = !m_is_editing_location && !m_url_is_hidden;
    m_screenshot_button->setIcon(create_chrome_icon(ChromeIcon::Screenshot, Theme::chrome(*this).muted));

    if (m_screenshot_button->isHidden() != visible)
        return;
    m_screenshot_button->setVisible(visible);
    update_text_margins();
    update_trailing_item_positions();
}

// Like the bookmark star, the translate button is about the page, so it stands aside while the text is being edited.
void LocationEdit::update_translate_button()
{
    auto visible = m_translate_action && m_translate_action->isVisible() && !m_is_editing_location && !m_url_is_hidden;
    if (m_translate_action) {
        m_translate_button->setIcon(m_translate_action->icon());
        m_translate_button->setToolTip(m_translate_action->toolTip());
    }

    // Under reduced motion the button doesn't pulse; its tooltip and the menu still say that a download is running.
    auto pulse = visible && m_translate_action->property(BUSY_ACTION_PROPERTY).toBool() && !SystemAppearance::prefers_reduced_motion();
    if (pulse && m_translate_pulse->state() != QAbstractAnimation::Running) {
        m_translate_opacity->setEnabled(true);
        m_translate_pulse->start();
    } else if (!pulse && m_translate_pulse->state() == QAbstractAnimation::Running) {
        m_translate_pulse->stop();
        m_translate_opacity->setOpacity(1);
        // An enabled effect renders the button offscreen on every repaint, even at full opacity.
        m_translate_opacity->setEnabled(false);
    }

    if (m_translate_button->isHidden() != visible)
        return;
    m_translate_button->setVisible(visible);
    update_text_margins();
    update_trailing_item_positions();
}

void LocationEdit::set_zoom_action(QAction* action)
{
    if (m_zoom_action == action)
        return;

    if (m_zoom_action)
        QObject::disconnect(m_zoom_action, nullptr, this, nullptr);

    m_zoom_action = action;

    if (m_zoom_action)
        connect(m_zoom_action, &QAction::changed, this, &LocationEdit::update_zoom_indicator);

    update_zoom_indicator();
}

void LocationEdit::set_url_is_hidden(bool url_is_hidden)
{
    if (m_url_is_hidden == url_is_hidden)
        return;

    m_url_is_hidden = url_is_hidden;
    m_has_user_edited_hidden_url = false;

    if (m_url_is_hidden)
        set_text_and_restart_editing({});
    update_trailing_action_visibility();
}

void LocationEdit::show_autocomplete()
{
    if (!window() || !window()->isVisible())
        return;

    m_omnibox.show_all_suggestions();
}

void LocationEdit::changeEvent(QEvent* event)
{
    QLineEdit::changeEvent(event);
    if (event->type() == QEvent::ActivationChange) {
        highlight_location();
        // The focus ring only shows in the active window, though the field keeps its focus and its editing session.
        if (m_focus_ring_animation)
            m_focus_ring_animation->stop();
        if (!isActiveWindow())
            update_focus_ring(0);
        else if (m_is_editing_location && hasFocus())
            update_focus_ring(focus_ring_opacity_while_editing());
    }
    // NB: Repolishing for the hover look changes our palette to the hovered colors, which needs no new style.
    if (event->type() == QEvent::PaletteChange && m_is_updating_field_hover)
        return;
    if (event->type() == QEvent::PaletteChange || event->type() == QEvent::ApplicationPaletteChange || event->type() == QEvent::ThemeChange) {
        schedule_chrome_style_update();
    }
}

bool LocationEdit::event(QEvent* event)
{
    if (event->type() == QEvent::Enter)
        set_field_hovered(true);
    else if (event->type() == QEvent::Leave)
        set_field_hovered(false);
    else if (event->type() == QEvent::DynamicPropertyChange && static_cast<QDynamicPropertyChangeEvent*>(event)->propertyName() == "autocompleteOpen" && m_is_editing_location)
        show_focus_ring_at_once();
    return QLineEdit::event(event);
}

bool LocationEdit::eventFilter(QObject* watched, QEvent* event)
{
    if (watched == m_site_settings_popover) {
        if (event->type() == QEvent::Show) {
            set_panel_open(*m_leading_icon_button, !m_is_editing_location);
            slide_site_settings_knobs(1);
        } else if (event->type() == QEvent::Hide) {
            set_panel_open(*m_leading_icon_button, false);
            slide_site_settings_knobs(0);
        }
        return QLineEdit::eventFilter(watched, event);
    }

    if (auto* button = qobject_cast<QToolButton*>(watched->property(PANEL_BUTTON_PROPERTY).value<QObject*>())) {
        if (event->type() == QEvent::Show)
            set_panel_open(*button, true);
        else if (event->type() == QEvent::Hide)
            set_panel_open(*button, false);
        return QLineEdit::eventFilter(watched, event);
    }

    // The buttons inside the field have their own hover look, so the field itself does not look hovered under them.
    // NB: Clicking a button that takes no focus gives the focus to the nearest widget around it that does, which is the
    //     field. A click on a button opens something about the page, rather than editing its address, so the field
    //     takes no focus from clicks while the mouse is over a button.
    if (event->type() == QEvent::Enter) {
        set_field_hovered(false);
        setFocusPolicy(Qt::TabFocus);
    } else if (event->type() == QEvent::Leave || event->type() == QEvent::Hide) {
        set_field_hovered(underMouse());
        setFocusPolicy(Qt::StrongFocus);
    }
    return QLineEdit::eventFilter(watched, event);
}

// NB: The style sheet's :hover would also match while the mouse is over one of the buttons inside the field, so the
//     field's hover look follows this property instead.
void LocationEdit::set_field_hovered(bool hovered)
{
    if (property("fieldHovered").toBool() == hovered)
        return;
    setProperty("fieldHovered", hovered);
    m_is_updating_field_hover = true;
    style()->unpolish(this);
    style()->polish(this);
    m_is_updating_field_hover = false;
    update();
}

// The address field's menu: the editing commands in German, each with a quiet icon in the style of the toolbar's, and
// beside them "Einfügen und öffnen" and "Adresse kopieren".
void LocationEdit::contextMenuEvent(QContextMenuEvent* event)
{
    auto palette = Theme::chrome_palette(*this);
    auto* menu = new QMenu(this);
    auto add = [&](ChromeIcon icon, QString const& text, QKeySequence shortcut, bool enabled, auto on_trigger) {
        auto* action = new QAction(create_chrome_icon(icon, palette), text, menu);
        if (!shortcut.isEmpty())
            action->setShortcut(shortcut);
        action->setShortcutVisibleInContextMenu(true);
        action->setEnabled(enabled);
        connect(action, &QAction::triggered, this, on_trigger);
        menu->addAction(action);
        return action;
    };

    auto qt_clipboard_text = QGuiApplication::clipboard()->text();
    auto clipboard_text = ak_string_from_qstring(qt_clipboard_text);
    auto editable = !isReadOnly();

    add(ChromeIcon::Undo, QStringLiteral("Rückgängig"), QKeySequence::Undo, editable && isUndoAvailable(), [this] { undo(); });
    add(ChromeIcon::Redo, QStringLiteral("Wiederherstellen"), QKeySequence::Redo, editable && isRedoAvailable(), [this] { redo(); });
    menu->addSeparator();
    add(ChromeIcon::Cut, QStringLiteral("Ausschneiden"), QKeySequence::Cut, editable && hasSelectedText(), [this] { cut(); });
    add(ChromeIcon::Copy, QStringLiteral("Kopieren"), QKeySequence::Copy, hasSelectedText(), [this] { copy(); });
    add(ChromeIcon::Paste, QStringLiteral("Einfügen"), QKeySequence::Paste, editable && !qt_clipboard_text.isEmpty(), [this] { paste(); });

    bool has_search_engine = m_settings.search_engine_settings().engine.has_value();
    auto paste_and_go_text = WebView::Omnibox::text_for_paste_and_go_action(clipboard_text, has_search_engine);
    // Escape any &s so Qt doesn't treat them as mnemonics.
    paste_and_go_text = MUST(paste_and_go_text.replace("&"sv, "&&"sv, ReplaceMode::All));
    bool clipboard_holds_url = !has_search_engine || (!clipboard_text.is_empty() && WebView::location_looks_like_url(clipboard_text));
    add(clipboard_holds_url ? ChromeIcon::Forward : ChromeIcon::Search, qstring_from_ak_string(paste_and_go_text), {}, editable && !qt_clipboard_text.isEmpty(),
        [this, clipboard_text, qt_clipboard_text] {
            setText(qt_clipboard_text);
            m_omnibox.navigate_directly_to_query(clipboard_text);
        });

    add(ChromeIcon::Delete, QStringLiteral("Löschen"), {}, editable && hasSelectedText(), [this] { del(); });
    menu->addSeparator();
    add(ChromeIcon::SelectAll, QStringLiteral("Alles auswählen"), QKeySequence::SelectAll, !text().isEmpty(), [this] { selectAll(); });

    // NB: The field may show the address shortened; this copies all of it.
    if (m_url.has_value() && !m_url_is_hidden) {
        menu->addSeparator();
        auto address = qstring_from_ak_string(m_url->serialize());
        add(ChromeIcon::Link, QStringLiteral("Adresse kopieren"), {}, true, [address] { QGuiApplication::clipboard()->setText(address); });
        if (m_url->scheme().is_one_of("http"sv, "https"sv)) {
            add(ChromeIcon::ScreenShare, QStringLiteral("QR-Code für diese Seite…"), {}, true, [this] {
                if (on_qr_code_requested)
                    on_qr_code_requested();
            });
        }
    }

    execute_context_menu(*menu, event->globalPos());
    delete menu;
}

// Leaving a tab parks its omnibox's editing session: the suggestion popup closes, but everything else is kept,
// including an inline completion and the suggestions, and the session picks up where it left off when the omnibox
// gets focus again.
void LocationEdit::park_editing_session()
{
    if (!hasFocus() || m_parked_editing_session.has_value())
        return;

    // NB: Only the popup's window closes. Dismissing the popup would end the omnibox's popup session, which drops an
    //     inline completion from the text.
    m_autocomplete->close();
    m_omnibox.set_suspended(true);

    m_parked_editing_session = ParkedEditingSession {
        .cursor_position = cursorPosition(),
        .selection_start = selectionStart(),
        .selection_length = static_cast<int>(selectedText().length()),
    };
}

void LocationEdit::focusInEvent(QFocusEvent* event)
{
    if (auto parked = m_parked_editing_session; parked.has_value()) {
        m_parked_editing_session.clear();
        NativeTextEditingLineEdit::focusInEvent(event);

        // Restore the selection with the cursor at the end it was on.
        if (parked->selection_length > 0) {
            if (parked->cursor_position == parked->selection_start)
                setSelection(parked->selection_start + parked->selection_length, -parked->selection_length);
            else
                setSelection(parked->selection_start, parked->selection_length);
        } else {
            setCursorPosition(parked->cursor_position);
        }

        // NB: Resuming shows rows that arrived while parked, which may complete the text, so the parked selection is
        //     restored first. Those rows may already have shown the popup.
        m_omnibox.set_suspended(false);
        if (auto const& popup = m_omnibox.popup(); popup.is_visible && !m_autocomplete->is_visible())
            m_autocomplete->show_with_suggestions(popup.suggestions, popup.selected_suggestion);
        show_focus_ring();
        return;
    }

    if (event->reason() == Qt::PopupFocusReason) {
        NativeTextEditingLineEdit::focusInEvent(event);
        m_omnibox.set_suspended(false);
        return;
    }

    auto should_defer_full_url = event->reason() == Qt::MouseFocusReason
        && m_url.has_value()
        && text() == display_url();

    NativeTextEditingLineEdit::focusInEvent(event);

    m_should_show_full_url_on_mouse_release = should_defer_full_url;

    if (!should_defer_full_url && m_url.has_value() && text() == display_url())
        setText(serialized_url());

    m_omnibox.begin_editing(ak_string_from_qstring(text()));

    highlight_location();
    show_focus_ring();

    if (!should_defer_full_url) {
        QTimer::singleShot(0, this, [this] {
            if (hasFocus())
                selectAll();
        });
    }
}

void LocationEdit::focusOutEvent(QFocusEvent* event)
{
    QLineEdit::focusOutEvent(event);

    if (m_parked_editing_session.has_value())
        return;

    // A popup (for example the context menu) borrows focus without ending the editing session; late
    // suggestion deliveries must not rewrite the text or raise the suggestion popup while it is open.
    if (event->reason() == Qt::PopupFocusReason) {
        m_omnibox.set_suspended(true);
        return;
    }

    hide_focus_ring();

    m_omnibox.end_editing();
    m_should_show_full_url_on_mouse_release = false;

    if (m_url_is_hidden) {
        set_url_is_hidden(false);
        if (text().isEmpty() && m_url.has_value())
            setText(display_url());
    } else if (m_url.has_value() && text() == serialized_url()) {
        setText(display_url());
    }

    deselect();
    setCursorPosition(0);
    highlight_location();
}

void LocationEdit::update_focus_ring(qreal opacity)
{
    m_focus_ring_opacity = opacity;
    if (m_focus_ring_effect)
        static_cast<FocusRingEffect*>(m_focus_ring_effect)->set_opacity(opacity);
}

// The ring fades in when the field gets focus, and disappears at once when it loses it.
void LocationEdit::show_focus_ring()
{
    if (!m_is_editing_location) {
        m_is_editing_location = true;
        emit editing_location_changed();
    }
    update_trailing_action_visibility();
    update_location_icon();
    animate_focus_ring();
}

// While the field lists suggestions, it is part of their surface, and the ring goes around the whole surface instead.
qreal LocationEdit::focus_ring_opacity_while_editing() const
{
    return property("autocompleteOpen").toBool() ? 0 : 1;
}

void LocationEdit::animate_focus_ring()
{
    if (!m_focus_ring_animation)
        return;

    m_focus_ring_animation->stop();
    m_focus_ring_animation->setStartValue(m_focus_ring_opacity);
    m_focus_ring_animation->setEndValue(focus_ring_opacity_while_editing());
    m_focus_ring_animation->start();
}

void LocationEdit::show_focus_ring_at_once()
{
    if (!hasFocus() || !isActiveWindow())
        return;
    if (m_focus_ring_animation)
        m_focus_ring_animation->stop();
    update_focus_ring(focus_ring_opacity_while_editing());
}

void LocationEdit::hide_focus_ring()
{
    if (m_is_editing_location) {
        m_is_editing_location = false;
        emit editing_location_changed();
    }
    update_trailing_action_visibility();
    update_completion_title();

    if (m_focus_ring_animation)
        m_focus_ring_animation->stop();
    update_focus_ring(0);
}

void LocationEdit::native_text_editing_command_will_execute(Web::TextEditingCommand const& command)
{
    if (command.extend_selection) {
        auto focus = cursorPosition();
        auto anchor = hasSelectedText() ? (focus == selectionStart() ? selectionEnd() : selectionStart()) : focus;
        m_omnibox.accept_completion();
        setSelection(anchor, focus - anchor);
        return;
    }
    using Type = Web::TextEditingCommand::Type;
    switch (command.type) {
    case Type::DeleteBackward:
    case Type::DeleteForward:
    case Type::DeleteWordBackward:
    case Type::DeleteWordForward:
    case Type::DeleteToEndOfParagraph:
        m_omnibox.will_delete_text();
        break;
    case Type::MoveForward:
    case Type::MoveWordForward:
    case Type::MoveDown:
    case Type::MoveToEndOfParagraph:
    case Type::MoveToEndOfLine:
    case Type::MoveToRightEndOfLine:
    case Type::PageDown:
        m_omnibox.accept_completion();
        break;
    default:
        m_omnibox.cursor_moved(false);
        break;
    }
}

void LocationEdit::keyPressEvent(QKeyEvent* event)
{
    if (handle_native_text_editing_key(*event))
        return;
    if (event->key() == Qt::Key_Escape) {
        if (m_omnibox.escape_pressed() == WebView::Omnibox::EscapeAction::ClosedPopup)
            return;
        if (m_url.has_value())
            setText(serialized_url());
        clearFocus();
        emit focus_return_requested();
        return;
    }

    if (event->key() == Qt::Key_Down) {
        if (m_omnibox.select_next_suggestion())
            return;
    }

    if (event->key() == Qt::Key_Up) {
        if (m_omnibox.select_previous_suggestion())
            return;
    }

    if (event->key() == Qt::Key_Right || event->key() == Qt::Key_End) {
        if (m_omnibox.accept_completion()) {
            event->accept();
            return;
        }
    }

    if (event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter) {
        m_omnibox.return_pressed();
        event->accept();
        return;
    }

    if (event->key() == Qt::Key_Backspace || event->key() == Qt::Key_Delete)
        m_omnibox.will_delete_text();

    QLineEdit::keyPressEvent(event);
}

void LocationEdit::mouseReleaseEvent(QMouseEvent* event)
{
    QLineEdit::mouseReleaseEvent(event);

    if (event->button() == Qt::LeftButton && m_should_show_full_url_on_mouse_release)
        show_full_url_preserving_display_selection();
}

void LocationEdit::resizeEvent(QResizeEvent* event)
{
    QLineEdit::resizeEvent(event);

    update_text_margins();
    update_trailing_item_positions();
}

// The field asks only for room for the chips' icons, as the chips fall back to them when their words don't fit, so a
// page using something of the user's never widens the window to fit those words.
QSize LocationEdit::sizeHint() const
{
    auto hint = NativeTextEditingLineEdit::sizeHint();
    hint.rwidth() -= in_use_chips_width_beyond_icons();
    return hint;
}

QSize LocationEdit::minimumSizeHint() const
{
    auto hint = NativeTextEditingLineEdit::minimumSizeHint();
    hint.rwidth() -= in_use_chips_width_beyond_icons();
    return hint;
}

int LocationEdit::in_use_chips_width_beyond_icons() const
{
    auto width = 0;
    for (auto* chip : { m_location_in_use_chip, m_microphone_in_use_chip, m_camera_in_use_chip, m_screen_shared_chip }) {
        if (chip)
            width += chip->width_beyond_icon();
    }
    return width;
}

// The chips say what they mean in words while the field is as wide as its minimum would be with those words in it.
// NB: Resizing the field never restarts a chip's timer, so its words only ever show within its first few seconds.
void LocationEdit::fit_in_use_chips()
{
    auto margins = textMargins();
    auto width_for_words = NativeTextEditingLineEdit::minimumSizeHint().width() - margins.left() - margins.right() + m_text_leading_margin + trailing_text_margin();
    for (auto* chip : { m_location_in_use_chip, m_microphone_in_use_chip, m_camera_in_use_chip, m_screen_shared_chip })
        width_for_words += chip->width_missing_for_words();

    for (auto* chip : { m_location_in_use_chip, m_microphone_in_use_chip, m_camera_in_use_chip, m_screen_shared_chip })
        chip->set_words_fit(width() >= width_for_words);
}

// The "Not secure" and "Banking" pills are inset as far from the field's leading edge as from its top and bottom. Any
// other indicator is an icon, centered in its button.
static int leading_indicator_inset(QWidget const& field, QToolButton const& indicator)
{
    if (indicator.property("notSecure").toBool() || indicator.property("banking").toBool())
        return (field.height() - indicator.height()) / 2;
    return LOCATION_LEADING_ICON_X - ((indicator.width() - indicator.iconSize().width()) / 2);
}

void LocationEdit::update_trailing_item_positions()
{
    auto button_size = m_leading_icon_button->size();
    m_leading_icon_button->move(leading_indicator_inset(*this, *m_leading_icon_button), (height() - button_size.height()) / 2);

    auto trailing_button_size = m_trailing_action_button->size();
    auto trailing_x = width() - trailing_button_size.width() - LOCATION_TRAILING_EDGE_MARGIN;
    auto trailing_y = (height() - trailing_button_size.height()) / 2;
    m_trailing_action_button->move(trailing_x, trailing_y);

    // NB: The items before the star are placed from the star's place, whether it shows or not.
    auto items_x = trailing_x;

    auto translate_button_size = m_translate_button->size();
    m_translate_button->move(items_x - translate_button_size.width(), (height() - translate_button_size.height()) / 2);
    m_translate_button->raise();
    if (!m_translate_button->isHidden())
        items_x -= translate_button_size.width();

    auto reader_view_button_size = m_reader_view_button->size();
    m_reader_view_button->move(items_x - reader_view_button_size.width(), (height() - reader_view_button_size.height()) / 2);
    m_reader_view_button->raise();
    if (!m_reader_view_button->isHidden())
        items_x -= reader_view_button_size.width();

    auto install_app_button_size = m_install_app_button->size();
    m_install_app_button->move(items_x - install_app_button_size.width(), (height() - install_app_button_size.height()) / 2);
    m_install_app_button->raise();
    if (!m_install_app_button->isHidden())
        items_x -= install_app_button_size.width();

    auto password_offer_button_size = m_password_offer_button->size();
    m_password_offer_button->move(items_x - password_offer_button_size.width(), (height() - password_offer_button_size.height()) / 2);
    m_password_offer_button->raise();
    if (!m_password_offer_button->isHidden())
        items_x -= password_offer_button_size.width();

    auto blocked_pop_ups_button_size = m_blocked_pop_ups_button->size();
    m_blocked_pop_ups_button->move(items_x - blocked_pop_ups_button_size.width(), (height() - blocked_pop_ups_button_size.height()) / 2);
    m_blocked_pop_ups_button->raise();
    if (!m_blocked_pop_ups_button->isHidden())
        items_x -= blocked_pop_ups_button_size.width();

    auto screenshot_button_size = m_screenshot_button->size();
    m_screenshot_button->move(items_x - screenshot_button_size.width(), (height() - screenshot_button_size.height()) / 2);
    m_screenshot_button->raise();
    if (!m_screenshot_button->isHidden())
        items_x -= screenshot_button_size.width();

    auto completion_title_size = m_completion_title->size();
    m_completion_title->move(width() - LOCATION_TRAILING_EDGE_MARGIN - LOCATION_TEXT_PADDING - completion_title_size.width(), (height() - completion_title_size.height()) / 2);

    auto zoom_button_size = m_zoom_indicator_button->size();
    auto zoom_y = (height() - zoom_button_size.height()) / 2;
    m_zoom_indicator_button->move(items_x - LOCATION_ZOOM_CHIP_GAP - zoom_button_size.width(), zoom_y);
    m_zoom_indicator_button->raise();

    // The location chip stands before the zoom chip, when there is one, and the microphone chip before the location
    // chip, when there is one.
    auto chip_x = items_x;
    if (!m_zoom_indicator_button->isHidden())
        chip_x -= LOCATION_ZOOM_CHIP_GAP + zoom_button_size.width();
    for (auto* chip : { m_location_in_use_chip, m_microphone_in_use_chip, m_camera_in_use_chip, m_screen_shared_chip }) {
        auto chip_size = chip->size();
        chip->move(chip_x - LOCATION_ZOOM_CHIP_GAP - chip_size.width(), (height() - chip_size.height()) / 2);
        chip->raise();
        if (!chip->isHidden())
            chip_x -= LOCATION_ZOOM_CHIP_GAP + chip_size.width();
    }
    m_trailing_action_button->raise();
}

void LocationEdit::search_engine_settings_changed()
{
    update_location_icon();
}

void LocationEdit::update_text_margins()
{
    if (m_location_in_use_chip && m_microphone_in_use_chip && m_camera_in_use_chip && m_screen_shared_chip)
        fit_in_use_chips();
    setTextMargins(m_text_leading_margin, 0, trailing_text_margin(), 0);
}

int LocationEdit::trailing_text_margin() const
{
    auto margin = LOCATION_TRAILING_EDGE_MARGIN + LOCATION_TRAILING_ACTION_WIDTH + LOCATION_TRAILING_ITEM_GAP - LOCATION_TEXT_PADDING;
    if (m_completion_title && !m_completion_title->isHidden())
        margin = max(margin, LOCATION_TRAILING_EDGE_MARGIN + m_completion_title->width() + LOCATION_TRAILING_ITEM_GAP);

    if (m_translate_button && !m_translate_button->isHidden())
        margin += m_translate_button->width();
    if (m_reader_view_button && !m_reader_view_button->isHidden())
        margin += m_reader_view_button->width();
    if (m_screenshot_button && !m_screenshot_button->isHidden())
        margin += m_screenshot_button->width();
    if (m_blocked_pop_ups_button && !m_blocked_pop_ups_button->isHidden())
        margin += m_blocked_pop_ups_button->width();
    if (m_install_app_button && !m_install_app_button->isHidden())
        margin += m_install_app_button->width();
    if (m_password_offer_button && !m_password_offer_button->isHidden())
        margin += m_password_offer_button->width();
    if (m_zoom_indicator_button && !m_zoom_indicator_button->isHidden())
        margin += m_zoom_indicator_button->width() + LOCATION_ZOOM_CHIP_GAP;
    for (auto* chip : { m_location_in_use_chip, m_microphone_in_use_chip, m_camera_in_use_chip, m_screen_shared_chip }) {
        if (chip && !chip->isHidden())
            margin += chip->width() + LOCATION_ZOOM_CHIP_GAP;
    }

    return margin;
}

void LocationEdit::update_chrome_style()
{
    if (m_is_updating_chrome_style)
        return;

    m_is_updating_chrome_style = true;
    // Match the popup's palette without feeding our styled background into the next style update.
    auto style_sheet = ChromeStyle::location_edit_style_sheet(Theme::chrome_palette(*this));
    if (styleSheet() != style_sheet)
        setStyleSheet(style_sheet);
    m_is_updating_chrome_style = false;
    update_zoom_indicator();
    update_in_use_chip_icons();
    update_reader_view_button();
    update_screenshot_button();
    update_blocked_pop_ups_button();
    update_install_app_button();
    update_password_offer_button();
}

void LocationEdit::schedule_chrome_style_update()
{
    if (m_has_pending_chrome_style_update)
        return;

    m_has_pending_chrome_style_update = true;
    QTimer::singleShot(0, this, [this] {
        update_chrome_style();
        m_autocomplete->schedule_chrome_style_update();
        update_focus_ring(m_focus_ring_opacity);
        // NB: The editing icon's color follows the appearance.
        m_editing_icon_kind = {};
        update_location_icon();
        update_zoom_indicator();
        highlight_location();
        update();
        m_has_pending_chrome_style_update = false;
    });
}

// While the address is being edited, the icon says where Return would go. It is rebuilt only when that changes.
void LocationEdit::update_editing_icon()
{
    auto icon = m_omnibox.editing_icon();
    auto favicon_png = icon.favicon_png.has_value() ? icon.favicon_png->bytes() : ReadonlyBytes {};
    if (m_editing_icon_kind == icon.kind && favicon_png == m_editing_favicon_png.bytes())
        return;

    m_editing_icon_kind = icon.kind;
    m_editing_favicon_png = MUST(ByteBuffer::copy(favicon_png));

    auto muted = Theme::chrome(*this).muted;
    if (icon.kind == WebView::Omnibox::EditingIcon::Kind::Search) {
        m_leading_icon_button->setIcon(create_chrome_icon(ChromeIcon::Search, muted));
        return;
    }

    auto favicon = favicon_from_png(favicon_png, 16);
    m_leading_icon_button->setIcon(favicon.isNull() ? create_chrome_icon(ChromeIcon::Globe, muted) : favicon);
}

// Before the address, the field shows a button for the site's information, or a warning when the connection is not
// secure. While the address is being edited, an icon for where it would go stands in the place of the site's button.
void LocationEdit::update_location_icon()
{
    if (!m_leading_icon_button)
        return;

    // NB: Whatever the button ends up showing below decides whether the count of blocked requests goes with it.
    ScopeGuard update_badge = [this] { update_blocked_requests_badge(); };

    // OPTIMIZATION: This runs several times per key press. While the editing icon is up and set for the current
    //               appearance, only the icon itself can change, so the button is not set up and laid out again.
    if (m_is_editing_location && m_shows_editing_icon && m_editing_icon_kind.has_value()) {
        update_editing_icon();
        return;
    }

    auto update_indicator_style = [this](bool not_secure, bool banking = false) {
        if (m_leading_icon_button->property("notSecure").toBool() == not_secure && m_leading_icon_button->property("banking").toBool() == banking)
            return;

        m_leading_icon_button->setProperty("notSecure", not_secure);
        m_leading_icon_button->setProperty("banking", banking);
        m_leading_icon_button->style()->unpolish(m_leading_icon_button);
        m_leading_icon_button->style()->polish(m_leading_icon_button);
    };

    auto show_indicator = [&](int text_leading_margin) {
        m_leading_icon_button->show();
        auto inset = leading_indicator_inset(*this, *m_leading_icon_button);
        m_leading_icon_button->move(inset, (height() - m_leading_icon_button->height()) / 2);
        m_text_leading_margin = text_leading_margin;
        update_text_margins();
    };

    m_shows_site_settings_button = false;
    m_shows_editing_icon = false;
    m_leading_icon_button->setAttribute(Qt::WA_TransparentForMouseEvents, false);

    auto show_site_settings_button = [&] {
        update_indicator_style(false);
        m_leading_icon_button->setToolButtonStyle(Qt::ToolButtonIconOnly);
        m_leading_icon_button->setText({});
        m_leading_icon_button->setIcon(create_site_settings_icon(Theme::chrome_palette(*this), m_site_settings_knob_travel));
        m_shows_site_settings_button = true;
        m_leading_icon_button->setIconSize({ 16, 16 });
        m_leading_icon_button->setFixedSize(LOCATION_SITE_SETTINGS_BUTTON_WIDTH, LOCATION_PILL_HEIGHT);
        m_leading_icon_button->setToolTip("Website-Einstellungen");
        show_indicator(LOCATION_TEXT_MARGIN_FOR_TEXT_X);
    };

    auto show_not_secure_indicator = [&] {
        update_indicator_style(true);
        m_leading_icon_button->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
        m_leading_icon_button->setIcon(create_chrome_icon(ChromeIcon::Warning, Theme::chrome(*this).warning_ink));
        m_leading_icon_button->setIconSize({ 14, 14 });
        m_leading_icon_button->setText("Nicht sicher");

        auto font = m_leading_icon_button->font();
        font.setPixelSize(13);
        font.setWeight(QFont::Medium);
        auto width = QFontMetrics(font).horizontalAdvance("Nicht sicher") + 14 + 5 + LOCATION_PILL_HORIZONTAL_PADDING;
        m_leading_icon_button->setFixedSize(width, LOCATION_PILL_HEIGHT);
        m_leading_icon_button->setToolTip("Die Verbindung zu dieser Website ist nicht sicher");
        // NB: The pill is wider than the icon, so the text follows it.
        show_indicator(leading_indicator_inset(*this, *m_leading_icon_button) + width + LOCATION_LEADING_ITEM_GAP - LOCATION_TEXT_PADDING);
    };

    // The banking window says so in front of every address, in its green, with the site settings behind a click as
    // everywhere else.
    auto show_banking_indicator = [&] {
        update_indicator_style(false, true);
        m_leading_icon_button->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
        m_leading_icon_button->setIcon(create_chrome_icon(ChromeIcon::Lock, QColor(Qt::white)));
        m_leading_icon_button->setIconSize({ 14, 14 });
        m_leading_icon_button->setText("Banking");

        auto font = m_leading_icon_button->font();
        font.setPixelSize(13);
        font.setWeight(QFont::DemiBold);
        auto width = QFontMetrics(font).horizontalAdvance("Banking") + 14 + 5 + LOCATION_PILL_HORIZONTAL_PADDING;
        m_leading_icon_button->setFixedSize(width, LOCATION_PILL_HEIGHT);
        m_leading_icon_button->setToolTip("Banking-Fenster: eigenes, abgeschottetes Profil für Onlinebanking. Klicken für die Website-Einstellungen.");
        show_indicator(leading_indicator_inset(*this, *m_leading_icon_button) + width + LOCATION_LEADING_ITEM_GAP - LOCATION_TEXT_PADDING);
    };

    if (m_is_editing_location) {
        update_indicator_style(false);
        m_leading_icon_button->setToolButtonStyle(Qt::ToolButtonIconOnly);
        m_leading_icon_button->setText({});
        // NB: The button showed something else until now, or the appearance changed, so the icon is set afresh.
        m_editing_icon_kind = {};
        update_editing_icon();
        m_leading_icon_button->setIconSize({ 16, 16 });
        m_leading_icon_button->setFixedSize(LOCATION_SITE_SETTINGS_BUTTON_WIDTH, LOCATION_PILL_HEIGHT);
        m_leading_icon_button->setToolTip({});
        // NB: The icon only shows where the text goes, so a click on it lands in the text.
        m_leading_icon_button->setAttribute(Qt::WA_TransparentForMouseEvents, true);
        // NB: The icon of what Return will do is not the site settings button, so it never looks pressed.
        set_panel_open(*m_leading_icon_button, false);
        show_indicator(LOCATION_TEXT_MARGIN_FOR_TEXT_X);
        m_shows_editing_icon = true;
        return;
    }

    // NB: A site the user marked trusted, such as a device on the local network, is not warned about.
    auto is_showing_insecure_url_for_display = !hasFocus()
        && m_url.has_value()
        && text() == display_url()
        && m_url->scheme() == "http"sv
        && !m_settings.is_insecure_site_trusted(WebView::Settings::site_key(m_url->serialized_host(), m_url->port_or_default()));

    // NB: Pages without a site of their own, such as about:blank, show the icon too, so there is always one in its
    //     place.
    if (is_showing_insecure_url_for_display)
        show_not_secure_indicator();
    else if (Application::is_banking_window())
        show_banking_indicator();
    else
        show_site_settings_button();
    set_panel_open(*m_leading_icon_button, m_site_settings_popover && m_site_settings_popover->isVisible());
}

void LocationEdit::set_blocked_request_count(u32 count)
{
    if (m_blocked_request_count == count)
        return;
    m_blocked_request_count = count;
    update_blocked_requests_badge();
}

// The number of requests the content blocker stopped on the page, on the corner of the site settings button that leads
// to what they were.
void LocationEdit::update_blocked_requests_badge()
{
    if (!m_leading_icon_button)
        return;

    auto shows_badge = m_blocked_request_count > 0 && m_shows_site_settings_button && !m_is_editing_location;
    if (!shows_badge) {
        if (m_blocked_requests_badge)
            m_blocked_requests_badge->hide();
        if (m_shows_site_settings_button)
            m_leading_icon_button->setToolTip("Website-Einstellungen");
        return;
    }

    if (!m_blocked_requests_badge) {
        m_blocked_requests_badge = new QLabel(m_leading_icon_button);
        m_blocked_requests_badge->setObjectName("LadybirdBlockedRequestsBadge");
        m_blocked_requests_badge->setAlignment(Qt::AlignCenter);
        m_blocked_requests_badge->setAttribute(Qt::WA_TransparentForMouseEvents);
        auto font = m_blocked_requests_badge->font();
        font.setPixelSize(9);
        font.setWeight(QFont::DemiBold);
        m_blocked_requests_badge->setFont(font);
    }

    auto text = m_blocked_request_count > 99 ? QStringLiteral("99+") : QString::number(m_blocked_request_count);
    auto accent = Theme::accent();
    m_blocked_requests_badge->setStyleSheet(qformatted("color: white; background: rgb({},{},{}); border-radius: 6px; padding: 0 3px;", accent.red(), accent.green(), accent.blue()));
    m_blocked_requests_badge->setText(text);

    auto metrics = QFontMetrics(m_blocked_requests_badge->font());
    auto width = max(12, metrics.horizontalAdvance(text) + 6);
    m_blocked_requests_badge->setFixedSize(width, 12);
    m_blocked_requests_badge->move(max(0, m_leading_icon_button->width() - width), 0);
    m_blocked_requests_badge->show();
    m_blocked_requests_badge->raise();

    m_leading_icon_button->setToolTip(m_blocked_request_count == 1
            ? QStringLiteral("Website-Einstellungen – 1 Anfrage blockiert")
            : QStringLiteral("Website-Einstellungen – %1 Anfragen blockiert").arg(m_blocked_request_count));
}

void LocationEdit::update_zoom_indicator()
{
    if (!m_zoom_indicator_button)
        return;

    if (m_is_editing_location || m_url_is_hidden) {
        m_zoom_indicator_fade->stop();
        m_zoom_indicator_button->hide();
        return;
    }

    // The chip fades in when the page is zoomed and out when the zoom is reset. Its number changes in place.
    auto fade_to = [this](qreal opacity) {
        if (SystemAppearance::prefers_reduced_motion()) {
            m_zoom_indicator_fade->stop();
            m_zoom_indicator_opacity->setOpacity(opacity);
            if (opacity == 0) {
                m_zoom_indicator_button->hide();
                update_text_margins();
                update_trailing_item_positions();
            }
            return;
        }
        m_zoom_indicator_fade->stop();
        m_zoom_indicator_fade->setEasingCurve(opacity > 0 ? Motion::enter_easing() : Motion::exit_easing());
        m_zoom_indicator_fade->setStartValue(m_zoom_indicator_opacity->opacity());
        m_zoom_indicator_fade->setEndValue(opacity);
        m_zoom_indicator_fade->start();
    };

    auto visible = m_zoom_action && m_zoom_action->isVisible() && !m_zoom_action->text().isEmpty();
    if (!visible) {
        if (!m_zoom_indicator_button->isHidden())
            fade_to(0);
        return;
    }

    m_zoom_indicator_button->setText(m_zoom_action->text());
    m_zoom_indicator_button->setToolTip(m_zoom_action->toolTip());

    auto width = max(LOCATION_ZOOM_CHIP_MIN_WIDTH, m_zoom_indicator_button->fontMetrics().horizontalAdvance(m_zoom_indicator_button->text()) + LOCATION_PILL_HORIZONTAL_PADDING);
    m_zoom_indicator_button->setFixedSize(width, LOCATION_PILL_HEIGHT);
    if (m_zoom_indicator_button->isHidden() || m_zoom_indicator_fade->endValue().toReal() == 0) {
        if (m_zoom_indicator_button->isHidden())
            m_zoom_indicator_opacity->setOpacity(0);
        m_zoom_indicator_button->show();
        fade_to(1);
    }

    update_text_margins();
    update_trailing_item_positions();
}

void LocationEdit::set_location_in_use(bool in_use)
{
    m_location_in_use_chip->set_in_use(in_use);
}

void LocationEdit::set_microphone_in_use(bool in_use)
{
    m_microphone_in_use_chip->set_in_use(in_use);
}

void LocationEdit::set_camera_in_use(bool in_use)
{
    m_camera_in_use_chip->set_in_use(in_use);
}

void LocationEdit::set_screen_shared(bool shared)
{
    m_screen_shared_chip->set_in_use(shared);
}

void LocationEdit::update_in_use_chip_icons()
{
    for (auto* chip : { m_location_in_use_chip, m_microphone_in_use_chip, m_camera_in_use_chip, m_screen_shared_chip }) {
        if (chip)
            chip->update_icon(Theme::chrome_palette(*this));
    }
}

void LocationEdit::highlight_location()
{
    auto url = ak_string_from_qstring(text());
    QList<QInputMethodEvent::Attribute> attributes;

    // The parts of the URL around the domain are secondary, but should not look disabled. In an inactive window, the
    // whole address drops to the muted color.
    auto is_inactive = ChromeStyle::window_activity(*this) == ChromeStyle::WindowActivity::Inactive;
    auto text_color = is_inactive ? Theme::chrome(*this).muted : ChromeStyle::chrome_text(Theme::chrome_palette(*this));
    auto darkened_text_color = text_color;
    if (!is_inactive)
        darkened_text_color.setAlpha(ChromeStyle::is_dark(Theme::chrome_palette(*this)) ? 178 : 148);

    QTextCharFormat dark_attributes;
    dark_attributes.setForeground(darkened_text_color);

    QTextCharFormat highlight_attributes;
    highlight_attributes.setForeground(text_color);

    auto append_attributes = [&](StringView scheme_and_subdomain, StringView effective_tld_plus_one, StringView remainder) {
        attributes.append({
            QInputMethodEvent::TextFormat,
            -cursorPosition(),
            static_cast<int>(scheme_and_subdomain.length()),
            dark_attributes,
        });

        attributes.append({
            QInputMethodEvent::TextFormat,
            static_cast<int>(scheme_and_subdomain.length() - cursorPosition()),
            static_cast<int>(effective_tld_plus_one.length()),
            highlight_attributes,
        });

        attributes.append({
            QInputMethodEvent::TextFormat,
            static_cast<int>(scheme_and_subdomain.length() + effective_tld_plus_one.length() - cursorPosition()),
            static_cast<int>(remainder.length()),
            dark_attributes,
        });
    };

    if (m_url.has_value() && text() == display_url() && m_url->scheme().is_one_of("http"sv, "https"sv)) {
        // NB: The field shows the URL without a user name or password, so its parts are those of the URL without them.
        auto shown_url = *m_url;
        shown_url.set_username(""sv);
        shown_url.set_password(""sv);
        auto serialized_url = shown_url.serialize();
        if (auto url_parts = WebView::break_url_into_parts(serialized_url); url_parts.has_value()) {
            auto scheme_and_subdomain = url_parts->scheme_and_subdomain;
            auto remainder = url_parts->remainder;

            auto scheme_prefix_length = m_url->scheme().length() + "://"sv.length();
            if (scheme_and_subdomain.length() >= scheme_prefix_length)
                scheme_and_subdomain = scheme_and_subdomain.substring_view(scheme_prefix_length);
            if (scheme_and_subdomain.starts_with("www."sv, CaseSensitivity::CaseInsensitive))
                scheme_and_subdomain = scheme_and_subdomain.substring_view(4);
            if (remainder == "/"sv || m_shows_host_only)
                remainder = {};

            // NB: The banking window shows the whole host as clearly as the domain, as a bank's subdomain matters there.
            if (Application::is_banking_window()) {
                auto whole_host = ByteString::formatted("{}{}", scheme_and_subdomain, url_parts->effective_tld_plus_one);
                append_attributes({}, whole_host, remainder);
            } else {
                append_attributes(scheme_and_subdomain, url_parts->effective_tld_plus_one, remainder);
            }
        }
    } else if (auto url_parts = WebView::break_url_into_parts(url); url_parts.has_value()) {
        append_attributes(url_parts->scheme_and_subdomain, url_parts->effective_tld_plus_one, url_parts->remainder);
    }

    QInputMethodEvent event(QString(), attributes);
    QCoreApplication::sendEvent(this, &event);
}

// Programmatic text changes bypass textEdited, so the editing session must restart for the model to act
// on what the bar now shows.
void LocationEdit::set_text_and_restart_editing(QString const& text)
{
    setText(text);
    // The parked cursor and selection belonged to the text that was just replaced.
    if (m_parked_editing_session.has_value())
        m_parked_editing_session = ParkedEditingSession {};
    if (!m_omnibox.is_editing())
        return;

    // Without focus, the session is alive because a popup (for example the context menu) borrowed input;
    // the restarted session must stay suspended behind it.
    bool suspended = !hasFocus();
    m_omnibox.begin_editing(ak_string_from_qstring(text));
    m_omnibox.set_suspended(suspended);
    // NB: Setting the text redrew the editing icon for the session that was just replaced.
    update_location_icon();
}

void LocationEdit::set_url(Optional<URL::URL> url)
{
    m_url = AK::move(url);

    // The browser's settings hold passwords, passkeys and what sites may do, so the field around their address turns a
    // quiet red, and a page can never look like them without the user seeing where they are.
    auto is_settings = m_url.has_value() && m_url->scheme() == "about"sv && m_url->serialize_path() == "settings"sv;
    // NB: So does the field of a normal window that shows a bank or payment service, of the local list or of the user's
    //     own banks, which belongs in the banking window.
    auto is_bank = !is_settings && m_url.has_value() && Application::exists() && !Application::is_banking_window() && m_url->scheme().is_one_of("http"sv, "https"sv)
        && WebView::suggests_banking_window_for(*m_url, Application::settings(), Application::the().banking_settings_path())
        // NB: A site that only has a bank's name in its domain may be a look-alike, which must not look like a bank here.
        && WebView::is_known_banking_site(*m_url, Application::the().banking_settings_path());
    auto is_sensitive = is_settings || is_bank;
    if (property("sensitive").toBool() != is_sensitive || property("bankSite").toBool() != is_bank) {
        setProperty("sensitive", is_sensitive);
        setProperty("bankSite", is_bank);
        setToolTip(is_settings ? QStringLiteral("Browser-Einstellungen: Hier verwaltest du Passwörter, Passkeys und Berechtigungen.")
                : is_bank      ? QStringLiteral("Bank- oder Finanzseite: Sicherer geht es im Banking-Fenster.")
                               : QString {});
        style()->unpolish(this);
        style()->polish(this);
    }

    if (m_url_is_hidden) {
        if (!m_has_user_edited_hidden_url)
            set_text_and_restart_editing({});
    } else if (m_url.has_value()) {
        // NB: A parked editing session still owns the omnibox, so it gets the text a focused omnibox would.
        auto is_editing = hasFocus() || m_parked_editing_session.has_value();
        set_text_and_restart_editing(is_editing ? serialized_url() : display_url());
        setCursorPosition(0);
    }

    update_location_icon();
}

void LocationEdit::show_full_url_preserving_display_selection()
{
    if (!m_should_show_full_url_on_mouse_release)
        return;

    m_should_show_full_url_on_mouse_release = false;

    if (!m_url.has_value() || text() != display_url())
        return;

    auto selection_start = selectionStart();
    auto selection_length = selectedText().length();

    set_text_and_restart_editing(serialized_url());

    if (selection_start != -1) {
        auto serialized_selection_start = serialized_url_position_for_display_position(selection_start);
        auto serialized_selection_end = serialized_url_position_for_display_position(selection_start + selection_length);
        setSelection(serialized_selection_start, serialized_selection_end - serialized_selection_start);
    } else {
        selectAll();
    }

    highlight_location();
}

int LocationEdit::serialized_url_position_for_display_position(int display_position) const
{
    VERIFY(m_url.has_value());

    auto display = display_url();
    auto serialized = serialized_url();
    display_position = qBound(0, display_position, display.length());

    if (display == serialized || !m_url->scheme().is_one_of("http"sv, "https"sv))
        return min(display_position, serialized.length());

    int display_index = 0;
    int last_serialized_position = 0;
    auto map_visible_range = [&](int serialized_start, int length) -> Optional<int> {
        if (length <= 0)
            return {};

        if (display_position < display_index + length)
            return serialized_start + display_position - display_index;

        display_index += length;
        last_serialized_position = serialized_start + length;
        return {};
    };

    auto serialized_index = qstring_from_ak_string(m_url->scheme()).length() + "://"sv.length();

    if (!m_url->username().is_empty() || !m_url->password().is_empty()) {
        auto username = qstring_from_ak_string(m_url->username());
        auto password = qstring_from_ak_string(m_url->password());
        auto userinfo_length = username.length() + 1;
        if (!password.isEmpty())
            userinfo_length += 1 + password.length();

        if (auto position = map_visible_range(serialized_index, userinfo_length); position.has_value())
            return *position;
        serialized_index += userinfo_length;
    }

    auto host = qstring_from_ak_string(m_url->serialized_host());
    auto host_offset = host.startsWith("www.", Qt::CaseInsensitive) ? 4 : 0;
    if (auto position = map_visible_range(serialized_index + host_offset, host.length() - host_offset); position.has_value())
        return *position;
    serialized_index += host.length();

    if (auto port = m_url->port(); port.has_value()) {
        auto port_text = QString::number(*port);
        auto port_length = 1 + port_text.length();
        if (auto position = map_visible_range(serialized_index, port_length); position.has_value())
            return *position;
        serialized_index += port_length;
    }

    auto path = qstring_from_ak_string(m_url->serialize_path());
    if (path != "/" || m_url->query().has_value() || m_url->fragment().has_value()) {
        if (auto position = map_visible_range(serialized_index, path.length()); position.has_value())
            return *position;
    }
    serialized_index += path.length();

    if (m_url->query().has_value()) {
        auto query_length = 1 + qstring_from_ak_string(*m_url->query()).length();
        if (auto position = map_visible_range(serialized_index, query_length); position.has_value())
            return *position;
        serialized_index += query_length;
    }

    if (m_url->fragment().has_value()) {
        auto fragment_length = 1 + qstring_from_ak_string(*m_url->fragment()).length();
        if (auto position = map_visible_range(serialized_index, fragment_length); position.has_value())
            return *position;
    }

    return last_serialized_position;
}

// NB: The field never shows the address of the new tab page, so that it is empty there, ready to be typed in. A website
//     chosen as the new tab page is shown, as on any other tab.
static bool is_new_tab_page(URL::URL const& url, WebView::Settings const& settings)
{
    if (url.scheme() != "about"sv)
        return false;
    if (url == URL::about_newtab())
        return true;
    // NB: Web content can write into about:blank and about:srcdoc, so an empty field there would let a page pass itself
    //     off as a new tab, even when one of them is chosen as the new tab page.
    if (url.serialize_path().is_one_of("blank"sv, "srcdoc"sv))
        return false;
    return url == settings.new_tab_page_url();
}

QString LocationEdit::serialized_url() const
{
    VERIFY(m_url.has_value());
    if (is_new_tab_page(*m_url, m_settings))
        return {};
    return qstring_from_ak_string(m_url->serialize());
}

QString LocationEdit::display_url() const
{
    VERIFY(m_url.has_value());
    if (is_new_tab_page(*m_url, m_settings))
        return {};
    if (m_shows_host_only && m_url->scheme().is_one_of("http"sv, "https"sv))
        return qstring_from_ak_string(WebView::authority_for_display(*m_url));
    return qstring_from_ak_string(WebView::url_for_display(*m_url));
}

void LocationEdit::set_shows_host_only(bool shows_host_only)
{
    if (m_shows_host_only == shows_host_only)
        return;
    auto was_showing_display_url = m_url.has_value() && !hasFocus() && text() == display_url();
    m_shows_host_only = shows_host_only;
    if (was_showing_display_url) {
        set_text_and_restart_editing(display_url());
        setCursorPosition(0);
        highlight_location();
    }
}

void LocationEdit::set_suggestions_host(QWidget* host)
{
    m_autocomplete->set_host(host);
}

}
