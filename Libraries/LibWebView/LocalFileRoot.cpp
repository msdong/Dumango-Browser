/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/AnyOf.h>
#include <AK/LexicalPath.h>
#include <LibFileSystem/FileSystem.h>
#include <LibWebView/LocalFileRoot.h>

#if defined(AK_OS_WINDOWS)
#    include <AK/Vector.h>
#    include <AK/Windows.h>
#    include <LibCore/File.h>
#endif

namespace WebView {

#if defined(AK_OS_WINDOWS)
ErrorOr<ByteString> final_path_of_open_file(int fd)
{
    // NB: The system resolves symbolic links, junctions and short names of what is open, so the path can't be swapped
    //     between this check and the read.
    Vector<wchar_t> buffer;
    buffer.resize(MAX_PATH);
    DWORD length = 0;
    for (;;) {
        length = GetFinalPathNameByHandleW(to_handle(fd), buffer.data(), static_cast<DWORD>(buffer.size()), FILE_NAME_NORMALIZED | VOLUME_NAME_DOS);
        if (length == 0)
            return Error::from_windows_error();
        if (length < buffer.size())
            break;
        // Too small: the length then counts the terminating null as well.
        buffer.resize(length);
    }

    auto size = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, buffer.data(), static_cast<int>(length), nullptr, 0, nullptr, nullptr);
    if (size <= 0)
        return Error::from_windows_error();
    Vector<char> utf8;
    utf8.resize(size);
    if (WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, buffer.data(), static_cast<int>(length), utf8.data(), size, nullptr, nullptr) != size)
        return Error::from_windows_error();

    auto path = ByteString { utf8.data(), utf8.size() }.replace("\\"sv, "/"sv);
    if (path.starts_with("//?/UNC/"sv, CaseSensitivity::CaseInsensitive))
        return ByteString::formatted("//{}", path.substring_view(8));
    if (path.starts_with("//?/"sv))
        return path.substring(4);
    // Anything else, such as a volume without a drive letter, has no path that a root could name.
    return Error::from_errno(EACCES);
}
#endif

// NB: On Windows, a path names the same file whichever case and slashes it uses, and a drive letter or a network share
//     starts an absolute path. Paths are compared there as "/c:/dir/file", so that LexicalPath takes them as absolute.
static ByteString comparable_path(StringView path)
{
#if defined(AK_OS_WINDOWS)
    auto normalized = ByteString { path }.replace("\\"sv, "/"sv).to_lowercase();
    if (normalized.starts_with("//?/unc/"sv))
        normalized = ByteString::formatted("//{}", normalized.substring_view(8));
    else if (normalized.starts_with("//?/"sv))
        normalized = normalized.substring(4);
    if (!normalized.starts_with('/'))
        normalized = ByteString::formatted("/{}", normalized);
    return LexicalPath::canonicalized_path(move(normalized));
#else
    return path;
#endif
}

// NB: Every path here is canonical, and so absolute: is_child_of() takes any relative path to be under a directory.
bool LocalFileRoot::covers(StringView canonical_path) const
{
    auto candidate = comparable_path(canonical_path);
    auto root = comparable_path(path);
    if (scope == Scope::File)
        return candidate == root;
    return LexicalPath { candidate }.is_child_of(LexicalPath { root });
}

static ByteString resolved_directory(ByteString directory)
{
#if defined(AK_OS_WINDOWS)
    // FileSystem::real_path() doesn't resolve links on Windows, and takes a path with a drive letter to be relative.
    if (auto file = Core::File::open(directory, Core::File::OpenMode::Read); !file.is_error()) {
        if (auto resolved = final_path_of_open_file(file.value()->fd()); !resolved.is_error())
            return resolved.release_value();
    }
    return directory;
#else
    if (auto resolved = FileSystem::real_path(directory); !resolved.is_error())
        return resolved.release_value();
    return LexicalPath::canonicalized_path(move(directory));
#endif
}

LocalFileGrantPolicy::LocalFileGrantPolicy(ByteString home_directory, Vector<ByteString> profile_directories, Optional<ByteString> root_for_tests)
    : m_home_directory(resolved_directory(move(home_directory)))
{
    for (auto& directory : profile_directories)
        m_profile_directories.append(resolved_directory(move(directory)));
    if (root_for_tests.has_value())
        m_root_for_tests = resolved_directory(root_for_tests.release_value());
}

bool LocalFileGrantPolicy::may_grant_directory(StringView canonical_directory) const
{
    LexicalPath directory { comparable_path(canonical_directory) };
#if defined(AK_OS_WINDOWS)
    // A drive, a network server or a whole network share is as wide as the root of the file system. A drive's path
    //     starts with its letter and a colon, a share's with the server, which can't have a colon in its name.
    auto parts = directory.parts_view();
    auto is_on_a_drive = !parts.is_empty() && parts.first().ends_with(':');
    if (parts.size() <= (is_on_a_drive ? 1u : 2u))
        return false;
#endif
    if (directory.parts_view().is_empty() || LexicalPath { comparable_path(m_home_directory) }.is_child_of(directory))
        return false;
    return !any_of(m_profile_directories, [&](auto const& profile_directory) {
        LexicalPath protected_directory { comparable_path(profile_directory) };
        return protected_directory.is_child_of(directory) || directory.is_child_of(protected_directory);
    });
}

LocalFileRoot LocalFileGrantPolicy::root_for_opened_file(ByteString const& canonical_file_path) const
{
    if (m_root_for_tests.has_value() && LocalFileRoot { *m_root_for_tests, LocalFileRoot::Scope::Directory }.covers(canonical_file_path))
        return { *m_root_for_tests, LocalFileRoot::Scope::Directory };

    auto directory = LexicalPath::dirname(canonical_file_path);
    if (may_grant_directory(directory))
        return { move(directory), LocalFileRoot::Scope::Directory };
    return { canonical_file_path, LocalFileRoot::Scope::File };
}

Optional<LocalFileRoot> LocalFileGrantPolicy::restore(LocalFileRoot root) const
{
    if (root.scope == LocalFileRoot::Scope::File || root.path == m_root_for_tests || may_grant_directory(root.path))
        return root;
    return {};
}

}
