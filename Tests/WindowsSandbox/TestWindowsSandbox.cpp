/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/ByteString.h>
#include <AK/LexicalPath.h>
#include <LibCore/Process.h>
#include <LibTest/TestCase.h>

#include <AK/Windows.h>
#include <winsock2.h>

// Starts the probe confined exactly as the browser starts its renderers and its network service, and checks which
// operations it could still perform. The probe stands in for a process that a page has taken over.

enum Operation : int {
    ReadUserFile = 1 << 0,
    WriteUserFolder = 1 << 1,
    StartProcess = 1 << 2,
    ReadClipboard = 1 << 3,
    ConnectToNetwork = 1 << 4,
    WriteUserRegistry = 1 << 5,
    CreatePipePair = 1 << 6,
};

// A file and a folder of the user, which stand in for the profile, documents and downloads.
struct UserData {
    UserData()
    {
        char temp[MAX_PATH] {};
        VERIFY(GetTempPathA(MAX_PATH, temp) > 0);
        char name[MAX_PATH] {};
        VERIFY(GetTempFileNameA(temp, "dsb", 0, name) != 0);
        file = name;
        HANDLE handle = CreateFileA(name, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
        VERIFY(handle != INVALID_HANDLE_VALUE);
        DWORD written = 0;
        VERIFY(WriteFile(handle, "geheim", 6, &written, nullptr));
        CloseHandle(handle);
        folder = LexicalPath::dirname(file);
    }
    ~UserData() { DeleteFileA(file.characters()); }

    ByteString file;
    ByteString folder;
};

// A listening socket on the loopback interface, which stands in for the network and for services of the machine.
struct Listener {
    Listener()
    {
        WSADATA data {};
        VERIFY(WSAStartup(MAKEWORD(2, 2), &data) == 0);
        sock = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        VERIFY(sock != INVALID_SOCKET);
        sockaddr_in address {};
        address.sin_family = AF_INET;
        address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        VERIFY(bind(sock, reinterpret_cast<sockaddr*>(&address), sizeof(address)) == 0);
        VERIFY(listen(sock, 8) == 0);
        int size = sizeof(address);
        VERIFY(getsockname(sock, reinterpret_cast<sockaddr*>(&address), &size) == 0);
        port = ntohs(address.sin_port);
    }
    ~Listener()
    {
        closesocket(sock);
        WSACleanup();
    }

    SOCKET sock { INVALID_SOCKET };
    u16 port { 0 };
};

static bool put_text_on_clipboard()
{
    if (!OpenClipboard(nullptr))
        return false;
    EmptyClipboard();
    auto memory = GlobalAlloc(GMEM_MOVEABLE, 16);
    if (!memory) {
        CloseClipboard();
        return false;
    }
    auto* text = static_cast<wchar_t*>(GlobalLock(memory));
    wcscpy_s(text, 8, L"geheim");
    GlobalUnlock(memory);
    bool placed = SetClipboardData(CF_UNICODETEXT, memory) != nullptr;
    CloseClipboard();
    return placed;
}

static int run_probe(StringView kind, UserData const& data, Listener const& listener)
{
    ByteString probe = WINDOWS_SANDBOX_PROBE_PATH;
    Vector<ByteString> arguments { kind, data.file, data.folder, ByteString::number(listener.port) };
    Core::ProcessSpawnOptions options {
        .name = "WindowsSandboxProbe"sv,
        .executable = probe,
        .arguments = arguments,
    };
    if (kind == "renderer"sv) {
        options.confine_as_renderer = true;
        options.folders_a_confined_process_reads = { LexicalPath::dirname(probe) };
    } else if (kind == "gpu"sv) {
        options.confine_as_gpu_service = true;
    } else {
        options.confine_as_network_service = true;
    }
    auto process = MUST(Core::Process::spawn(options));
    return MUST(process.wait_for_termination());
}

TEST_CASE(renderer_is_confined)
{
    UserData data;
    Listener listener;
    bool clipboard_is_testable = put_text_on_clipboard();

    auto result = run_probe("renderer"sv, data, listener);
    // NB: A sandbox that could not be applied must fail the test, not pass every check below.
    EXPECT_NE(result, 255);
    EXPECT_EQ(result & ReadUserFile, 0);
    EXPECT_EQ(result & WriteUserFolder, 0);
    EXPECT_EQ(result & StartProcess, 0);
    if (clipboard_is_testable)
        EXPECT_EQ(result & ReadClipboard, 0);
    EXPECT_EQ(result & ConnectToNetwork, 0);
    EXPECT_EQ(result & WriteUserRegistry, 0);
    // What a renderer needs must still work.
    EXPECT_NE(result & CreatePipePair, 0);
}

TEST_CASE(network_service_is_confined)
{
    UserData data;
    Listener listener;
    bool clipboard_is_testable = put_text_on_clipboard();

    auto result = run_probe("network"sv, data, listener);
    EXPECT_NE(result, 255);
    // The network service needs the network, and the profile to write its disk cache into.
    EXPECT_NE(result & ConnectToNetwork, 0);
    EXPECT_EQ(result & StartProcess, 0);
    if (clipboard_is_testable)
        EXPECT_EQ(result & ReadClipboard, 0);
    EXPECT_NE(result & CreatePipePair, 0);
}

// The compositor, the audio server and the WebRTC client keep medium integrity like the network service; the compositor
// may use the browser's window, but neither starts processes nor reads the clipboard.
TEST_CASE(gpu_service_is_confined)
{
    UserData data;
    Listener listener;
    bool clipboard_is_testable = put_text_on_clipboard();

    auto result = run_probe("gpu"sv, data, listener);
    EXPECT_NE(result, 255);
    EXPECT_EQ(result & StartProcess, 0);
    if (clipboard_is_testable)
        EXPECT_EQ(result & ReadClipboard, 0);
    EXPECT_NE(result & CreatePipePair, 0);
}
