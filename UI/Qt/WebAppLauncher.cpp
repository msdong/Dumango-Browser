/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/StringBuilder.h>
#include <LibURL/URL.h>
#include <LibWebView/WebApps.h>
#include <UI/Qt/StringUtils.h>
#include <UI/Qt/WebAppLauncher.h>

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QStandardPaths>

namespace Ladybird {

// https://specifications.freedesktop.org/desktop-entry-spec/latest/exec-variables.html
ByteString desktop_entry_exec_argument(StringView argument)
{
    StringBuilder builder;
    builder.append('"');
    for (auto c : argument) {
        if (c == '"' || c == '`' || c == '$' || c == '\\')
            builder.append('\\');
        // NB: A percent sign starts a field code, so one that is meant is doubled.
        if (c == '%')
            builder.append('%');
        builder.append(c);
    }
    builder.append('"');
    // NB: The whole value is a string of the desktop entry, whose own escapes then apply to the backslashes.
    return builder.to_byte_string().replace("\\"sv, "\\\\"sv);
}

#if defined(AK_OS_LINUX) || defined(AK_OS_BSD_GENERIC)
static QString launcher_path(StringView id)
{
    auto directory = QStandardPaths::writableLocation(QStandardPaths::ApplicationsLocation);
    return QDir(directory).filePath(QStringLiteral("dumango-app-%1.desktop").arg(QString::fromUtf8(WebView::WebAppStore::file_name_for(id).characters())));
}

static ByteString single_line(StringView text)
{
    StringBuilder builder;
    for (auto c : text)
        builder.append(c == '\n' || c == '\r' ? ' ' : c);
    return builder.to_byte_string();
}

ErrorOr<void> create_web_app_launcher(StringView id, StringView name, ByteString const& icon_path)
{
    auto path = launcher_path(id);
    QDir().mkpath(QFileInfo(path).absolutePath());

    auto app_url = ByteString::formatted("about:app?id={}", URL::percent_encode(id, URL::PercentEncodeSet::Component));
    auto executable = ak_byte_string_from_qstring(QCoreApplication::applicationFilePath());
    StringBuilder entry;
    entry.append("[Desktop Entry]\n"sv);
    entry.append("Type=Application\n"sv);
    entry.appendff("Name={}\n", single_line(name));
    entry.append("Comment=Web-App, geöffnet mit Dumango Browser\n"sv);
    entry.appendff("Exec={} {}\n", desktop_entry_exec_argument(executable), desktop_entry_exec_argument(app_url));
    entry.appendff("Icon={}\n", single_line(icon_path));
    entry.append("Terminal=false\n"sv);
    entry.append("Categories=Network;WebBrowser;\n"sv);

    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate))
        return Error::from_string_literal("The launcher of the app could not be written");
    file.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner);
    auto bytes = entry.string_view();
    if (file.write(bytes.characters_without_null_termination(), static_cast<qint64>(bytes.length())) != static_cast<qint64>(bytes.length()))
        return Error::from_string_literal("The launcher of the app could not be written");
    return {};
}

void remove_web_app_launcher(StringView id)
{
    QFile::remove(launcher_path(id));
}
#else
ErrorOr<void> create_web_app_launcher(StringView, StringView, ByteString const&)
{
    return Error::from_string_literal("Launchers for web apps are not supported on this system yet");
}

void remove_web_app_launcher(StringView)
{
}
#endif

}
