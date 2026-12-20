/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <UI/Qt/ExtensionButtons.h>

#include <QBoxLayout>
#include <QEvent>
#include <QTimer>
#include <QToolButton>

namespace Ladybird {

// NB: The pinned buttons give way before the location field gets narrower than this, as in Chrome and Brave, whose
//     extension buttons go into the puzzle menu when the window narrows; in a narrow window the field keeps half.
static constexpr int MINIMUM_FIELD_WIDTH = 360;

static QBoxLayout* layout_holding(QLayout* layout, QWidget const* widget)
{
    auto* box = qobject_cast<QBoxLayout*>(layout);
    if (!box)
        return nullptr;
    if (box->indexOf(const_cast<QWidget*>(widget)) >= 0)
        return box;
    for (int index = 0; index < box->count(); ++index) {
        if (auto* found = layout_holding(box->itemAt(index)->layout(), widget))
            return found;
    }
    return nullptr;
}

bool ExtensionButtons::event(QEvent* event)
{
    if (event->type() == QEvent::ParentChange)
        watch_parent();
    return QWidget::event(event);
}

bool ExtensionButtons::eventFilter(QObject* watched, QEvent* event)
{
    if (watched == m_watched_parent && (event->type() == QEvent::Resize || event->type() == QEvent::LayoutRequest))
        fit_buttons_soon();
    return QWidget::eventFilter(watched, event);
}

void ExtensionButtons::watch_parent()
{
    if (m_watched_parent == parentWidget())
        return;
    if (m_watched_parent)
        m_watched_parent->removeEventFilter(this);
    m_watched_parent = parentWidget();
    if (m_watched_parent)
        m_watched_parent->installEventFilter(this);
    fit_buttons_soon();
}

void ExtensionButtons::fit_buttons_soon()
{
    if (m_fit_pending)
        return;
    m_fit_pending = true;
    QTimer::singleShot(0, this, [this] {
        m_fit_pending = false;
        fit_buttons();
    });
}

int ExtensionButtons::available_width() const
{
    auto* parent = parentWidget();
    auto* box = parent ? layout_holding(parent->layout(), this) : nullptr;
    if (!box || (box->direction() != QBoxLayout::LeftToRight && box->direction() != QBoxLayout::RightToLeft))
        return INT_MAX;
    auto width = box->geometry().width() > 0 ? box->geometry().width() : parent->contentsRect().width();
    auto margins = box->contentsMargins();
    auto spacing = qMax(0, box->spacing());
    auto used = margins.left() + margins.right();
    for (int index = 0; index < box->count(); ++index) {
        auto* item = box->itemAt(index);
        if (item->widget() == this || item->isEmpty())
            continue;
        used += spacing;
        used += box->stretch(index) > 0 ? qMin(MINIMUM_FIELD_WIDTH, width / 2) : item->sizeHint().width();
    }
    return width - used;
}

void ExtensionButtons::fit_buttons()
{
    if (m_buttons.is_empty())
        return;
    auto available = available_width();
    auto spacing = qMax(0, m_layout->spacing());
    size_t fitting = m_buttons.size();
    if (available != INT_MAX) {
        // NB: The puzzle button always shows, since it holds every extension whose button did not fit.
        auto room = available - m_menu_button->width();
        auto per_button = button_widget(0)->width() + spacing;
        fitting = room <= 0 || per_button <= 0 ? 0 : min(m_buttons.size(), static_cast<size_t>(room / per_button));
    }

    Optional<size_t> popped_out;
    for (size_t index = 0; index < m_buttons.size(); ++index) {
        if (!m_popped_out_id.is_empty() && button_extension_id(index) == m_popped_out_id)
            popped_out = index;
    }
    for (size_t index = 0; index < m_buttons.size(); ++index) {
        bool shows = index < fitting;
        // NB: A button that shows for its open popup takes the place of the last one that fits.
        if (popped_out.has_value() && *popped_out >= fitting) {
            if (index == *popped_out)
                shows = true;
            else if (fitting > 0 && index == fitting - 1)
                shows = false;
        }
        if (auto* button = button_widget(index); button->isHidden() == shows)
            button->setVisible(shows);
    }
}

}
