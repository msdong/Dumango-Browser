/*
 * Copyright (c) 2022, Andreas Kling <andreas@ladybird.org>
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/StringBuilder.h>
#include <AK/Utf16StringBuilder.h>
#include <LibURL/Parser.h>
#include <UI/Qt/StringUtils.h>

#include <QApplication>
#include <QFont>
#include <QRegularExpression>

AK::ByteString ak_byte_string_from_qstring(QString const& qstring)
{
    auto utf8_data = qstring.toUtf8();
    return AK::ByteString(utf8_data.data(), utf8_data.size());
}

AK::ByteString ak_byte_string_from_qbytearray(QByteArray const& qbytearray)
{
    return AK::ByteString(qbytearray.data(), qbytearray.size());
}

String ak_string_from_qstring(QString const& qstring)
{
    auto utf8_data = qstring.toUtf8();
    return MUST(String::from_utf8(StringView(utf8_data.data(), utf8_data.size())));
}

QString qstring_from_ak_string(StringView ak_string)
{
    return QString::fromUtf8(ak_string.characters_without_null_termination(), static_cast<qsizetype>(ak_string.length()));
}

Utf16String utf16_string_from_qstring(QString const& string)
{
    return Utf16String::from_utf16({ reinterpret_cast<char16_t const*>(string.utf16()), static_cast<size_t>(string.size()) });
}

QString qstring_from_utf16_string(Utf16View const& string)
{
    if (string.has_ascii_storage())
        return qstring_from_ak_string(string.ascii_bytes());
    if (string.has_latin1_storage()) {
        auto latin1 = string.latin1_span();
        return QString::fromLatin1(reinterpret_cast<char const*>(latin1.data()), static_cast<qsizetype>(latin1.size()));
    }
    return QString::fromUtf16(string.utf16_span().data(), static_cast<qsizetype>(string.length_in_code_units()));
}

QString vqformatted(StringView format, AK::TypeErasedFormatParams& parameters)
{
    Utf16StringBuilder builder;
    MUST(vformat(builder, format, parameters));
    return with_system_font_sizes(qstring_from_utf16_string(builder.view()));
}

static double system_font_scale()
{
    static double const scale = [] {
        auto font = QApplication::font();
        // NB: A point is 1/72 inch and a logical pixel 1/96 inch; Qt scales both for high-density displays itself.
        auto pixels = font.pixelSize() > 0 ? static_cast<double>(font.pixelSize()) : font.pointSizeF() * 96.0 / 72.0;
        if (pixels <= 0)
            return 1.0;
        // A system font out of all proportion is taken no further than half again or two thirds of the design size.
        return clamp(pixels / 13.0, 0.85, 1.5);
    }();
    return scale;
}

QString with_system_font_sizes(QString style_sheet)
{
    if (!style_sheet.contains(QStringLiteral("font-size")) || !QApplication::instance())
        return style_sheet;
    static QRegularExpression const font_size(QStringLiteral("font-size:\\s*(\\d+(?:\\.\\d+)?)px"));
    auto scale = system_font_scale();
    QString result;
    qsizetype last = 0;
    auto matches = font_size.globalMatch(style_sheet);
    while (matches.hasNext()) {
        auto match = matches.next();
        result += style_sheet.mid(last, match.capturedStart() - last);
        auto size = match.captured(1).toDouble() * scale;
        result += QStringLiteral("font-size: %1px").arg(qRound(size));
        last = match.capturedEnd();
    }
    result += style_sheet.mid(last);
    return result;
}

QByteArray qbytearray_from_ak_string(StringView ak_string)
{
    return { ak_string.characters_without_null_termination(), static_cast<qsizetype>(ak_string.length()) };
}

URL::URL ak_url_from_qurl(QUrl const& qurl)
{
    auto encoded_url = qurl.toEncoded();
    return URL::Parser::basic_parse(StringView(encoded_url.constData(), encoded_url.size())).value();
}
