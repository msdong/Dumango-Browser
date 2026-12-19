/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/Function.h>
#include <QObject>
#include <QPointer>

class QTimer;

namespace Ladybird {

class Tab;

// Selecting a tab that has not loaded starts its page, which takes processes to start. A user who runs through the tab
// strip, clicking or pressing Ctrl+Tab, would start a page for every tab passed on the way, and the one they stop at
// would wait behind all of them. So, like Firefox's tab switcher, the window waits until the user stays on such a tab
// for a moment, and only that tab loads. Until then the previous tab stays the one that commands act on. Any other key
// or click in the window settles the selection at once, so that it reaches the tab the user sees selected.
class TabSelectionSettler final : public QObject {
public:
    TabSelectionSettler(QObject* parent, Function<void(Tab&)> on_settled);
    virtual ~TabSelectionSettler() override;

    // How long the user has to stay on a tab before it loads.
    static constexpr int settle_delay_ms = 120;

    void select_later(Tab&);
    void cancel();
    void settle_now();
    Tab* pending_tab() const { return m_pending_tab; }

private:
    virtual bool eventFilter(QObject*, QEvent*) override;
    void watch_input(bool);

    Function<void(Tab&)> m_on_settled;
    QPointer<Tab> m_pending_tab;
    QTimer* m_timer { nullptr };
    bool m_watches_input { false };
};

}
