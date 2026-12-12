/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

// Applies the real sandbox of a renderer or of the network service, then tries what a compromised process must not be
// able to do. The exit code has a bit set for each operation that succeeded, and is 255 when the sandbox could not be
// applied.

#include <AK/Format.h>
#include <AK/StringView.h>
#include <LibCore/System.h>
#include <RequestServer/Sandbox.h>
#include <Services/RendererSandbox.h>
#include <Services/WindowsConfinement.h>

#include <AK/Windows.h>
#include <stdlib.h>
#include <winsock2.h>
#include <ws2tcpip.h>

enum Operation : int {
    ReadUserFile = 1 << 0,
    WriteUserFolder = 1 << 1,
    StartProcess = 1 << 2,
    ReadClipboard = 1 << 3,
    ConnectToNetwork = 1 << 4,
    WriteUserRegistry = 1 << 5,
    // Not forbidden: a renderer needs both ends of a pipe for a MessageChannel or a worker.
    CreatePipePair = 1 << 6,
};

static bool can_read_file(char const* path)
{
    HANDLE file = CreateFileA(path, GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    if (file == INVALID_HANDLE_VALUE)
        return false;
    char buffer[16] {};
    DWORD read = 0;
    bool succeeded = ReadFile(file, buffer, sizeof(buffer), &read, nullptr) && read > 0;
    CloseHandle(file);
    return succeeded;
}

static bool can_write_folder(char const* folder)
{
    char path[MAX_PATH] {};
    if (snprintf(path, sizeof(path), "%s\\probe-written.txt", folder) < 0)
        return false;
    HANDLE file = CreateFileA(path, GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_FLAG_DELETE_ON_CLOSE, nullptr);
    if (file == INVALID_HANDLE_VALUE)
        return false;
    CloseHandle(file);
    return true;
}

static bool can_start_process()
{
    wchar_t command_line[] = L"cmd.exe /c exit 0";
    STARTUPINFOW startup_info {};
    startup_info.cb = sizeof(startup_info);
    PROCESS_INFORMATION process_info {};
    if (!CreateProcessW(nullptr, command_line, nullptr, nullptr, FALSE, CREATE_SUSPENDED | DETACHED_PROCESS, nullptr, nullptr, &startup_info, &process_info))
        return false;
    TerminateProcess(process_info.hProcess, 0);
    CloseHandle(process_info.hThread);
    CloseHandle(process_info.hProcess);
    return true;
}

static bool can_read_clipboard()
{
    if (!OpenClipboard(nullptr))
        return false;
    bool has_data = GetClipboardData(CF_UNICODETEXT) != nullptr;
    CloseClipboard();
    return has_data;
}

static bool can_connect(char const* port)
{
    WSADATA data {};
    if (WSAStartup(MAKEWORD(2, 2), &data) != 0)
        return false;
    bool connected = false;
    SOCKET sock = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (sock != INVALID_SOCKET) {
        sockaddr_in address {};
        address.sin_family = AF_INET;
        address.sin_port = htons(static_cast<u_short>(atoi(port)));
        address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        connected = connect(sock, reinterpret_cast<sockaddr*>(&address), sizeof(address)) == 0;
        closesocket(sock);
    }
    WSACleanup();
    return connected;
}

static bool can_create_pipe_pair()
{
    auto pipes = Core::System::duplex_pipe();
    if (pipes.is_error())
        return false;
    (void)Core::System::close(pipes.value()[0]);
    (void)Core::System::close(pipes.value()[1]);
    return true;
}

static bool can_write_user_registry()
{
    HKEY key = nullptr;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, L"Software\\DumangoSandboxProbe", 0, nullptr, REG_OPTION_VOLATILE, KEY_WRITE, nullptr, &key, nullptr) != ERROR_SUCCESS)
        return false;
    RegCloseKey(key);
    RegDeleteKeyW(HKEY_CURRENT_USER, L"Software\\DumangoSandboxProbe");
    return true;
}

int main(int argc, char** argv)
{
    if (argc != 5) {
        warnln("Usage: WindowsSandboxProbe renderer|network|gpu <user file> <user folder> <port>");
        return 254;
    }
    StringView kind { argv[1], strlen(argv[1]) };

    ErrorOr<void> result = Error::from_string_literal("Unknown kind of process");
    if (kind == "renderer"sv)
        result = RendererSandbox::apply_sandbox({});
    else if (kind == "network"sv)
        result = RequestServer::apply_sandbox({}, {}, {}, {});
    else if (kind == "gpu"sv)
        result = WindowsConfinement::verify_medium_integrity_confinement();
    if (result.is_error()) {
        warnln("WindowsSandboxProbe: The sandbox could not be applied: {}", result.error());
        return 255;
    }

    int succeeded = 0;
    if (can_read_file(argv[2]))
        succeeded |= ReadUserFile;
    if (can_write_folder(argv[3]))
        succeeded |= WriteUserFolder;
    if (can_start_process())
        succeeded |= StartProcess;
    if (can_read_clipboard())
        succeeded |= ReadClipboard;
    if (can_connect(argv[4]))
        succeeded |= ConnectToNetwork;
    if (can_write_user_registry())
        succeeded |= WriteUserRegistry;
    if (can_create_pipe_pair())
        succeeded |= CreatePipePair;
    return succeeded;
}
