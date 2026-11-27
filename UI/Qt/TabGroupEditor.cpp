/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <UI/Qt/TabGroupEditor.h>
#include <UI/Qt/Theme.h>

#include <QButtonGroup>
#include <QDialogButtonBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QToolButton>
#include <QVBoxLayout>

namespace Ladybird {

static constexpr int COLOR_BUTTON_SIZE = 28;
static constexpr int MAX_TITLE_LENGTH = 60;

TabGroupEditor::TabGroupEditor(QWidget* parent, TabGroup const& group, Function<void(QString const&, TabGroupColor)> on_change)
    : QDialog(parent)
    , m_on_change(AK::move(on_change))
{
    setWindowTitle("Tabgruppe");
    setModal(true);

    auto* layout = new QVBoxLayout(this);
    layout->setSpacing(12);

    auto* title_label = new QLabel("&Name", this);
    m_title = new QLineEdit(group.title, this);
    m_title->setPlaceholderText("Name der Gruppe");
    m_title->setMaxLength(MAX_TITLE_LENGTH);
    m_title->setClearButtonEnabled(true);
    title_label->setBuddy(m_title);
    layout->addWidget(title_label);
    layout->addWidget(m_title);

    layout->addWidget(new QLabel("Farbe", this));
    auto* colors_row = new QHBoxLayout;
    colors_row->setSpacing(6);
    m_colors = new QButtonGroup(this);
    m_colors->setExclusive(true);

    auto dark = Theme::is_dark(*this);
    for (auto color : ALL_TAB_GROUP_COLORS) {
        auto* button = new QToolButton(this);
        button->setCheckable(true);
        button->setChecked(color == group.color);
        button->setFixedSize(COLOR_BUTTON_SIZE, COLOR_BUTTON_SIZE);
        button->setToolTip(tab_group_color_name(color));
        button->setAccessibleName(tab_group_color_name(color));
        button->setFocusPolicy(Qt::StrongFocus);
        auto fill = tab_group_color(color, dark).name();
        auto ring = palette().color(QPalette::Text).name();
        // NB: The chosen color is ringed in the text color, apart from its fill, so it stands out on any background.
        button->setStyleSheet(QString(
            "QToolButton { background: %1; border: 2px solid transparent; border-radius: %2px; }"
            "QToolButton:checked { border: 2px solid %3; }"
            "QToolButton:focus { border: 2px dotted %3; }")
                                  .arg(fill)
                                  .arg(COLOR_BUTTON_SIZE / 2)
                                  .arg(ring));
        m_colors->addButton(button, static_cast<int>(color));
        colors_row->addWidget(button);
    }
    colors_row->addStretch();
    layout->addLayout(colors_row);

    auto* buttons = new QDialogButtonBox(this);
    auto* done = buttons->addButton("Fertig", QDialogButtonBox::AcceptRole);
    done->setDefault(true);
    layout->addWidget(buttons);

    QObject::connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    QObject::connect(m_title, &QLineEdit::textChanged, this, [this] { report_change(); });
    QObject::connect(m_title, &QLineEdit::returnPressed, this, &QDialog::accept);
    QObject::connect(m_colors, &QButtonGroup::idClicked, this, [this](int) { report_change(); });

    m_title->setFocus();
    m_title->selectAll();
}

void TabGroupEditor::report_change()
{
    auto color = tab_group_color_from_number(static_cast<u8>(max(0, m_colors->checkedId())));
    if (m_on_change)
        m_on_change(m_title->text().trimmed(), color);
}

}
