/*
 * Copyright (c) 2022, Andreas Kling <andreas@ladybird.org>
 * Copyright (c) 2023, Andrew Kaster <akaster@serenityos.org>
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/AnyOf.h>
#include <AK/JsonObject.h>
#include <AK/JsonValue.h>
#include <AK/LexicalPath.h>
#include <AK/Utf16String.h>
#include <LibCore/Directory.h>
#include <LibCore/File.h>
#include <LibCore/System.h>
#include <LibFileSystem/FileSystem.h>
#include <LibURL/URL.h>
#include <LibWebCommon/HTML/SelectedFile.h>
#include <LibWebView/BrowsingSession.h>
#include <LibWebView/Utilities.h>

#if defined(AK_OS_WINDOWS)
#    include <AK/Windows.h>
#endif

#if defined(AK_OS_LINUX)
#    include <linux/magic.h>
#endif

namespace WebView {

ErrorOr<Web::HTML::SelectedFile> create_selected_file(ByteString const& file_path)
{
    // FIXME: Implement the File and Directory Entries API.
    //        https://wicg.github.io/entries-api/
    if (FileSystem::is_directory(file_path))
        return Error::from_string_literal("Only files may currently be selected");

    // https://html.spec.whatwg.org/multipage/input.html#file-upload-state-(type=file):concept-input-file-path
    // Filenames must not contain path components, even in the case that a user has selected an entire directory
    // hierarchy or multiple files with the same name from different directories.
    auto name = Utf16String::from_utf8(LexicalPath::basename(file_path));

    auto file = TRY(Core::File::open(file_path, Core::File::OpenMode::Read));
    return Web::HTML::SelectedFile { move(name), IPC::File::adopt_file(move(file)) };
}

static ErrorOr<OpenedLocalFile> open_local_file(ByteString const& path, Optional<ReadonlySpan<LocalFileRoot>> roots)
{
#if defined(AK_OS_WINDOWS)
    auto file = TRY(Core::File::open(path, Core::File::OpenMode::Read));

    // Files and directories are disk handles, while devices and pipes are not.
    if (GetFileType(to_handle(file->fd())) != FILE_TYPE_DISK)
        return Error::from_errno(EACCES);

    // NB: The roots are checked against what was opened, with its links and junctions resolved, so neither a link nor
    //     a change of the path after the check reaches a file outside them.
    auto canonical_path = TRY(final_path_of_open_file(file->fd()));
    if (roots.has_value() && !any_of(*roots, [&](auto const& root) { return root.covers(canonical_path); }))
        return Error::from_errno(EACCES);
    return OpenedLocalFile { IPC::File::adopt_file(move(file)), move(canonical_path) };
#else
    auto canonical_path = TRY(FileSystem::real_path(path));
    if (roots.has_value() && !any_of(*roots, [&](auto const& root) { return root.covers(canonical_path); }))
        return Error::from_errno(EACCES);

#    if defined(AK_OS_MACOS)
    // A /dev/fd entry opens a descriptor of the UI process, which reads as whatever file is behind it. Only the path
    // says it's on devfs, so this is checked before the open.
    auto path_file_system = TRY(Core::System::statfs(canonical_path));
    if (StringView { path_file_system.f_fstypename, strnlen(path_file_system.f_fstypename, sizeof(path_file_system.f_fstypename)) } == "devfs"sv)
        return Error::from_errno(EACCES);
#    endif

    auto file = TRY(Core::File::open_regular_file_or_directory(canonical_path));

#    if defined(AK_OS_LINUX)
    // procfs and sysfs can be mounted anywhere and expose information about the opening process.
    auto file_system = TRY(Core::System::fstatfs(file->fd()));
    if (file_system.f_type == PROC_SUPER_MAGIC || file_system.f_type == SYSFS_MAGIC)
        return Error::from_errno(EACCES);
#    endif

    return OpenedLocalFile { IPC::File::adopt_file(move(file)), move(canonical_path) };
#endif
}

ErrorOr<OpenedLocalFile> open_local_file_for_renderer(ByteString const& path, ReadonlySpan<LocalFileRoot> roots)
{
    // NB: A renderer without any root may read nothing.
    if (roots.is_empty())
        return Error::from_errno(EACCES);
    return open_local_file(path, roots);
}

ErrorOr<OpenedLocalFile> open_local_file_the_user_chose(ByteString const& path)
{
    return open_local_file(path, {});
}

ErrorOr<JsonObject> read_json_file(ByteString const& path)
{
    auto file = Core::File::open(path, Core::File::OpenMode::Read);
    if (file.is_error()) {
        if (file.error().is_errno() && file.error().code() == ENOENT)
            return JsonObject {};
        return file.release_error();
    }

    auto contents = TRY(file.value()->read_until_eof());
    auto json = TRY(JsonValue::from_string(contents));

    if (!json.is_object())
        return Error::from_string_literal("Expected parsed JSON value to be an object");
    return move(json.as_object());
}

static ErrorOr<void> write_private_file(ByteString const& path, StringView contents)
{
    auto file = TRY(Core::File::open(path, Core::File::OpenMode::Write | Core::File::OpenMode::Truncate, 0600));
#if !defined(AK_OS_WINDOWS)
    (void)Core::System::fchmod(file->fd(), 0600);
#endif
    return file->write_until_depleted(contents);
}

ErrorOr<void> write_json_file(ByteString const& path, JsonValue const& value)
{
    auto directory = LexicalPath { path }.parent();
    // NB: What the browser keeps as JSON is the user's own, such as bookmarks and passkeys, which no one else on the
    //     system reads. A file written by an older version gets the same permissions.
    TRY(Core::Directory::create(directory, Core::Directory::CreateDirectories::Yes, 0700));

    // NB: The new contents take the place of the old ones in one step, so that the user loses nothing if the browser
    //     ends or the disk is full halfway through. A link stays a link to the file it names.
    auto target = path;
    if (auto real_path = FileSystem::real_path(path); !real_path.is_error())
        target = real_path.release_value();
    auto temporary_path = ByteString::formatted("{}.tmp", target);
    auto contents = value.serialized();

    if (auto written = write_private_file(temporary_path, contents); written.is_error()) {
        // NB: Where nothing was created, the folder may not allow new files while the file itself can be written.
        if (!FileSystem::exists(temporary_path) && FileSystem::exists(target))
            return write_private_file(target, contents);
        (void)FileSystem::remove(temporary_path, FileSystem::RecursionMode::Disallowed);
        return written.release_error();
    }
    if (Core::System::rename(temporary_path, target).is_error()) {
        // NB: Another program, such as a virus scanner on Windows, may hold on to the old file.
        auto written = write_private_file(target, contents);
        (void)FileSystem::remove(temporary_path, FileSystem::RecursionMode::Disallowed);
        return written;
    }
    return {};
}

void use_standard_system_bus_address()
{
#if defined(AK_OS_LINUX)
    if (getenv("DBUS_SYSTEM_BUS_ADDRESS"))
        return;
    for (auto path : { "/run/dbus/system_bus_socket"sv, "/var/run/dbus/system_bus_socket"sv }) {
        if (Core::System::access(path, F_OK).is_error())
            continue;
        auto address = ByteString::formatted("unix:path={}", path);
        setenv("DBUS_SYSTEM_BUS_ADDRESS", address.characters(), 0);
        return;
    }
#endif
}

ByteString sleep_inhibition_reason(StringView activity, URL::URL const& url, IsPrivate is_private)
{
    if (is_private == IsPrivate::Yes || !url.host().has_value())
        return activity;
    auto host = url.serialized_host();
    if (host.is_empty())
        return activity;
    return ByteString::formatted("{} ({})", activity, host);
}

}
