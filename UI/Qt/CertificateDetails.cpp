/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <UI/Qt/CertificateDetails.h>
#include <UI/Qt/StringUtils.h>

#include <QApplication>
#include <QClipboard>
#include <QDateTime>
#include <QFontDatabase>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QVBoxLayout>

namespace Ladybird {

static constexpr int SHOWN_NAMES = 12;

QString CertificateDetails::formatted_fingerprint(StringView fingerprint)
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

static QString date(i64 seconds)
{
    if (seconds <= 0)
        return QStringLiteral("unbekannt");
    return QDateTime::fromSecsSinceEpoch(seconds).toString(QStringLiteral("dd.MM.yyyy"));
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

// How long a certificate that is still valid has left, in the words a person would use.
static QString time_left(i64 not_after, i64 now)
{
    if (not_after <= 0 || not_after < now)
        return {};
    auto days = (not_after - now) / 86400;
    if (days == 0)
        return QStringLiteral("läuft heute ab");
    if (days == 1)
        return QStringLiteral("noch 1 Tag");
    return QStringLiteral("noch %1 Tage").arg(days);
}

enum class Status : u8 {
    Valid,
    TrustedByYou,
    Expired,
};

CertificateDetails::CertificateDetails(QWidget* parent, Requests::CertificateSummary const& certificate)
    : QWidget(parent)
{
    setAccessibleName(QStringLiteral("Zertifikat von %1").arg(qstring_from_ak_string(certificate.host)));

    auto now = QDateTime::currentSecsSinceEpoch();
    auto status = Status::Valid;
    if (certificate.not_after > 0 && certificate.not_after < now)
        status = Status::Expired;
    else if (certificate.trusted_by_exception)
        status = Status::TrustedByYou;

    // NB: The colors are those of a status, softened by the window color so they suit light and dark themes alike.
    auto accent = [&] {
        switch (status) {
        case Status::Valid:
            return QColor(0x2e, 0x9d, 0x5b);
        case Status::TrustedByYou:
            return QColor(0xc8, 0x8a, 0x12);
        case Status::Expired:
            return QColor(0xd1, 0x43, 0x43);
        }
        VERIFY_NOT_REACHED();
    }();
    auto window = palette().color(QPalette::Window);
    auto tint = QColor::fromRgbF(
        window.redF() * 0.86f + accent.redF() * 0.14f,
        window.greenF() * 0.86f + accent.greenF() * 0.14f,
        window.blueF() * 0.86f + accent.blueF() * 0.14f);
    auto muted = palette().color(QPalette::WindowText);
    muted.setAlphaF(0.62f);

    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(10);

    // A banner names the state of the certificate before any detail.
    auto* banner = new QWidget(this);
    banner->setObjectName("LadybirdCertificateBanner");
    banner->setAttribute(Qt::WA_StyledBackground);
    banner->setStyleSheet(QStringLiteral("#LadybirdCertificateBanner { background: %1; border-radius: 10px; }").arg(tint.name()));
    auto* banner_layout = new QHBoxLayout(banner);
    banner_layout->setContentsMargins(12, 10, 12, 10);
    banner_layout->setSpacing(10);

    auto* dot = new QLabel(banner);
    dot->setFixedSize(12, 12);
    dot->setStyleSheet(QStringLiteral("background: %1; border-radius: 6px;").arg(accent.name()));
    banner_layout->addWidget(dot, 0, Qt::AlignTop | Qt::AlignHCenter);

    auto* banner_text = new QVBoxLayout;
    banner_text->setSpacing(2);
    QString title;
    QString explanation;
    switch (status) {
    case Status::Valid:
        title = QStringLiteral("Zertifikat ist gültig");
        explanation = QStringLiteral("Von einer vertrauenswürdigen Stelle bestätigt. Die Verbindung ist verschlüsselt.");
        break;
    case Status::TrustedByYou:
        title = QStringLiteral("Von dir als vertrauenswürdig akzeptiert");
        explanation = QStringLiteral("Keine vertrauenswürdige Stelle bestätigt dieses Zertifikat. Die Verbindung ist verschlüsselt, weil du ihm vertraust.");
        break;
    case Status::Expired:
        title = QStringLiteral("Zertifikat ist abgelaufen");
        explanation = QStringLiteral("Die Website kann ihre Identität nicht mehr nachweisen.");
        break;
    }
    auto* title_label = new QLabel(title, banner);
    auto title_font = title_label->font();
    title_font.setBold(true);
    title_label->setFont(title_font);
    banner_text->addWidget(title_label);
    auto* explanation_label = value_label(*banner, explanation, Wrap::Yes);
    explanation_label->setStyleSheet(QStringLiteral("color: %1;").arg(muted.name(QColor::HexArgb)));
    banner_text->addWidget(explanation_label);
    banner_layout->addLayout(banner_text, 1);
    layout->addWidget(banner);

    auto* grid = new QGridLayout;
    grid->setHorizontalSpacing(14);
    grid->setVerticalSpacing(6);
    grid->setColumnStretch(1, 1);
    auto add_row = [&](QString const& name, QWidget* value) {
        auto row = grid->rowCount();
        auto* name_label = new QLabel(name, this);
        name_label->setStyleSheet(QStringLiteral("color: %1;").arg(muted.name(QColor::HexArgb)));
        grid->addWidget(name_label, row, 0, Qt::AlignLeft | Qt::AlignTop);
        grid->addWidget(value, row, 1);
    };

    add_row(QStringLiteral("Ausgestellt für"), value_label(*this, name_with_organization(certificate.subject_common_name, certificate.subject_organization), Wrap::Yes));
    add_row(QStringLiteral("Ausgestellt von"), value_label(*this, name_with_organization(certificate.issuer_common_name, certificate.issuer_organization), Wrap::Yes));

    auto validity = QStringLiteral("%1 – %2").arg(date(certificate.not_before), date(certificate.not_after));
    if (auto left = time_left(certificate.not_after, now); !left.isEmpty())
        validity = QStringLiteral("%1\n%2").arg(validity, left);
    add_row(QStringLiteral("Gültig"), value_label(*this, validity, Wrap::Yes));

    if (!certificate.names.is_empty()) {
        QStringList names;
        for (size_t i = 0; i < certificate.names.size() && i < SHOWN_NAMES; ++i)
            names.append(qstring_from_ak_string(certificate.names[i]));
        if (certificate.names.size() > SHOWN_NAMES)
            names.append(QStringLiteral("und %1 weitere").arg(certificate.names.size() - SHOWN_NAMES));
        add_row(QStringLiteral("Namen"), value_label(*this, names.join(QStringLiteral(", ")), Wrap::Yes));
    }

    layout->addLayout(grid);

    // The fingerprint gets the whole width: Its 32 pairs are shown in four lines of eight.
    auto fingerprint = formatted_fingerprint(certificate.fingerprint);
    auto fingerprint_lines = fingerprint;
    for (qsizetype i = 23; i < fingerprint_lines.size(); i += 24)
        fingerprint_lines[i] = '\n';

    auto* fingerprint_heading = new QHBoxLayout;
    fingerprint_heading->setContentsMargins(0, 2, 0, 0);
    auto* fingerprint_name = new QLabel(QStringLiteral("SHA-256-Fingerabdruck"), this);
    fingerprint_name->setStyleSheet(QStringLiteral("color: %1;").arg(muted.name(QColor::HexArgb)));
    fingerprint_heading->addWidget(fingerprint_name, 1);
    auto* copy = new QPushButton(QStringLiteral("Kopieren"), this);
    copy->setObjectName("LadybirdPopoverLink");
    copy->setAccessibleName(QStringLiteral("SHA-256-Fingerabdruck kopieren"));
    copy->setCursor(Qt::PointingHandCursor);
    copy->setAttribute(Qt::WA_LayoutUsesWidgetRect);
    QObject::connect(copy, &QPushButton::clicked, this, [copy, fingerprint] {
        QApplication::clipboard()->setText(fingerprint);
        copy->setText(QStringLiteral("Kopiert"));
    });
    fingerprint_heading->addWidget(copy);
    layout->addLayout(fingerprint_heading);

    auto* fingerprint_label = value_label(*this, fingerprint_lines);
    auto fixed_font = QFontDatabase::systemFont(QFontDatabase::FixedFont);
    fixed_font.setPointSizeF(fixed_font.pointSizeF() * 0.92);
    fingerprint_label->setFont(fixed_font);
    layout->addWidget(fingerprint_label);
}

}
