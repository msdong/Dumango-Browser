/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <UI/Qt/CertificateDialog.h>
#include <UI/Qt/StringUtils.h>

#include <QApplication>
#include <QClipboard>
#include <QDateTime>
#include <QDialogButtonBox>
#include <QFontDatabase>
#include <QFormLayout>
#include <QLabel>
#include <QPushButton>
#include <QVBoxLayout>

namespace Ladybird {

static constexpr int SHOWN_NAMES = 12;

QString CertificateDialog::formatted_fingerprint(StringView fingerprint)
{
    QString formatted;
    for (size_t i = 0; i < fingerprint.length(); i += 2) {
        if (i > 0)
            formatted.append(':');
        formatted.append(qstring_from_ak_string(fingerprint.substring_view(i, min<size_t>(2, fingerprint.length() - i))).toUpper());
    }
    return formatted;
}

static QString name_with_organization(ByteString const& common_name, ByteString const& organization)
{
    auto name = qstring_from_ak_string(common_name);
    auto owner = qstring_from_ak_string(organization);
    if (name.isEmpty())
        return owner.isEmpty() ? QStringLiteral("Unbekannt") : owner;
    if (owner.isEmpty() || owner == name)
        return name;
    return QStringLiteral("%1 (%2)").arg(name, owner);
}

static QString date_time(i64 seconds)
{
    if (seconds <= 0)
        return QStringLiteral("Unbekannt");
    return QDateTime::fromSecsSinceEpoch(seconds).toString(QStringLiteral("dd.MM.yyyy, HH:mm 'Uhr'"));
}

enum class Wrap : u8 {
    No,
    Yes,
};

static QLabel* value_label(QWidget& parent, QString const& text, Wrap wrap = Wrap::No)
{
    auto* label = new QLabel(text, &parent);
    label->setTextFormat(Qt::PlainText);
    label->setTextInteractionFlags(Qt::TextSelectableByMouse | Qt::TextSelectableByKeyboard);
    label->setWordWrap(wrap == Wrap::Yes);
    return label;
}

CertificateDialog::CertificateDialog(QWidget* parent, Requests::CertificateSummary const& certificate)
    : QDialog(parent)
{
    setWindowTitle(QStringLiteral("Zertifikat von %1").arg(qstring_from_ak_string(certificate.host)));
    setMinimumWidth(460);

    auto* layout = new QVBoxLayout(this);
    layout->setSpacing(12);

    auto now = QDateTime::currentSecsSinceEpoch();
    QString status;
    if (certificate.trusted_by_exception)
        status = QStringLiteral("Keine vertrauenswürdige Stelle bestätigt dieses Zertifikat. Die Verbindung ist verschlüsselt, weil du dem Zertifikat vertraust.");
    else if (certificate.not_after > 0 && certificate.not_after < now)
        status = QStringLiteral("Das Zertifikat ist abgelaufen.");
    else
        status = QStringLiteral("Das Zertifikat ist gültig und von einer vertrauenswürdigen Stelle bestätigt. Die Verbindung ist verschlüsselt.");
    auto* status_label = value_label(*this, status, Wrap::Yes);
    layout->addWidget(status_label);

    auto* form = new QFormLayout;
    form->setLabelAlignment(Qt::AlignLeft | Qt::AlignTop);
    form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    form->setRowWrapPolicy(QFormLayout::WrapLongRows);
    form->addRow(QStringLiteral("Ausgestellt für:"), value_label(*this, name_with_organization(certificate.subject_common_name, certificate.subject_organization)));
    form->addRow(QStringLiteral("Ausgestellt von:"), value_label(*this, name_with_organization(certificate.issuer_common_name, certificate.issuer_organization)));
    form->addRow(QStringLiteral("Gültig ab:"), value_label(*this, date_time(certificate.not_before)));
    form->addRow(QStringLiteral("Gültig bis:"), value_label(*this, date_time(certificate.not_after)));

    if (!certificate.names.is_empty()) {
        QStringList names;
        for (size_t i = 0; i < certificate.names.size() && i < SHOWN_NAMES; ++i)
            names.append(qstring_from_ak_string(certificate.names[i]));
        if (certificate.names.size() > SHOWN_NAMES)
            names.append(QStringLiteral("und %1 weitere").arg(certificate.names.size() - SHOWN_NAMES));
        form->addRow(QStringLiteral("Gültig für:"), value_label(*this, names.join(QStringLiteral(", ")), Wrap::Yes));
    }

    auto fingerprint = formatted_fingerprint(certificate.fingerprint);
    // NB: The 32 pairs of a SHA-256 fingerprint are shown in two lines of 16, which fit the dialog.
    auto fingerprint_lines = fingerprint;
    if (fingerprint_lines.size() > 48)
        fingerprint_lines[47] = '\n';
    auto* fingerprint_label = value_label(*this, fingerprint_lines);
    fingerprint_label->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    form->addRow(QStringLiteral("SHA-256-Fingerabdruck:"), fingerprint_label);
    layout->addLayout(form);

    auto* buttons = new QDialogButtonBox(this);
    auto* copy = buttons->addButton(QStringLiteral("Fingerabdruck &kopieren"), QDialogButtonBox::ActionRole);
    QObject::connect(copy, &QPushButton::clicked, this, [fingerprint] {
        QApplication::clipboard()->setText(fingerprint);
    });
    auto* close = buttons->addButton(QStringLiteral("Schließen"), QDialogButtonBox::RejectRole);
    close->setDefault(true);
    QObject::connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    layout->addWidget(buttons);
    adjustSize();
}

}
