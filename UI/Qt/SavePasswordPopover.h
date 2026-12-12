/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/Function.h>
#include <LibWebView/ViewImplementation.h>
#include <UI/Qt/Popover.h>

class QLineEdit;

namespace Ladybird {

// Asks at the address bar whether to save or update the password the user signed in with, with the account's name and
// the password shown for the user to correct before they are kept, as Brave does, or tells that the password the browser
// suggested was kept. It answers exactly once, as the prompt that opened it expects.
class SavePasswordPopover final : public Popover {
public:
    AK_ALLOC_WITH_KMALLOC;

    SavePasswordPopover(QWidget* parent, WebView::PasswordPromptRequest const&, QString const& site, WebView::PasswordPromptCallback);
    virtual ~SavePasswordPopover() override;

private:
    virtual void hideEvent(QHideEvent*) override;
    void answer(WebView::PasswordPromptAnswer);

    WebView::PasswordPromptCallback m_callback;
    QLineEdit* m_username { nullptr };
    QLineEdit* m_password { nullptr };
};

}
