/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <QDialog>
#include <QString>

class QHBoxLayout;
class QLabel;
class QPushButton;
class QVBoxLayout;

namespace Ladybird {

// The browser's dialogs: a round, softly colored symbol that says what the dialog is about at a glance, a title, a line
// of explanation, what the dialog asks for, and the buttons, the main one in the symbol's color.
class ModernDialog final : public QDialog {
public:
    enum class Symbol {
        Success,
        Download,
        Information,
        Failed,
        Passkey,
        Lock,
        SecurityKey,
        Phishing,
    };

    enum class ButtonRole {
        Primary,
        Secondary,
        Destructive,
    };

    // The text is rich text, so a caller escapes what it puts in it.
    ModernDialog(QWidget* parent, Symbol, QString const& title, QString const& text);

    // Where what the dialog asks for goes: a field, a list, a hint.
    QVBoxLayout& content() { return *m_content; }
    // Draws the dialog's own title bar with the browser's logo and name in its middle, as the dialogs about the browser
    // itself do.
    void show_browser_header();
    void add_chip(QString const&);
    void add_detail(QString const& rich_text);
    void add_error(QString const&);
    // A bar that moves while the dialog waits for something.
    void add_busy_indicator();
    QPushButton* add_button(QString const&, ButtonRole);

protected:
    virtual void paintEvent(QPaintEvent*) override;

private:
    // A dialog that draws its own title bar has rounded corners, which it paints itself.
    bool m_rounded { false };
    QVBoxLayout* m_content { nullptr };
    QVBoxLayout* m_outer { nullptr };
    QVBoxLayout* m_body { nullptr };
    QHBoxLayout* m_buttons { nullptr };
};

}
