/*
 * Copyright (c) 2021-2022, Andreas Kling <kling@serenityos.org>
 * Copyright (c) 2021-2022, Kenneth Myhra <kennethmyhra@serenityos.org>
 * Copyright (c) 2021-2022, Sam Atkins <atkinssj@serenityos.org>
 * Copyright (c) 2022, Matthias Zimmerman <matthias291999@gmail.com>
 * Copyright (c) 2023, Cameron Youell <cameronyouell@gmail.com>
 * Copyright (c) 2024-2025, stasoid <stasoid@yahoo.com>
 * Copyright (c) 2025, ayeteadoe <ayeteadoe@gmail.com>
 * Copyright (c) 2026, Gregory Bertilson <gregory@ladybird.org>
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/Array.h>
#include <AK/ByteBuffer.h>
#include <AK/ByteString.h>
#include <AK/Checked.h>
#include <AK/NumericLimits.h>
#include <AK/Random.h>
#include <AK/ScopeGuard.h>
#include <AK/StringBuilder.h>
#include <LibCore/MappedFile.h>
#include <LibCore/Process.h>
#include <LibCore/SocketAddress.h>
#include <LibCore/System.h>
#include <direct.h>

#include <AK/Windows.h>
#include <sddl.h>
#include <ws2tcpip.h>

namespace Core::System {

int windows_socketpair(SOCKET socks[2], int make_overlapped);

ErrorOr<void> close(int handle)
{
    if (is_socket(handle)) {
        if (closesocket(handle))
            return Error::from_windows_error();
    } else {
        if (!CloseHandle(to_handle(handle)))
            return Error::from_windows_error();
    }
    return {};
}

// Windows takes paths as UTF-16; ours are UTF-8.
static ErrorOr<Vector<wchar_t>> wide_path(StringView path)
{
    if (path.is_empty())
        return Error::from_errno(ENOENT);
    if (path.contains('\0'))
        return Error::from_errno(EINVAL);
    auto length = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, path.characters_without_null_termination(), static_cast<int>(path.length()), nullptr, 0);
    if (length <= 0)
        return Error::from_errno(EINVAL);
    Vector<wchar_t> wide;
    TRY(wide.try_resize(static_cast<size_t>(length) + 1));
    MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, path.characters_without_null_termination(), static_cast<int>(path.length()), wide.data(), length);
    wide[static_cast<size_t>(length)] = L'\0';
    return wide;
}

// The errno that POSIX code expects for the common Windows errors, so that checks for ENOENT or EEXIST work alike.
static Error error_from_last_windows_error(StringView function)
{
    auto code = GetLastError();
    switch (code) {
    case ERROR_FILE_NOT_FOUND:
    case ERROR_PATH_NOT_FOUND:
    case ERROR_INVALID_NAME:
        return Error::from_syscall(function, ENOENT);
    case ERROR_ALREADY_EXISTS:
    case ERROR_FILE_EXISTS:
        return Error::from_syscall(function, EEXIST);
    case ERROR_ACCESS_DENIED:
    case ERROR_SHARING_VIOLATION:
    case ERROR_LOCK_VIOLATION:
        return Error::from_syscall(function, EACCES);
    case ERROR_DIR_NOT_EMPTY:
        return Error::from_syscall(function, ENOTEMPTY);
    case ERROR_DISK_FULL:
        return Error::from_syscall(function, ENOSPC);
    default:
        return Error::from_windows_error(code);
    }
}

static time_t unix_time_from_file_time(FILETIME const& time)
{
    ULARGE_INTEGER value;
    value.LowPart = time.dwLowDateTime;
    value.HighPart = time.dwHighDateTime;
    // FILETIME counts 100 ns since 1601-01-01.
    static constexpr u64 seconds_from_1601_to_1970 = 11644473600ull;
    auto seconds = value.QuadPart / 10'000'000ull;
    return seconds < seconds_from_1601_to_1970 ? 0 : static_cast<time_t>(seconds - seconds_from_1601_to_1970);
}

static struct stat stat_from_attributes(DWORD attributes, u64 size, FILETIME const& accessed, FILETIME const& modified, FILETIME const& created, bool report_links)
{
    struct stat result {};
    if (report_links && (attributes & FILE_ATTRIBUTE_REPARSE_POINT))
        result.st_mode = S_IFLNK | 0777;
    else if (attributes & FILE_ATTRIBUTE_DIRECTORY)
        result.st_mode = S_IFDIR | 0700;
    else
        result.st_mode = S_IFREG | ((attributes & FILE_ATTRIBUTE_READONLY) ? 0400 : 0600);
    result.st_nlink = 1;
    // NB: Windows' struct stat has a size of 32 bits; a larger file says the largest size that fits.
    result.st_size = static_cast<decltype(result.st_size)>(min<u64>(size, static_cast<u64>(NumericLimits<decltype(result.st_size)>::max())));
    result.st_atime = unix_time_from_file_time(accessed);
    result.st_mtime = unix_time_from_file_time(modified);
    result.st_ctime = unix_time_from_file_time(created);
    return result;
}

static ErrorOr<struct stat> stat_of_path(StringView path, bool follow_links, StringView function)
{
    auto wide = TRY(wide_path(path));
    DWORD flags = FILE_FLAG_BACKUP_SEMANTICS;
    if (!follow_links)
        flags |= FILE_FLAG_OPEN_REPARSE_POINT;
    auto handle = CreateFileW(wide.data(), FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, flags, nullptr);
    if (handle == INVALID_HANDLE_VALUE)
        return error_from_last_windows_error(function);
    ScopeGuard close_handle = [&] { CloseHandle(handle); };
    BY_HANDLE_FILE_INFORMATION info {};
    if (!GetFileInformationByHandle(handle, &info))
        return error_from_last_windows_error(function);
    auto size = (static_cast<u64>(info.nFileSizeHigh) << 32) | info.nFileSizeLow;
    return stat_from_attributes(info.dwFileAttributes, size, info.ftLastAccessTime, info.ftLastWriteTime, info.ftCreationTime, !follow_links);
}

ErrorOr<struct stat> stat(StringView path)
{
    return stat_of_path(path, true, "stat"sv);
}

ErrorOr<struct stat> lstat(StringView path)
{
    return stat_of_path(path, false, "lstat"sv);
}

ErrorOr<struct stat> fstat(int fd)
{
    BY_HANDLE_FILE_INFORMATION info {};
    if (!GetFileInformationByHandle(to_handle(fd), &info))
        return error_from_last_windows_error("fstat"sv);
    auto size = (static_cast<u64>(info.nFileSizeHigh) << 32) | info.nFileSizeLow;
    return stat_from_attributes(info.dwFileAttributes, size, info.ftLastAccessTime, info.ftLastWriteTime, info.ftCreationTime, false);
}

ErrorOr<size_t> read(int fd, Bytes buffer)
{
    if (is_socket(fd))
        return recv(fd, buffer, 0);
    DWORD bytes_read = 0;
    auto size = static_cast<DWORD>(min<size_t>(buffer.size(), NumericLimits<DWORD>::max()));
    if (!ReadFile(to_handle(fd), buffer.data(), size, &bytes_read, nullptr)) {
        // The other end of a pipe that went away ends the input, as it does elsewhere.
        if (GetLastError() == ERROR_BROKEN_PIPE || GetLastError() == ERROR_HANDLE_EOF)
            return 0;
        return error_from_last_windows_error("read"sv);
    }
    return bytes_read;
}

ErrorOr<size_t> write(int fd, ReadonlyBytes buffer)
{
    if (is_socket(fd))
        return send(fd, buffer, 0);
    DWORD written = 0;
    auto size = static_cast<DWORD>(min<size_t>(buffer.size(), NumericLimits<DWORD>::max()));
    if (!WriteFile(to_handle(fd), buffer.data(), size, &written, nullptr)) {
        if (GetLastError() == ERROR_BROKEN_PIPE || GetLastError() == ERROR_NO_DATA)
            return Error::from_syscall("write"sv, EPIPE);
        return error_from_last_windows_error("write"sv);
    }
    return written;
}

ErrorOr<void> chmod(StringView pathname, mode_t)
{
    // NB: The file must exist, as it must for chmod() elsewhere.
    (void)TRY(stat(pathname));
    return {};
}

ErrorOr<void> fchmod(int, mode_t)
{
    return {};
}

ErrorOr<void> mkdir(StringView path, mode_t)
{
    auto wide = TRY(wide_path(path));
    if (!CreateDirectoryW(wide.data(), nullptr))
        return error_from_last_windows_error("mkdir"sv);
    return {};
}

ErrorOr<void> rmdir(StringView path)
{
    auto wide = TRY(wide_path(path));
    if (!RemoveDirectoryW(wide.data()))
        return error_from_last_windows_error("rmdir"sv);
    return {};
}

// Replaces the file at the new path, if there is one, as rename() does elsewhere.
ErrorOr<void> rename(StringView old_path, StringView new_path)
{
    auto old_wide = TRY(wide_path(old_path));
    auto new_wide = TRY(wide_path(new_path));
    if (!MoveFileExW(old_wide.data(), new_wide.data(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
        return error_from_last_windows_error("rename"sv);
    return {};
}

ErrorOr<void> unlink(StringView path)
{
    auto wide = TRY(wide_path(path));
    if (!DeleteFileW(wide.data()))
        return error_from_last_windows_error("unlink"sv);
    return {};
}

ErrorOr<void> set_socket_blocking(int socket, bool enabled)
{
    u_long value = enabled ? 0 : 1;
    if (::ioctlsocket(socket, FIONBIO, &value) == SOCKET_ERROR)
        return Error::from_windows_error();
    return {};
}

ErrorOr<ByteString> getcwd()
{
    auto* cwd = _getcwd(nullptr, 0);
    if (!cwd)
        return Error::from_syscall("getcwd"sv, errno);

    ByteString string_cwd(cwd);
    free(cwd);
    return string_cwd;
}

ErrorOr<void> chdir(StringView path)
{
    ByteString path_string = path;
    if (::_chdir(path_string.characters()) < 0)
        return Error::from_syscall("chdir"sv, errno);
    return {};
}

ErrorOr<void*> reserve_address_space(size_t size, [[maybe_unused]] MemoryTag tag)
{
    void* ptr = VirtualAlloc(nullptr, size, MEM_RESERVE, PAGE_NOACCESS);
    if (!ptr)
        return Error::from_windows_error();
    return ptr;
}

ErrorOr<void*> allocate_anonymous_memory(size_t size, [[maybe_unused]] MemoryTag tag)
{
    void* ptr = VirtualAlloc(nullptr, size, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    if (!ptr)
        return Error::from_windows_error();
    return ptr;
}

ErrorOr<void> commit_memory(void* address, size_t size, [[maybe_unused]] MemoryTag tag)
{
    if (!VirtualAlloc(address, size, MEM_COMMIT, PAGE_READWRITE))
        return Error::from_windows_error();
    return {};
}

ErrorOr<void> protect_memory_readonly(void* address, size_t size)
{
    if (size == 0)
        return {};
    DWORD previous_protection;
    if (!VirtualProtect(address, size, PAGE_READONLY, &previous_protection))
        return Error::from_windows_error();
    return {};
}

ErrorOr<void> decommit_memory(void* address, size_t size, [[maybe_unused]] MemoryTag tag)
{
    if (size == 0)
        return {};
    if (!VirtualFree(address, size, MEM_DECOMMIT))
        return Error::from_windows_error();
    return {};
}

ErrorOr<void> release_address_space(void* address, size_t size)
{
    // VirtualFree with MEM_RELEASE requires size == 0 and frees the entire reservation.
    (void)size;
    if (!VirtualFree(address, 0, MEM_RELEASE))
        return Error::from_windows_error();
    return {};
}

int getpid()
{
    return GetCurrentProcessId();
}

ErrorOr<int> dup(int handle)
{
    if (handle < 0) {
        return Error::from_windows_error(ERROR_INVALID_HANDLE);
    }
    if (is_socket(handle)) {
        WSAPROTOCOL_INFOW pi = {};
        if (WSADuplicateSocketW(handle, GetCurrentProcessId(), &pi))
            return Error::from_windows_error();
        SOCKET socket = WSASocketW(AF_INET, SOCK_STREAM, IPPROTO_TCP, &pi, 0, WSA_FLAG_OVERLAPPED | WSA_FLAG_NO_HANDLE_INHERIT);
        if (socket == INVALID_SOCKET)
            return Error::from_windows_error();
        return socket;
    } else {
        HANDLE new_handle = 0;
        if (!DuplicateHandle(GetCurrentProcess(), to_handle(handle), GetCurrentProcess(), &new_handle, 0, FALSE, DUPLICATE_SAME_ACCESS))
            return Error::from_windows_error();
        return to_fd(new_handle);
    }
}

bool is_socket(int handle)
{
    int type = 0;
    int length = sizeof(type);
    return ::getsockopt(static_cast<SOCKET>(handle), SOL_SOCKET, SO_TYPE, reinterpret_cast<char*>(&type), &length) == 0;
}

ErrorOr<void> bind(int sockfd, struct sockaddr const* name, socklen_t name_size)
{
    if (::bind(sockfd, name, name_size) == SOCKET_ERROR)
        return Error::from_windows_error();
    return {};
}

ErrorOr<void> listen(int sockfd, int backlog)
{
    if (::listen(sockfd, backlog) == SOCKET_ERROR)
        return Error::from_windows_error();
    return {};
}

ErrorOr<int> accept(int sockfd, struct sockaddr* addr, socklen_t* addr_size)
{
    auto fd = ::accept(sockfd, addr, addr_size);
    if (fd == INVALID_SOCKET)
        return Error::from_windows_error();
    return fd;
}

ErrorOr<void> connect(int sockfd, struct sockaddr const* address, socklen_t address_length)
{
    if (::connect(sockfd, address, address_length) == SOCKET_ERROR)
        return Error::from_windows_error();
    return {};
}

ErrorOr<size_t> send(int sockfd, ReadonlyBytes data, int flags)
{
    auto sent = ::send(sockfd, reinterpret_cast<char const*>(data.data()), static_cast<int>(data.size()), flags);

    if (sent == SOCKET_ERROR) {
        auto error = WSAGetLastError();

        return error == WSAEWOULDBLOCK
            ? Error::from_errno(EWOULDBLOCK)
            : Error::from_windows_error(error);
    }

    return sent;
}

ErrorOr<size_t> sendto(int sockfd, ReadonlyBytes data, int flags, struct sockaddr const* destination, socklen_t destination_length)
{
    auto sent = ::sendto(sockfd, reinterpret_cast<char const*>(data.data()), static_cast<int>(data.size()), flags, destination, destination_length);
    if (sent == SOCKET_ERROR)
        return Error::from_windows_error();
    return sent;
}

ErrorOr<size_t> recv(int sockfd, Bytes buffer, int flags)
{
    auto received = ::recv(sockfd, reinterpret_cast<char*>(buffer.data()), static_cast<int>(buffer.size()), flags);

    if (received == SOCKET_ERROR) {
        auto error = WSAGetLastError();

        return error == WSAEWOULDBLOCK
            ? Error::from_errno(EWOULDBLOCK)
            : Error::from_windows_error(error);
    }

    return received;
}

ErrorOr<size_t> recvfrom(int sockfd, Bytes buffer, int flags, struct sockaddr* address, socklen_t* address_length)
{
    auto received = ::recvfrom(sockfd, reinterpret_cast<char*>(buffer.data()), static_cast<int>(buffer.size()), flags, address, address_length);
    if (received == SOCKET_ERROR)
        return Error::from_windows_error();
    return received;
}

ErrorOr<void> getsockname(int sockfd, struct sockaddr* name, socklen_t* name_size)
{
    if (::getsockname(sockfd, name, name_size) == SOCKET_ERROR)
        return Error::from_windows_error();
    return {};
}

ErrorOr<void> setsockopt(int sockfd, int level, int option, void const* value, socklen_t value_size)
{
    if (::setsockopt(sockfd, level, option, static_cast<char const*>(value), value_size) == SOCKET_ERROR)
        return Error::from_windows_error();
    return {};
}

ErrorOr<void> socketpair(int domain, int type, int protocol, int sv[2])
{
    if (domain != AF_LOCAL || type != SOCK_STREAM || protocol != 0)
        return Error::from_string_literal("Unsupported argument value");

    SOCKET socks[2] = {};
    if (windows_socketpair(socks, true))
        return Error::from_windows_error();

    sv[0] = socks[0];
    sv[1] = socks[1];
    return {};
}

// A security descriptor that admits only the user this process runs as, where the default would let every user on
// the machine open what it protects for reading.
class CurrentUserOnlySecurityAttributes {
    AK_MAKE_NONCOPYABLE(CurrentUserOnlySecurityAttributes);
    AK_MAKE_NONMOVABLE(CurrentUserOnlySecurityAttributes);

public:
    AK_ALLOC_WITH_KMALLOC;

    static ErrorOr<NonnullOwnPtr<CurrentUserOnlySecurityAttributes>> create()
    {
        HANDLE token = nullptr;
        if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token))
            return Error::from_windows_error();
        ScopeGuard close_token = [&] { CloseHandle(token); };

        DWORD size = 0;
        GetTokenInformation(token, TokenUser, nullptr, 0, &size);
        auto user_buffer = TRY(ByteBuffer::create_zeroed(size));
        if (!GetTokenInformation(token, TokenUser, user_buffer.data(), size, &size))
            return Error::from_windows_error();

        LPSTR user_sid = nullptr;
        if (!ConvertSidToStringSidA(reinterpret_cast<TOKEN_USER*>(user_buffer.data())->User.Sid, &user_sid))
            return Error::from_windows_error();
        ScopeGuard free_sid = [&] { LocalFree(user_sid); };

        // A renderer's restricted token passes an access check only if its restricting SIDs pass it too. Of those, only
        // the SID of its own that no other process holds is admitted, so that the renderer can open the objects it
        // creates for itself, such as the second end of a pipe, and still nothing else can.
        StringBuilder restricting_entries;
        if (IsTokenRestricted(token)) {
            DWORD restricted_size = 0;
            GetTokenInformation(token, TokenRestrictedSids, nullptr, 0, &restricted_size);
            if (restricted_size > 0) {
                auto restricted_buffer = TRY(ByteBuffer::create_zeroed(restricted_size));
                if (!GetTokenInformation(token, TokenRestrictedSids, restricted_buffer.data(), restricted_size, &restricted_size))
                    return Error::from_windows_error();
                auto const& groups = *reinterpret_cast<TOKEN_GROUPS const*>(restricted_buffer.data());
                SID_IDENTIFIER_AUTHORITY const resource_manager = SECURITY_RESOURCE_MANAGER_AUTHORITY;
                for (DWORD i = 0; i < groups.GroupCount; ++i) {
                    auto const* authority = GetSidIdentifierAuthority(groups.Groups[i].Sid);
                    if (!authority || memcmp(authority, &resource_manager, sizeof(resource_manager)) != 0)
                        continue;
                    LPSTR restricting_sid = nullptr;
                    if (!ConvertSidToStringSidA(groups.Groups[i].Sid, &restricting_sid))
                        return Error::from_windows_error();
                    restricting_entries.appendff("(A;;GA;;;{})", restricting_sid);
                    LocalFree(restricting_sid);
                }
            }
        }

        // A process in an AppContainer must also pass with its package, so its own package is admitted as well.
        DWORD is_app_container = 0;
        DWORD is_app_container_size = 0;
        if (GetTokenInformation(token, TokenIsAppContainer, &is_app_container, sizeof(is_app_container), &is_app_container_size) && is_app_container) {
            DWORD package_size = 0;
            GetTokenInformation(token, TokenAppContainerSid, nullptr, 0, &package_size);
            if (package_size == 0)
                return Error::from_windows_error();
            auto package_buffer = TRY(ByteBuffer::create_zeroed(package_size));
            if (!GetTokenInformation(token, TokenAppContainerSid, package_buffer.data(), package_size, &package_size))
                return Error::from_windows_error();
            LPSTR package_sid = nullptr;
            if (!ConvertSidToStringSidA(reinterpret_cast<TOKEN_APPCONTAINER_INFORMATION*>(package_buffer.data())->TokenAppContainer, &package_sid))
                return Error::from_windows_error();
            restricting_entries.appendff("(A;;GA;;;{})", package_sid);
            LocalFree(package_sid);
        }

        auto descriptor_string = ByteString::formatted("D:P(A;;GA;;;{}){}", user_sid, restricting_entries.string_view());
        PSECURITY_DESCRIPTOR descriptor = nullptr;
        if (!ConvertStringSecurityDescriptorToSecurityDescriptorA(descriptor_string.characters(), SDDL_REVISION_1, &descriptor, nullptr))
            return Error::from_windows_error();
        return adopt_own(*new CurrentUserOnlySecurityAttributes(descriptor));
    }

    ~CurrentUserOnlySecurityAttributes()
    {
        LocalFree(m_attributes.lpSecurityDescriptor);
    }

    SECURITY_ATTRIBUTES* attributes() { return &m_attributes; }

private:
    explicit CurrentUserOnlySecurityAttributes(PSECURITY_DESCRIPTOR descriptor)
    {
        m_attributes.nLength = sizeof(m_attributes);
        m_attributes.lpSecurityDescriptor = descriptor;
        m_attributes.bInheritHandle = FALSE;
    }

    SECURITY_ATTRIBUTES m_attributes {};
};

static bool runs_in_app_container()
{
    static bool const is_app_container = [] {
        HANDLE token = nullptr;
        if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token))
            return false;
        DWORD value = 0;
        DWORD size = 0;
        bool result = GetTokenInformation(token, TokenIsAppContainer, &value, sizeof(value), &size) && value != 0;
        CloseHandle(token);
        return result;
    }();
    return is_app_container;
}

static ByteString unique_pipe_name()
{
    return ByteString::formatted("\\\\.\\pipe\\ladybird-{}-{:016x}", GetCurrentProcessId(), get_random<u64>());
}

// A process in an AppContainer, such as a renderer, may not create named pipes. It makes the two ends of an unnamed
// pipe instead, as CreatePipe() does, but both duplex or overlapped as asked: the server end is created without a name
// relative to the named pipe file system, and the client end is opened relative to the server end. Nothing else can
// open either end, as the pipe has no name.
namespace UnnamedPipe {

struct UnicodeString {
    USHORT length;
    USHORT maximum_length;
    PWSTR buffer;
};

struct ObjectAttributes {
    ULONG length;
    HANDLE root_directory;
    UnicodeString* object_name;
    ULONG attributes;
    void* security_descriptor;
    void* security_quality_of_service;
};

struct IoStatusBlock {
    union {
        LONG status;
        void* pointer;
    };
    ULONG_PTR information;
};

using NtOpenFileFunction = LONG(NTAPI*)(PHANDLE, ACCESS_MASK, ObjectAttributes*, IoStatusBlock*, ULONG, ULONG);
using NtCreateFileFunction = LONG(NTAPI*)(PHANDLE, ACCESS_MASK, ObjectAttributes*, IoStatusBlock*, PLARGE_INTEGER, ULONG, ULONG, ULONG, ULONG, void*, ULONG);
using NtCreateNamedPipeFileFunction = LONG(NTAPI*)(PHANDLE, ULONG, ObjectAttributes*, IoStatusBlock*, ULONG, ULONG, ULONG, ULONG, ULONG, ULONG, ULONG, ULONG, ULONG, PLARGE_INTEGER);

constexpr ULONG obj_inherit = 0x00000002;
constexpr ULONG obj_case_insensitive = 0x00000040;
constexpr ULONG file_open = 0x00000001;
constexpr ULONG file_create = 0x00000002;
constexpr ULONG file_synchronous_io_nonalert = 0x00000020;
constexpr ULONG file_non_directory_file = 0x00000040;
constexpr ULONG file_pipe_byte_stream_type = 0;
constexpr ULONG file_pipe_byte_stream_mode = 0;
constexpr ULONG file_pipe_queue_operation = 0;

struct Functions {
    NtOpenFileFunction open_file { nullptr };
    NtCreateFileFunction create_file { nullptr };
    NtCreateNamedPipeFileFunction create_named_pipe_file { nullptr };
};

static Functions const& functions()
{
    static Functions const result = [] {
        Functions f;
        if (auto* ntdll = GetModuleHandleW(L"ntdll.dll")) {
            f.open_file = reinterpret_cast<NtOpenFileFunction>(GetProcAddress(ntdll, "NtOpenFile"));
            f.create_file = reinterpret_cast<NtCreateFileFunction>(GetProcAddress(ntdll, "NtCreateFile"));
            f.create_named_pipe_file = reinterpret_cast<NtCreateNamedPipeFileFunction>(GetProcAddress(ntdll, "NtCreateNamedPipeFile"));
        }
        return f;
    }();
    return result;
}

struct Options {
    bool duplex { true };
    bool server_overlapped { true };
    bool client_overlapped { true };
    bool inheritable { false };
    DWORD buffer_size { 0 };
    SECURITY_ATTRIBUTES* security_attributes { nullptr };
};

// Returns the server end (read end of a one-way pipe) and the client end (write end).
static ErrorOr<Array<HANDLE, 2>> create(Options const& options)
{
    auto const& f = functions();
    if (!f.open_file || !f.create_file || !f.create_named_pipe_file)
        return Error::from_string_literal("The native pipe functions are not available");

    wchar_t root_path[] = L"\\Device\\NamedPipe\\";
    UnicodeString root_name { static_cast<USHORT>(sizeof(root_path) - sizeof(wchar_t)), static_cast<USHORT>(sizeof(root_path)), root_path };
    ObjectAttributes root_attributes { sizeof(ObjectAttributes), nullptr, &root_name, obj_case_insensitive, nullptr, nullptr };
    IoStatusBlock io {};
    HANDLE root = nullptr;
    if (f.open_file(&root, GENERIC_READ | SYNCHRONIZE, &root_attributes, &io, FILE_SHARE_READ | FILE_SHARE_WRITE, file_synchronous_io_nonalert) < 0)
        return Error::from_string_literal("Could not open the named pipe file system");
    ScopeGuard close_root = [&] { CloseHandle(root); };

    UnicodeString empty_name { 0, 0, nullptr };
    ULONG const attributes = options.inheritable ? obj_inherit : 0;
    void* security_descriptor = options.security_attributes ? options.security_attributes->lpSecurityDescriptor : nullptr;

    ObjectAttributes server_attributes { sizeof(ObjectAttributes), root, &empty_name, attributes, security_descriptor, nullptr };
    LARGE_INTEGER timeout {};
    timeout.QuadPart = -1200000000LL; // 120 s, as CreatePipe() uses.
    HANDLE server = nullptr;
    ACCESS_MASK server_access = SYNCHRONIZE | FILE_WRITE_ATTRIBUTES | GENERIC_READ | (options.duplex ? GENERIC_WRITE : 0);
    if (f.create_named_pipe_file(&server, server_access, &server_attributes, &io, FILE_SHARE_READ | FILE_SHARE_WRITE, file_create,
            options.server_overlapped ? 0 : file_synchronous_io_nonalert, file_pipe_byte_stream_type, file_pipe_byte_stream_mode,
            file_pipe_queue_operation, 1, options.buffer_size, options.buffer_size, &timeout)
        < 0)
        return Error::from_string_literal("Could not create an unnamed pipe");
    ArmedScopeGuard close_server = [&] { CloseHandle(server); };

    ObjectAttributes client_attributes { sizeof(ObjectAttributes), server, &empty_name, attributes, security_descriptor, nullptr };
    HANDLE client = nullptr;
    ACCESS_MASK client_access = SYNCHRONIZE | FILE_READ_ATTRIBUTES | GENERIC_WRITE | (options.duplex ? GENERIC_READ : 0);
    if (f.create_file(&client, client_access, &client_attributes, &io, nullptr, 0, FILE_SHARE_READ | FILE_SHARE_WRITE, file_open,
            file_non_directory_file | (options.client_overlapped ? 0 : file_synchronous_io_nonalert), nullptr, 0)
        < 0)
        return Error::from_string_literal("Could not open the client end of an unnamed pipe");

    close_server.disarm();
    return Array<HANDLE, 2> { server, client };
}

}

static ErrorOr<void> wait_for_pipe_client(HANDLE server)
{
    OVERLAPPED overlapped {};
    overlapped.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (!overlapped.hEvent)
        return Error::from_windows_error();
    ScopeGuard close_event = [&] { CloseHandle(overlapped.hEvent); };

    if (ConnectNamedPipe(server, &overlapped))
        return {};
    auto error = GetLastError();
    if (error == ERROR_PIPE_CONNECTED)
        return {};
    if (error != ERROR_IO_PENDING)
        return Error::from_windows_error(error);
    DWORD ignored = 0;
    if (!GetOverlappedResult(server, &overlapped, &ignored, TRUE))
        return Error::from_windows_error();
    return {};
}

// Two ends of one connection, as socketpair() gives on other systems. A named pipe, rather than a loopback socket,
// keeps what one end wrote readable after that end has closed, however the other end behaves meanwhile. Both ends
// are overlapped, so that a Notifier can watch them, and neither is inherited by a spawned process unless asked to.
ErrorOr<Array<int, 2>> duplex_pipe()
{
    auto security_attributes = TRY(CurrentUserOnlySecurityAttributes::create());
    constexpr DWORD buffer_size = 1 * MiB;
    if (runs_in_app_container()) {
        auto ends = TRY(UnnamedPipe::create({ .buffer_size = buffer_size, .security_attributes = security_attributes->attributes() }));
        return Array<int, 2> { to_fd(ends[0]), to_fd(ends[1]) };
    }

    auto name = unique_pipe_name();

    HANDLE server = CreateNamedPipeA(name.characters(), PIPE_ACCESS_DUPLEX | FILE_FLAG_OVERLAPPED | FILE_FLAG_FIRST_PIPE_INSTANCE, PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS, 1, buffer_size, buffer_size, 0, security_attributes->attributes());
    if (server == INVALID_HANDLE_VALUE)
        return Error::from_windows_error();
    ArmedScopeGuard close_server = [&] { CloseHandle(server); };

    HANDLE client = CreateFileA(name.characters(), GENERIC_READ | GENERIC_WRITE, 0, security_attributes->attributes(), OPEN_EXISTING, FILE_FLAG_OVERLAPPED, nullptr);
    if (client == INVALID_HANDLE_VALUE)
        return Error::from_windows_error();
    ArmedScopeGuard close_client = [&] { CloseHandle(client); };

    TRY(wait_for_pipe_client(server));

    // The name was ours alone to know, but a stranger that raced us to it must not get a channel for it.
    DWORD client_process_id = 0;
    if (!GetNamedPipeClientProcessId(server, &client_process_id))
        return Error::from_windows_error();
    if (client_process_id != GetCurrentProcessId())
        return Error::from_string_literal("Another process connected to our pipe");

    close_server.disarm();
    close_client.disarm();
    return Array<int, 2> { to_fd(server), to_fd(client) };
}

ErrorOr<void> sleep_ms(u32 milliseconds)
{
    Sleep(milliseconds);
    return {};
}

unsigned hardware_concurrency()
{
    SYSTEM_INFO si = {};
    GetSystemInfo(&si);
    // number of logical processors in the current group (max 64)
    return si.dwNumberOfProcessors;
}

u64 physical_memory_bytes()
{
    MEMORYSTATUSEX ms = {};
    ms.dwLength = sizeof ms;
    GlobalMemoryStatusEx(&ms);
    return ms.ullTotalPhys;
}

ErrorOr<ByteString> current_executable_path()
{
    return TRY(Process::get_name()).to_byte_string();
}

ErrorOr<void> set_close_on_exec(int handle, bool enabled)
{
    if (!SetHandleInformation(to_handle(handle), HANDLE_FLAG_INHERIT, enabled ? 0 : HANDLE_FLAG_INHERIT))
        return Error::from_windows_error();
    return {};
}

ErrorOr<Array<int, 2>> pipe2(int flags, PipeReadEnd read_end)
{
    SECURITY_ATTRIBUTES sa = {};
    sa.nLength = sizeof(sa);
    sa.bInheritHandle = (flags & O_CLOEXEC) ? FALSE : TRUE;

    // Only a named pipe can have an overlapped end, which a Notifier needs to watch it. The name is unpredictable, and
    // the pipe has a single instance, so no other process can take either end of it.
    constexpr DWORD buffer_size = 64 * KiB;
    if (runs_in_app_container()) {
        auto ends = TRY(UnnamedPipe::create({
            .duplex = false,
            .server_overlapped = read_end == PipeReadEnd::ReadInternally,
            .client_overlapped = false,
            .inheritable = sa.bInheritHandle != FALSE,
            .buffer_size = buffer_size,
        }));
        return Array<int, 2> { to_fd(ends[0]), to_fd(ends[1]) };
    }

    auto name = unique_pipe_name();

    DWORD read_end_flags = PIPE_ACCESS_INBOUND | FILE_FLAG_FIRST_PIPE_INSTANCE;
    if (read_end == PipeReadEnd::ReadInternally)
        read_end_flags |= FILE_FLAG_OVERLAPPED;
    HANDLE read_handle = CreateNamedPipeA(name.characters(), read_end_flags, PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS, 1, 0, buffer_size, 0, &sa);
    if (read_handle == INVALID_HANDLE_VALUE)
        return Error::from_windows_error();

    HANDLE write_handle = CreateFileA(name.characters(), GENERIC_WRITE, 0, &sa, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (write_handle == INVALID_HANDLE_VALUE) {
        auto error = GetLastError();
        CloseHandle(read_handle);
        return Error::from_windows_error(error);
    }

    return Array<int, 2> { to_fd(read_handle), to_fd(write_handle) };
}

ErrorOr<bool> isatty(int handle)
{
    // GetFileType() cannot answer this: it reports FILE_TYPE_CHAR for every character device, including NUL.
    // Only real consoles have a console mode.
    DWORD mode = 0;
    return GetConsoleMode(to_handle(handle), &mode) != 0;
}

ErrorOr<TerminalSize> terminal_size(int fd)
{
    CONSOLE_SCREEN_BUFFER_INFO info {};
    if (!GetConsoleScreenBufferInfo(to_handle(fd), &info))
        return Error::from_windows_error();
    return TerminalSize {
        static_cast<size_t>(info.srWindow.Right - info.srWindow.Left + 1),
        static_cast<size_t>(info.srWindow.Bottom - info.srWindow.Top + 1),
    };
}

ErrorOr<void> enable_ansi_escape_sequence_processing(int fd)
{
    DWORD mode = 0;
    if (!GetConsoleMode(to_handle(fd), &mode))
        return Error::from_windows_error();
    if (!SetConsoleMode(to_handle(fd), mode | ENABLE_VIRTUAL_TERMINAL_PROCESSING))
        return Error::from_windows_error();
    return {};
}

ErrorOr<int> socket(int domain, int type, int protocol)
{
    auto socket = ::socket(domain, type, protocol);
    if (socket == INVALID_SOCKET)
        return Error::from_windows_error();
    return socket;
}

ErrorOr<AddressInfoVector> getaddrinfo(char const* nodename, char const* servname, struct addrinfo const& hints)
{
    struct addrinfo* results = nullptr;

    int rc = ::getaddrinfo(nodename, servname, &hints, &results);
    if (rc != 0)
        return Error::from_windows_error(rc);

    Vector<struct addrinfo> addresses;

    for (auto* result = results; result != nullptr; result = result->ai_next)
        TRY(addresses.try_append(*result));

    return AddressInfoVector { move(addresses), results };
}

ErrorOr<size_t> transfer_file_through_socket(int source_fd, int target_fd, size_t source_offset, size_t source_length)
{
    // FIXME: We could use TransmitFile (https://learn.microsoft.com/en-us/windows/win32/api/mswsock/nf-mswsock-transmitfile)
    //        here. But in order to transmit a subset of the file, we have to use overlapped IO.

    if (!AK::is_within_range<off_t>(source_offset))
        return Error::from_errno(EOVERFLOW);

    auto mapped_file = TRY(MappedFile::map_from_fd_range_and_close(TRY(dup(source_fd)), {}, static_cast<off_t>(source_offset), source_length));
    return send(target_fd, mapped_file->bytes(), 0);
}

}
