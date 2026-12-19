/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <QApplication>
#include <QKeyEvent>
#include <QTabBar>
#include <QTimer>
#include <UI/Qt/Tab.h>
#include <UI/Qt/TabSelectionSettler.h>

namespace Ladybird {

TabSelectionSettler::TabSelectionSettler(QObject* parent, Function<void(Tab&)> on_settled)
    : QObject(parent)
    , m_on_settled(move(on_settled))
    , m_timer(new QTimer(this))
{
    m_timer->setSingleShot(true);
    m_timer->setInterval(settle_delay_ms);
    QObject::connect(m_timer, &QTimer::timeout, this, [this] { settle_now(); });
}

TabSelectionSettler::~TabSelectionSettler()
{
    watch_input(false);
}

void TabSelectionSettler::select_later(Tab& tab)
{
    m_pending_tab = &tab;
    m_timer->start();
    watch_input(true);
}

void TabSelectionSettler::cancel()
{
    m_pending_tab = nullptr;
    m_timer->stop();
    watch_input(false);
}

void TabSelectionSettler::settle_now()
{
    QPointer<Tab> tab = m_pending_tab;
    cancel();
    if (tab)
        m_on_settled(*tab);
}

void TabSelectionSettler::watch_input(bool watch)
{
    // NB: The application filters input only while a selection waits, which is a moment at a time.
    if (watch == m_watches_input)
        return;
    m_watches_input = watch;
    if (watch)
        qApp->installEventFilter(this);
    else
        qApp->removeEventFilter(this);
}

static bool widget_is_in_tab_strip(QWidget const& widget)
{
    for (auto const* ancestor = &widget; ancestor; ancestor = ancestor->parentWidget()) {
        if (qobject_cast<QTabBar const*>(ancestor))
            return true;
    }
    return false;
}

// Keys that move from tab to tab keep running through the tab strip, and so leave the selection waiting.
static bool moves_between_tabs(QKeyEvent const& event)
{
    auto key = event.key();
    if (key == Qt::Key_Control || key == Qt::Key_Shift || key == Qt::Key_Alt || key == Qt::Key_Meta)
        return true;
    auto modifiers = event.modifiers();
    if (modifiers.testFlag(Qt::ControlModifier) && (key == Qt::Key_Tab || key == Qt::Key_Backtab || key == Qt::Key_PageUp || key == Qt::Key_PageDown))
        return true;
    if ((modifiers.testFlag(Qt::ControlModifier) || modifiers.testFlag(Qt::AltModifier)) && key >= Qt::Key_1 && key <= Qt::Key_9)
        return true;
    return false;
}

bool TabSelectionSettler::eventFilter(QObject* object, QEvent* event)
{
    if (!m_pending_tab)
        return QObject::eventFilter(object, event);

    switch (event->type()) {
    case QEvent::KeyPress:
        if (!moves_between_tabs(static_cast<QKeyEvent const&>(*event)))
            settle_now();
        break;
    case QEvent::MouseButtonPress:
    case QEvent::MouseButtonDblClick: {
        // NB: A click on the tab strip picks a tab, which waits again. Any other click acts on the tab the user sees.
        auto* widget = qobject_cast<QWidget*>(object);
        auto* window = m_pending_tab->window();
        if (widget && widget->window() == window && !widget_is_in_tab_strip(*widget))
            settle_now();
        break;
    }
    default:
        break;
    }
    return QObject::eventFilter(object, event);
}

}
