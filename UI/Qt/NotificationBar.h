/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/Function.h>
#include <AK/Vector.h>
#include <AK/kmalloc.h>

#include <QString>
#include <QWidget>

class QToolButton;

namespace Ladybird {

// A warning, or an offer to bring something back, in a bar above the pages of a window.
class NotificationBar final : public QWidget {
public:
    AK_ALLOC_WITH_KMALLOC;

    struct Button {
        QString label;
        Function<void()> on_click;
    };

    enum class Kind : u8 {
        Warning,
        // A bar tinted with the accent, whose first button is the one the bar is there for.
        Offer,
    };

    // The bar has a close button if `on_close` is set. A detail follows the message in a lighter color.
    NotificationBar(QWidget& parent, QString const& message, Vector<Button>, Function<void()> on_close, Kind = Kind::Warning, QString const& detail = {});

private:
    virtual bool event(QEvent*) override;
    virtual void paintEvent(QPaintEvent*) override;

    void update_chrome_style();

    Kind m_kind { Kind::Warning };
    QWidget* m_icon_area { nullptr };
    QToolButton* m_close_button { nullptr };
};

}
