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
#include <UI/Qt/RemoteView.h>
#include <UI/Qt/StringUtils.h>

#include <QCheckBox>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>

namespace Ladybird {

struct ElementBlockingCandidate {
    i64 node_id { 0 };
    QString rule;
    QString description;
    // Rules that let the page scroll again once a layer over it is hidden.
    Vector<QString> unlock_rules;
};

static QString describe_candidate(StringView kind, Optional<String> const& source, bool is_first_element)
{
    if (kind == "overlay"sv)
        return QStringLiteral("Ebene über der Seite, z. B. Cookie-Hinweis");
    if (kind == "background"sv)
        return QStringLiteral("Hintergrundbild");
    if (kind == "frame"sv)
        return source.has_value() ? qformatted("Eingebetteter Inhalt von {}", *source) : QStringLiteral("Eingebetteter Inhalt");
    if (kind == "image"sv)
        return source.has_value() ? qformatted("Bild von {}", *source) : QStringLiteral("Bild");
    if (kind == "video"sv)
        return QStringLiteral("Video");
    return is_first_element ? QStringLiteral("Angeklicktes Element") : QStringLiteral("Umgebender Bereich");
}

static Vector<ElementBlockingCandidate> parse_candidates(String const& candidates_json)
{
    Vector<ElementBlockingCandidate> candidates;
    auto json = JsonValue::from_string(candidates_json);
    if (json.is_error() || !json.value().is_array())
        return candidates;

    bool seen_element = false;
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
        String kind = object.get_bool("background"sv).value_or(false) ? "background"_string : "element"_string;
        if (auto kind_value = object.get_string("kind"sv); kind_value.has_value())
            kind = *kind_value;
        Optional<String> source;
        if (auto source_value = object.get_string("source"sv); source_value.has_value())
            source = *source_value;

        bool is_first_element = kind == "element"sv && !seen_element;
        if (kind.is_one_of("element"sv, "frame"sv, "image"sv, "video"sv))
            seen_element = true;
        auto description = QStringLiteral("%1   ·   %2 × %3 px").arg(describe_candidate(kind, source, is_first_element)).arg(width).arg(height);
        if (matches > 1)
            description += QStringLiteral("   ·   %1 Treffer auf der Seite").arg(matches);

        auto host_text = qstring_from_ak_string(*host);
        Vector<QString> unlock_rules;
        if (auto unlock = object.get_array("unlockScroll"sv); unlock.has_value()) {
            unlock->for_each([&](JsonValue const& rule) {
                if (rule.is_string())
                    unlock_rules.append(QStringLiteral("%1##%2").arg(host_text, qstring_from_ak_string(rule.as_string())));
            });
        }
        candidates.append({
            .node_id = *node,
            .rule = QStringLiteral("%1##%2").arg(host_text, qstring_from_ak_string(*selector)),
            .description = description,
            .unlock_rules = move(unlock_rules),
        });
    });
    return candidates;
}

void show_element_blocker_dialog(QWidget* parent, u64 view_id, String const& candidates_json)
{
    auto candidates = parse_candidates(candidates_json);
    if (candidates.is_empty()) {
        auto* dialog = new ModernDialog(parent, ModernDialog::Symbol::Information, QStringLiteral("Element blockieren"),
            QStringLiteral("Hier lässt sich nichts gezielt ausblenden. Klicke mit der rechten Maustaste direkt auf die Werbung "
                           "oder das störende Element."));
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
    for (auto const& candidate : candidates) {
        auto* item = new QListWidgetItem(candidate.description, list);
        item->setToolTip(candidate.rule);
    }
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

    // NB: A layer such as a cookie notice mostly keeps the page from scrolling while it shows.
    auto* unlock_scroll = new QCheckBox(QStringLiteral("Bildlauf der Seite wieder erlauben"), dialog);
    unlock_scroll->setChecked(true);
    unlock_scroll->setToolTip(QStringLiteral("Die Seite sperrt den Bildlauf, solange die Ebene sichtbar ist. Diese Regel hebt die Sperre auf."));
    dialog->content().addSpacing(4);
    dialog->content().addWidget(unlock_scroll);

    dialog->add_detail(QStringLiteral("Direkt danach kannst du es rückgängig machen. Später zeigen es die Website-Einstellungen "
                                      "in der Adressleiste wieder an, oder Einstellungen → Inhaltsblockierung → Ausgeblendete Elemente."));

    QObject::connect(list, &QListWidget::currentRowChanged, dialog, [candidates, rule, unlock_scroll, view_id](int row) {
        if (row < 0 || static_cast<size_t>(row) >= candidates.size())
            return;
        rule->setText(candidates[row].rule);
        unlock_scroll->setVisible(!candidates[row].unlock_rules.is_empty());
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
    QObject::connect(block, &QPushButton::clicked, dialog, [dialog, rule, list, unlock_scroll, candidates, view_id] {
        Vector<String> rules;
        rules.append(ak_string_from_qstring(rule->text().trimmed()));
        auto row = list->currentRow();
        if (row >= 0 && static_cast<size_t>(row) < candidates.size() && !unlock_scroll->isHidden() && unlock_scroll->isChecked()) {
            for (auto const& unlock_rule : candidates[row].unlock_rules)
                rules.append(ak_string_from_qstring(unlock_rule));
        }
        if (Application::settings().add_custom_content_blocker_filters(rules).is_error())
            return;
        dialog->accept();
        if (auto* view = RemoteView::find(view_id); view && view->on_element_hiding_rules_changed)
            view->on_element_hiding_rules_changed(rules, true);
    });
    QObject::connect(dialog, &QDialog::finished, dialog, [view_id](int) {
        HubConnection::the().async_view_clear_element_highlight(view_id);
    });
    dialog->open();
}

}
