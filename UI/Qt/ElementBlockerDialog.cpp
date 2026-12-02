/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/JsonArray.h>
#include <AK/JsonObject.h>
#include <AK/JsonValue.h>
#include <LibWebView/Settings.h>
#include <UI/Qt/Application.h>
#include <UI/Qt/ElementBlockerDialog.h>
#include <UI/Qt/HubConnection.h>
#include <UI/Qt/ModernDialog.h>
#include <UI/Qt/StringUtils.h>

#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>

namespace Ladybird {

struct ElementBlockingCandidate {
    i64 node_id { 0 };
    QString rule;
    QString description;
};

static Vector<ElementBlockingCandidate> parse_candidates(String const& candidates_json)
{
    Vector<ElementBlockingCandidate> candidates;
    auto json = JsonValue::from_string(candidates_json);
    if (json.is_error() || !json.value().is_array())
        return candidates;

    json.value().as_array().for_each([&](JsonValue const& value) {
        if (!value.is_object())
            return;
        auto const& object = value.as_object();
        auto node = object.get_i64("node"sv);
        auto host = object.get_string("host"sv);
        auto selector = object.get_string("selector"sv);
        if (!node.has_value() || !host.has_value() || !selector.has_value())
            return;
        auto matches = object.get_i64("matches"sv).value_or(0);
        auto width = object.get_i64("width"sv).value_or(0);
        auto height = object.get_i64("height"sv).value_or(0);

        auto selector_text = qstring_from_ak_string(*selector);
        auto background = object.get_bool("background"sv).value_or(false);
        auto description = background
            ? QStringLiteral("Hintergrundbild entfernen   ·   %1 × %2 px").arg(width).arg(height)
            : QStringLiteral("%1   ·   %2 × %3 px").arg(selector_text).arg(width).arg(height);
        if (matches > 1)
            description += QStringLiteral("   ·   %1 Treffer auf der Seite").arg(matches);
        candidates.append({
            .node_id = *node,
            .rule = QStringLiteral("%1##%2").arg(qstring_from_ak_string(*host), selector_text),
            .description = description,
        });
    });
    return candidates;
}

void show_element_blocker_dialog(QWidget* parent, u64 view_id, String const& candidates_json)
{
    auto candidates = parse_candidates(candidates_json);
    if (candidates.is_empty()) {
        auto* dialog = new ModernDialog(parent, ModernDialog::Symbol::Information, QStringLiteral("Element blockieren"),
            QStringLiteral("Für dieses Element lässt sich keine Regel erstellen."));
        dialog->setAttribute(Qt::WA_DeleteOnClose);
        auto* close = dialog->add_button(QStringLiteral("Schließen"), ModernDialog::ButtonRole::Primary);
        QObject::connect(close, &QPushButton::clicked, dialog, &QDialog::accept);
        dialog->open();
        return;
    }

    auto* dialog = new ModernDialog(parent, ModernDialog::Symbol::Information, QStringLiteral("Element blockieren"),
        QStringLiteral("Wähle, was auf dieser Website ausgeblendet werden soll. Die Auswahl ist auf der Seite markiert."));
    dialog->setAttribute(Qt::WA_DeleteOnClose);

    auto* list = new QListWidget(dialog);
    list->setAccessibleName(QStringLiteral("Element oder umgebender Bereich"));
    for (auto const& candidate : candidates)
        list->addItem(candidate.description);
    list->setMinimumWidth(520);
    list->setMaximumHeight(200);
    dialog->content().addWidget(list);

    auto* rule_label = new QLabel(QStringLiteral("Regel"), dialog);
    rule_label->setObjectName("LadybirdDialogSection");
    dialog->content().addSpacing(6);
    dialog->content().addWidget(rule_label);
    auto* rule = new QLineEdit(dialog);
    rule->setAccessibleName(QStringLiteral("Regel"));
    dialog->content().addWidget(rule);
    dialog->add_detail(QStringLiteral("Die Regel steht danach unter Einstellungen → Inhaltsblocker → Eigene Filter, "
                                      "wo du sie ändern oder löschen kannst."));

    QObject::connect(list, &QListWidget::currentRowChanged, dialog, [candidates, rule, view_id](int row) {
        if (row < 0 || static_cast<size_t>(row) >= candidates.size())
            return;
        rule->setText(candidates[row].rule);
        HubConnection::the().async_view_highlight_element(view_id, Web::UniqueNodeID(candidates[row].node_id));
    });
    list->setCurrentRow(0);

    auto* cancel = dialog->add_button(QStringLiteral("Abbrechen"), ModernDialog::ButtonRole::Secondary);
    auto* block = dialog->add_button(QStringLiteral("Blockieren"), ModernDialog::ButtonRole::Primary);
    block->setDefault(true);
    QObject::connect(rule, &QLineEdit::textChanged, block, [block](QString const& text) {
        auto trimmed = text.trimmed();
        block->setEnabled(trimmed.contains(QStringLiteral("##")) && !trimmed.startsWith(QStringLiteral("!")));
    });
    QObject::connect(cancel, &QPushButton::clicked, dialog, &QDialog::reject);
    QObject::connect(block, &QPushButton::clicked, dialog, [dialog, rule] {
        if (Application::settings().add_custom_content_blocker_filter(ak_string_from_qstring(rule->text().trimmed())).is_error())
            return;
        dialog->accept();
    });
    QObject::connect(dialog, &QDialog::finished, dialog, [view_id](int) {
        HubConnection::the().async_view_clear_element_highlight(view_id);
    });
    dialog->open();
}

}
