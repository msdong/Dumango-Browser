/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <QColor>
#include <QDialog>
#include <QString>

class QHBoxLayout;
class QLabel;
class QPushButton;
class QAbstractButton;
class QLineEdit;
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
        Bank,
        BankingWindow,
        PrivateWindow,
        Continue,
        Clock,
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
    // A large choice with its own symbol, a title and one line about it, which closes nothing by itself. The recommended
    // one is framed in the dialog's color and says so.
    QAbstractButton* add_option(Symbol, QString const& title, QString const& description, bool recommended = false);
    // A quiet button that reads like a link, on the left of the buttons.
    QPushButton* add_link_button(QString const&);
    // A field for a password or PIN, with a key at its start and a button at its end that shows what was typed.
    QLineEdit* add_secret_field(QString const& placeholder);

    // A symbol of the dialogs as a small icon, and an eye at the end of a password field that shows or hides it, for the
    // browser's other prompts to look alike.
    static QIcon symbol_icon(Symbol, QColor const&, int size, qreal device_pixel_ratio);
    static void add_reveal_toggle(QLineEdit&, QColor const&, qreal device_pixel_ratio);
    // A row with a small symbol, a label and a control, centered under the content.
    void add_labeled_row(Symbol, QString const& label, QWidget* control);

protected:
    virtual void paintEvent(QPaintEvent*) override;

private:
    // A dialog that draws its own title bar has rounded corners, which it paints itself.
    bool m_rounded { false };
    QColor m_accent;
    QVBoxLayout* m_options { nullptr };
    QVBoxLayout* m_content { nullptr };
    QVBoxLayout* m_outer { nullptr };
    QVBoxLayout* m_body { nullptr };
    QHBoxLayout* m_buttons { nullptr };
};

}
