/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/ByteString.h>
#include <AK/LexicalPath.h>
#include <LibCore/File.h>
#include <LibCore/Process.h>
#include <LibCore/System.h>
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

// Starts a probe that stands in for the browser, ends it the hard way as the task manager would, and returns how many of
// its two children are left. The installer of an update cannot replace the files of a helper that stays behind.
static size_t children_left_after_their_parent_is_killed(StringView kind_of_children, bool children_die_with_parent)
{
    ByteString probe = WINDOWS_SANDBOX_PROBE_PATH;
    Vector<ByteString> arguments { "parent", kind_of_children, children_die_with_parent ? "die-with-parent"sv : "outlive-parent"sv };
    auto pipe = MUST(Core::System::pipe2(O_CLOEXEC));
    Core::ProcessSpawnOptions options {
        .name = "WindowsSandboxProbe"sv,
        .executable = probe,
        .arguments = arguments,
    };
    options.file_actions.append(Core::FileAction::DupFd { .write_fd = pipe[1], .fd = STDOUT_FILENO });
    auto parent = MUST(Core::Process::spawn(options));
    MUST(Core::System::close(pipe[1]));

    StringBuilder output;
    while (!output.string_view().contains('\n')) {
        char buffer[64];
        auto size = MUST(Core::System::read(pipe[0], { buffer, sizeof(buffer) }));
        if (size == 0)
            break;
        output.append(StringView { buffer, static_cast<size_t>(size) });
    }
    MUST(Core::System::close(pipe[0]));

    Vector<HANDLE> children;
    for (auto pid : output.string_view().trim_whitespace().split_view(' ')) {
        auto* child = OpenProcess(SYNCHRONIZE | PROCESS_TERMINATE, FALSE, pid.to_number<DWORD>().value());
        VERIFY(child);
        children.append(child);
    }
    EXPECT_EQ(children.size(), 2uz);
    for (auto* child : children)
        EXPECT_EQ(WaitForSingleObject(child, 200), static_cast<DWORD>(WAIT_TIMEOUT));

    MUST(Core::Process::terminate_process(parent.pid(), Core::Process::TerminationMode::Forceful));
    (void)MUST(parent.wait_for_termination());

    size_t left = 0;
    for (auto* child : children) {
        // NB: The ones that must outlive their parent get only a moment to prove that they do not end by themselves.
        if (WaitForSingleObject(child, children_die_with_parent ? 5000 : 500) != WAIT_OBJECT_0) {
            ++left;
            TerminateProcess(child, 1);
        }
        CloseHandle(child);
    }
    return left;
}

TEST_CASE(helpers_end_with_a_killed_browser)
{
    for (auto kind : { "unconfined"sv, "renderer"sv, "network"sv, "gpu"sv }) {
        EXPECT_EQ(children_left_after_their_parent_is_killed(kind, true), 0uz);
        EXPECT_EQ(children_left_after_their_parent_is_killed(kind, false), 2uz);
    }
}
