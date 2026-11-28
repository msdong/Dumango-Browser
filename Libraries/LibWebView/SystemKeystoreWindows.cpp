/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/LexicalPath.h>
#include <AK/ScopeGuard.h>
#include <LibCore/File.h>
#include <LibFileSystem/FileSystem.h>
#include <LibWebView/SystemKeystore.h>

#include <windows.h>

#include <dpapi.h>

// The Data Protection API seals a secret to the user's Windows login, so only that user can unseal it. The sealed
// secret is kept beside the profile's other data.
namespace WebView::SystemKeystore {

static ByteString sealed_secret_path(StringView name, StringView profile)
{
    return LexicalPath::join(profile, ByteString::formatted("{}.dpapi", name)).string();
}

bool is_available()
{
    return true;
}

ErrorOr<Optional<ByteBuffer>> load_secret(StringView name, StringView profile)
{
    auto path = sealed_secret_path(name, profile);
    if (!FileSystem::exists(path))
        return OptionalNone {};

    auto file = TRY(Core::File::open(path, Core::File::OpenMode::Read));
    auto sealed = TRY(file->read_until_eof());

    DATA_BLOB input { static_cast<DWORD>(sealed.size()), sealed.data() };
    DATA_BLOB output {};
    if (!CryptUnprotectData(&input, nullptr, nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &output))
        return Error::from_windows_error();
    ScopeGuard free_output = [&] {
        SecureZeroMemory(output.pbData, output.cbData);
        LocalFree(output.pbData);
    };
    return TRY(ByteBuffer::copy(output.pbData, output.cbData));
}

ErrorOr<void> store_secret(StringView name, StringView profile, StringView label, ReadonlyBytes secret)
{
    // NB: DPAPI keeps no label; the sealed file's name says what it holds.
    (void)label;

    DATA_BLOB input { static_cast<DWORD>(secret.size()), const_cast<BYTE*>(secret.data()) };
    DATA_BLOB output {};
    if (!CryptProtectData(&input, nullptr, nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &output))
        return Error::from_windows_error();
    ScopeGuard free_output = [&] { LocalFree(output.pbData); };

    auto file = TRY(Core::File::open(sealed_secret_path(name, profile), Core::File::OpenMode::Write | Core::File::OpenMode::Truncate));
    TRY(file->write_until_depleted({ output.pbData, output.cbData }));
    return {};
}

ErrorOr<void> remove_secret(StringView name, StringView profile)
{
    auto path = sealed_secret_path(name, profile);
    if (FileSystem::exists(path))
        TRY(FileSystem::remove(path, FileSystem::RecursionMode::Disallowed));
    return {};
}

ErrorOr<Optional<ByteBuffer>> load_application_secret(StringView)
{
    return Error::from_string_literal("No secrets of other applications on this platform");
}

}
