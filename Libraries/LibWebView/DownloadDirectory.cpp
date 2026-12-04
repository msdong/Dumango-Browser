/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/AnyOf.h>
#include <AK/CharacterTypes.h>
#include <AK/LexicalPath.h>
#include <AK/Random.h>
#include <AK/Utf8View.h>
#include <LibCore/File.h>
#include <LibCore/StandardPaths.h>
#include <LibFileSystem/FileSystem.h>
#include <LibWebView/DownloadDirectory.h>
#include <LibWebView/LocalFileRoot.h>

namespace WebView {

// NB: On Windows, a path names the same folder whichever case and slashes it uses, and starts with a drive letter or a
//     network share. Paths are compared there as "/c:/dir", so that LexicalPath takes them as absolute.
static ByteString comparable_path(StringView path)
{
#if defined(AK_OS_WINDOWS)
    auto normalized = ByteString { path }.replace("\\"sv, "/"sv).to_lowercase();
    if (!normalized.starts_with('/'))
        normalized = ByteString::formatted("/{}", normalized);
    return LexicalPath::canonicalized_path(move(normalized));
#else
    return LexicalPath::canonicalized_path(path);
#endif
}

static bool is_absolute(StringView path)
{
#if defined(AK_OS_WINDOWS)
    if (path.length() >= 3 && is_ascii_alpha(path[0]) && path[1] == ':' && (path[2] == '/' || path[2] == '\\'))
        return true;
    return path.starts_with("//"sv) || path.starts_with("\\\\"sv);
#else
    return LexicalPath::is_absolute_path(path);
#endif
}

DownloadDirectoryPolicy::DownloadDirectoryPolicy(Vector<ByteString> protected_directories)
{
    for (auto& directory : protected_directories) {
        if (directory.is_empty())
            continue;
        // NB: A protected folder reached through a symbolic link is protected where it really is, too.
        if (auto resolved = resolve(directory); !resolved.is_error())
            m_protected_directories.append(comparable_path(resolved.value()));
        m_protected_directories.append(comparable_path(directory));
    }
}

DownloadDirectoryPolicy DownloadDirectoryPolicy::for_current_user(Vector<ByteString> profile_directories)
{
    auto home = Core::StandardPaths::home_directory();
    // The folders of settings and programs: on Linux the login items, user services, application launchers and
    // programs on the search path live there, on Windows the startup folder and programs installed for the user.
    profile_directories.append(Core::StandardPaths::config_directory());
    profile_directories.append(Core::StandardPaths::cache_directory());
#if defined(AK_OS_WINDOWS)
    profile_directories.append(LexicalPath { Core::StandardPaths::user_data_directory() }.parent().string());
#else
    profile_directories.append(Core::StandardPaths::user_data_directory());
    profile_directories.append(LexicalPath::join(home, ".local"sv).string());
    profile_directories.append(LexicalPath::join(home, ".ssh"sv).string());
    profile_directories.append(LexicalPath::join(home, ".gnupg"sv).string());
    profile_directories.append(LexicalPath::join(home, ".config"sv).string());
    if (auto runtime = Core::StandardPaths::runtime_directory(); !runtime.is_error())
        profile_directories.append(runtime.release_value());
#endif
    return DownloadDirectoryPolicy { move(profile_directories) };
}

ErrorOr<ByteString> DownloadDirectoryPolicy::resolve(StringView directory) const
{
    if (directory.is_empty() || !is_absolute(directory))
        return Error::from_string_literal("Bitte einen Ordner mit vollständigem Pfad wählen.");
    if (!Utf8View { directory }.validate())
        return Error::from_string_literal("Der Name des Ordners enthält Zeichen, die nicht unterstützt werden.");
    if (!FileSystem::is_directory(directory))
        return Error::from_string_literal("Diesen Ordner gibt es nicht.");

#if defined(AK_OS_WINDOWS)
    // NB: FileSystem::real_path() does not resolve links on Windows; the system resolves what is open.
    auto file = Core::File::open(directory, Core::File::OpenMode::Read);
    if (file.is_error())
        return Error::from_string_literal("Auf diesen Ordner kann nicht zugegriffen werden.");
    auto resolved = final_path_of_open_file(file.value()->fd());
    if (resolved.is_error())
        return Error::from_string_literal("Auf diesen Ordner kann nicht zugegriffen werden.");
    return resolved.release_value();
#else
    auto resolved = FileSystem::real_path(directory);
    if (resolved.is_error())
        return Error::from_string_literal("Auf diesen Ordner kann nicht zugegriffen werden.");
    return resolved.release_value();
#endif
}

bool DownloadDirectoryPolicy::is_protected(StringView resolved_directory) const
{
    LexicalPath directory { comparable_path(resolved_directory) };
    return any_of(m_protected_directories, [&](auto const& protected_directory) {
        LexicalPath protected_path { protected_directory };
        return directory.string() == protected_path.string() || directory.is_child_of(protected_path);
    });
}

ErrorOr<ByteString> DownloadDirectoryPolicy::check(StringView directory) const
{
    auto resolved = TRY(resolve(directory));
    if (is_protected(resolved))
        return Error::from_string_literal("Hier speichert der Browser keine Downloads: Der Ordner enthält Einstellungen oder Programme, die von selbst starten könnten.");

    // NB: Only writing shows whether the folder takes files, as rights, read-only drives and network shares all decide.
    auto probe = LexicalPath::join(resolved, ByteString::formatted(".dumango-schreibprobe-{:08x}", get_random<u32>())).string();
    auto file = Core::File::open(probe, Core::File::OpenMode::Write | Core::File::OpenMode::MustBeNew, 0600);
    if (file.is_error())
        return Error::from_string_literal("In diesen Ordner kann nicht gespeichert werden.");
    file.value()->close();
    (void)FileSystem::remove(probe, FileSystem::RecursionMode::Disallowed);

    return resolved;
}

bool DownloadDirectoryPolicy::is_usable(StringView directory) const
{
    auto resolved = resolve(directory);
    return !resolved.is_error() && !is_protected(resolved.value());
}

ByteString download_directory_for_display(StringView directory)
{
#if defined(AK_OS_WINDOWS)
    return ByteString { directory }.replace("/"sv, "\\"sv);
#else
    return directory;
#endif
}

}
