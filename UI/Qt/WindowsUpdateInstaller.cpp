/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

// Installs an update of Dumango Browser on Windows, for the browser, which starts it with administrator rights after the
// user confirmed the Windows prompt:
//
//     dumango-install-update.exe <SHA-256 of the package in hex> <path of the package> <process ID of the browser>
//
// The package lies in a directory of the user, which anything running as the user can change, even while the user
// confirms the prompt. So it is copied into a directory that only administrators can change, and only that copy is
// checked and run. Beside the package lie the signed release list (<package>.releases.json) and its signature
// (<package>.releases.json.sig). The helper checks the signature against the release key itself, that the list has not
// expired, that it names the package with this SHA-256 and that its version is newer than this one, so that nothing but
// the installer of a signed release runs as administrator, whoever starts the helper.
//
// The helper then starts the checked copy of the installer without questions and ends, so that its own files can be
// replaced too. The installer waits until the browser and its helpers have ended, installs the new version and starts
// the browser again as the user, without administrator rights. Whatever fails before, the helper tells the user in German
// and starts the version that was there before.

#include <AK/ByteBuffer.h>
#include <AK/ByteString.h>
#include <AK/Hex.h>
#include <AK/ScopeGuard.h>
#include <AK/String.h>
#include <AK/StringView.h>
#include <AK/Vector.h>
#include <LibCore/BrowserVersion.h>
#include <LibCrypto/Hash/Hash.h>
#include <LibWebView/UpdateCheck.h>

#include <AK/Windows.h>
#include <bcrypt.h>
#include <sddl.h>
#include <shellapi.h>
#include <shlobj.h>
#include <string>

static constexpr u64 maximum_package_size = 1024ull * 1024 * 1024;
static constexpr u64 maximum_feed_size = 4ull * 1024 * 1024;
static constexpr u64 maximum_signature_size = 1024;

enum ExitCode : int {
    Installed = 0,
    InstallerFailed = 1,
    WrongArguments = 2,
    NotTheCheckedPackage = 3,
    CouldNotCopy = 4,
};

static ByteString narrow(wchar_t const* string)
{
    auto length = WideCharToMultiByte(CP_UTF8, 0, string, -1, nullptr, 0, nullptr, nullptr);
    if (length <= 1)
        return {};
    Vector<char> buffer;
    buffer.resize(static_cast<size_t>(length));
    WideCharToMultiByte(CP_UTF8, 0, string, -1, buffer.data(), length, nullptr, nullptr);
    return ByteString(buffer.data(), static_cast<size_t>(length - 1));
}

static void tell_user(wchar_t const* text)
{
    MessageBoxW(nullptr, text, L"Dumango Browser – Update", MB_OK | MB_ICONWARNING | MB_SETFOREGROUND | MB_TOPMOST);
}

// Opens a file of the user's directory for reading only, so that no one can change, replace or delete it while the
// helper reads it. A link is not followed: the handle must be the file itself.
static HANDLE open_locked(std::wstring const& path)
{
    auto handle = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
    if (handle == INVALID_HANDLE_VALUE)
        return handle;
    FILE_ATTRIBUTE_TAG_INFO info {};
    BY_HANDLE_FILE_INFORMATION file_info {};
    if (!GetFileInformationByHandleEx(handle, FileAttributeTagInfo, &info, sizeof(info)) || (info.FileAttributes & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_DIRECTORY)) != 0
        || !GetFileInformationByHandle(handle, &file_info) || file_info.nNumberOfLinks != 1) {
        CloseHandle(handle);
        return INVALID_HANDLE_VALUE;
    }
    return handle;
}

static Optional<ByteBuffer> read_small_file(std::wstring const& path, u64 maximum_size)
{
    auto handle = open_locked(path);
    if (handle == INVALID_HANDLE_VALUE)
        return {};
    ScopeGuard close = [&] { CloseHandle(handle); };
    LARGE_INTEGER size {};
    if (!GetFileSizeEx(handle, &size) || size.QuadPart <= 0 || static_cast<u64>(size.QuadPart) > maximum_size)
        return {};
    auto buffer = ByteBuffer::create_uninitialized(static_cast<size_t>(size.QuadPart));
    if (buffer.is_error())
        return {};
    DWORD read = 0;
    if (!ReadFile(handle, buffer.value().data(), static_cast<DWORD>(buffer.value().size()), &read, nullptr) || read != buffer.value().size())
        return {};
    return buffer.release_value();
}

// A directory that only SYSTEM and the administrators can open, with a name no one can know before, so that no one
// else can have made it, or put anything into it.
static Optional<std::wstring> make_private_directory()
{
    wchar_t* program_data = nullptr;
    if (FAILED(SHGetKnownFolderPath(FOLDERID_ProgramData, KF_FLAG_DEFAULT, nullptr, &program_data)))
        return {};
    std::wstring base = program_data;
    CoTaskMemFree(program_data);

    u8 random[16];
    if (!SUCCEEDED(BCryptGenRandom(nullptr, random, sizeof(random), BCRYPT_USE_SYSTEM_PREFERRED_RNG)))
        return {};
    std::wstring name = L"\\DumangoUpdate-";
    static constexpr wchar_t digits[] = L"0123456789abcdef";
    for (auto byte : random) {
        name += digits[byte >> 4];
        name += digits[byte & 0xf];
    }

    PSECURITY_DESCRIPTOR descriptor = nullptr;
    // Protected: nothing is inherited from ProgramData, where every user may make directories.
    if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(L"O:BAG:BAD:P(A;OICI;FA;;;SY)(A;OICI;FA;;;BA)", SDDL_REVISION_1, &descriptor, nullptr))
        return {};
    ScopeGuard free_descriptor = [&] { LocalFree(descriptor); };
    SECURITY_ATTRIBUTES attributes { sizeof(attributes), descriptor, FALSE };
    auto directory = base + name;
    if (!CreateDirectoryW(directory.c_str(), &attributes))
        return {};
    return directory;
}

static void remove_private_directory(std::wstring const& directory)
{
    WIN32_FIND_DATAW data {};
    auto find = FindFirstFileW((directory + L"\\*").c_str(), &data);
    if (find != INVALID_HANDLE_VALUE) {
        do {
            if (data.cFileName[0] != L'.')
                DeleteFileW((directory + L"\\" + data.cFileName).c_str());
        } while (FindNextFileW(find, &data));
        FindClose(find);
    }
    RemoveDirectoryW(directory.c_str());
}

// Copies the locked package into the private directory, and hashes what it copies.
static Optional<std::wstring> copy_and_hash(HANDLE source, std::wstring const& directory, u8 (&digest)[32])
{
    auto copy_path = directory + L"\\dumango-browser-setup.exe";
    auto target = CreateFileW(copy_path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (target == INVALID_HANDLE_VALUE)
        return {};
    ScopeGuard close = [&] { CloseHandle(target); };

    Crypto::Hash::Hasher hasher { Crypto::Hash::HashKind::SHA256 };
    Vector<u8> buffer;
    buffer.resize(1024 * 1024);
    u64 total = 0;
    for (;;) {
        DWORD read = 0;
        if (!ReadFile(source, buffer.data(), static_cast<DWORD>(buffer.size()), &read, nullptr))
            return {};
        if (read == 0)
            break;
        total += read;
        if (total > maximum_package_size)
            return {};
        DWORD written = 0;
        if (!WriteFile(target, buffer.data(), read, &written, nullptr) || written != read)
            return {};
        hasher.update(ReadonlyBytes { buffer.data(), read });
    }
    auto result = hasher.finish();
    if (result.size != sizeof(digest))
        return {};
    memcpy(digest, result.data.data(), sizeof(digest));
    return copy_path;
}

// The browser ends by itself once it started the helper; a new one may start only once it is gone.
static void wait_for_browser(DWORD browser_pid)
{
    if (auto browser = OpenProcess(SYNCHRONIZE, FALSE, browser_pid)) {
        WaitForSingleObject(browser, 60'000);
        CloseHandle(browser);
    }
}

// Starts the browser as the user who is logged in, without administrator rights: Explorer starts what it is given with
// the rights of the desktop's user.
static void start_browser(std::wstring const& browser)
{
    wchar_t windows[MAX_PATH] {};
    if (GetWindowsDirectoryW(windows, MAX_PATH) == 0)
        return;
    std::wstring explorer = std::wstring(windows) + L"\\explorer.exe";
    std::wstring command_line = L"\"" + explorer + L"\" \"" + browser + L"\"";
    STARTUPINFOW startup {};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION process {};
    if (CreateProcessW(explorer.c_str(), command_line.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &startup, &process)) {
        CloseHandle(process.hThread);
        CloseHandle(process.hProcess);
    }
}

static int run(int argc, wchar_t** argv)
{
    // The helper lies in the directory of the installation, beside the browser, where only administrators can write.
    wchar_t own_path[MAX_PATH * 2] {};
    auto own_length = GetModuleFileNameW(nullptr, own_path, MAX_PATH * 2);
    if (own_length == 0 || own_length >= MAX_PATH * 2)
        return WrongArguments;
    std::wstring binary_directory(own_path, own_length);
    binary_directory.resize(binary_directory.find_last_of(L'\\'));
    auto browser = binary_directory + L"\\ladybird.exe";
    // The installation has bin\, libexec\ and share\ under its own directory.
    auto installation_directory = binary_directory.substr(0, binary_directory.find_last_of(L'\\'));

    if (argc != 4) {
        tell_user(L"Das Update-Programm wurde falsch aufgerufen. Es wurde nichts installiert.");
        return WrongArguments;
    }

    auto expected_hex = narrow(argv[1]);
    std::wstring package = argv[2];
    auto browser_pid = static_cast<DWORD>(wcstoul(argv[3], nullptr, 10));
    auto expected = decode_hex(expected_hex);
    if (expected.is_error() || expected.value().size() != 32 || package.size() < 5 || !package.ends_with(L".exe")) {
        tell_user(L"Das Update-Programm wurde falsch aufgerufen. Es wurde nichts installiert.");
        wait_for_browser(browser_pid);
        start_browser(browser);
        return WrongArguments;
    }

    auto fail = [&](wchar_t const* text, int code) {
        tell_user(text);
        wait_for_browser(browser_pid);
        start_browser(browser);
        return code;
    };

    // The package and its signed release list stay locked from here on, until the copy is made.
    auto source = open_locked(package);
    if (source == INVALID_HANDLE_VALUE)
        return fail(L"Das geladene Update ließ sich nicht öffnen. Es wurde nichts installiert; die bisherige Version bleibt erhalten.", CouldNotCopy);
    ScopeGuard close_source = [&] {
        if (source != INVALID_HANDLE_VALUE)
            CloseHandle(source);
    };
    auto feed = read_small_file(package + L".releases.json", maximum_feed_size);
    auto signature = read_small_file(package + L".releases.json.sig", maximum_signature_size);
    if (!feed.has_value() || !signature.has_value())
        return fail(L"Die signierte Versionsliste des Updates fehlt. Es wurde nichts installiert; die bisherige Version bleibt erhalten.", NotTheCheckedPackage);

    auto now = UnixDateTime::now();
    if (WebView::verify_release_feed(feed->bytes(), StringView { signature->bytes() }, now, {}).is_error())
        return fail(L"Die Versionsliste des Updates trägt keine gültige Signatur oder ist abgelaufen. Es wurde nichts installiert; die bisherige Version bleibt erhalten.", NotTheCheckedPackage);

    // The package must be the installer of a release that the signed list names for this Windows, under the same name
    // and with the same SHA-256, and newer than this version.
    WebView::SystemDescription system;
    system.install_method = WebView::InstallMethod::WindowsInstaller;
#if ARCH(X86_64)
    system.architecture = WebView::Architecture::X86_64;
#elif ARCH(AARCH64)
    system.architecture = WebView::Architecture::AArch64;
#endif
    auto file_name = narrow(package.substr(package.find_last_of(L'\\') + 1).c_str());
    auto newest = WebView::newest_release_for_system(StringView { feed->bytes() }, system);
    if (newest.is_error() || !newest.value().has_value() || !WebView::is_newer_version(*newest.value(), BROWSER_VERSION ""sv))
        return fail(L"Die signierte Versionsliste nennt keine neuere Version für Windows. Es wurde nichts installiert.", NotTheCheckedPackage);
    auto release = WebView::update_package_for_system(StringView { feed->bytes() }, *newest.value(), system);
    if (release.is_error() || !release.value().has_value() || release.value()->file_name.bytes_as_string_view() != file_name.view()
        || release.value()->sha256.bytes() != expected.value().bytes())
        return fail(L"Das geladene Update ist nicht das aus der signierten Versionsliste. Es wurde nichts installiert; die bisherige Version bleibt erhalten.", NotTheCheckedPackage);

    auto directory = make_private_directory();
    if (!directory.has_value())
        return fail(L"Für das Update ließ sich kein geschützter Ordner anlegen. Es wurde nichts installiert; die bisherige Version bleibt erhalten.", CouldNotCopy);
    auto keep_directory = false;
    ScopeGuard remove_directory = [&] {
        if (!keep_directory)
            remove_private_directory(*directory);
    };

    u8 digest[32];
    auto copy = copy_and_hash(source, *directory, digest);
    CloseHandle(source);
    source = INVALID_HANDLE_VALUE;
    if (!copy.has_value())
        return fail(L"Das Update ließ sich nicht in einen geschützten Ordner kopieren. Es wurde nichts installiert; die bisherige Version bleibt erhalten.", CouldNotCopy);
    if (ReadonlyBytes { digest, sizeof(digest) } != expected.value().bytes())
        return fail(L"Das geladene Update ist nicht das aus der signierten Versionsliste. Es wurde nichts installiert; die bisherige Version bleibt erhalten.", NotTheCheckedPackage);

    // The installer waits until the browser has ended, installs into the directory that the installation has, asks
    // nothing and starts the browser again. It removes its copy once Windows starts the next time.
    std::wstring command_line = L"\"" + *copy + L"\" /S /UPDATE /D=" + installation_directory;
    STARTUPINFOW startup {};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION process {};
    if (!CreateProcessW(copy->c_str(), command_line.data(), nullptr, nullptr, FALSE, 0, nullptr, directory->c_str(), &startup, &process))
        return fail(L"Das Installationsprogramm ließ sich nicht starten. Es wurde nichts installiert; die bisherige Version bleibt erhalten.", InstallerFailed);
    keep_directory = true;
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
    return Installed;
}

int WINAPI wWinMain(HINSTANCE, HINSTANCE, LPWSTR, int)
{
    int argc = 0;
    auto** argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (!argv)
        return WrongArguments;
    auto result = run(argc, argv);
    LocalFree(argv);
    return result;
}
