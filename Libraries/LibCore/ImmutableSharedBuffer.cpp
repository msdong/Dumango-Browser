/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/ByteString.h>
#include <AK/Random.h>
#include <AK/ScopeGuard.h>
#include <LibCore/ImmutableSharedBuffer.h>
#include <LibCore/System.h>

#if defined(AK_OS_WINDOWS)
#    include <AK/Windows.h>
#else
#    include <fcntl.h>
#    include <sys/mman.h>
#    include <sys/stat.h>
#    include <unistd.h>
#endif

namespace Core {

#if defined(F_ADD_SEALS) && defined(F_SEAL_GROW) && defined(F_SEAL_SHRINK) && defined(F_SEAL_WRITE) && defined(F_SEAL_SEAL)
#    define HAVE_FILE_SEALS
#endif

ImmutableSharedBuffer::Impl::Impl(int fd, size_t size, OwnPtr<MappedFile> mapping)
    : fd(fd)
    , size(size)
    , mapping(move(mapping))
{
}

ImmutableSharedBuffer::Impl::~Impl()
{
    (void)System::close(fd);
}

ErrorOr<ImmutableSharedBuffer> ImmutableSharedBuffer::create_copy(ReadonlyBytes bytes)
{
    return create_from_fd(TRY(create_immutable_fd(bytes)), bytes.size());
}

ErrorOr<ImmutableSharedBuffer> ImmutableSharedBuffer::create_from_fd(int fd, size_t size)
{
    ArmedScopeGuard close_fd = [fd] { (void)System::close(fd); };
    TRY(check_fd(fd, size));

    OwnPtr<MappedFile> mapping;
    if (size != 0)
        mapping = TRY(MappedFile::map_from_fd_range_and_close(TRY(System::dup(fd)), "immutable shared buffer"sv, 0, size));

    auto impl = TRY(adopt_nonnull_ref_or_enomem(new (nothrow) Impl(fd, size, move(mapping))));
    close_fd.disarm();
    return ImmutableSharedBuffer { move(impl) };
}

#if defined(AK_OS_WINDOWS)

ErrorOr<int> ImmutableSharedBuffer::create_immutable_fd(ReadonlyBytes bytes)
{
    // Nobody has any right to an object with an empty list of rights, beyond what the handles that exist already allow.
    // Without it, a process could duplicate its handle that allows reading into one that allows writing.
    ACL no_rights {};
    SECURITY_DESCRIPTOR security_descriptor {};
    if (!InitializeAcl(&no_rights, sizeof(no_rights), ACL_REVISION)
        || !InitializeSecurityDescriptor(&security_descriptor, SECURITY_DESCRIPTOR_REVISION)
        || !SetSecurityDescriptorDacl(&security_descriptor, TRUE, &no_rights, FALSE))
        return Error::from_windows_error();
    SECURITY_ATTRIBUTES security_attributes { sizeof(security_attributes), &security_descriptor, FALSE };

    // NB: A mapping cannot be empty.
    auto size = max(bytes.size(), 1uz);
    auto* writable_handle = CreateFileMappingW(INVALID_HANDLE_VALUE, &security_attributes, PAGE_READWRITE, static_cast<DWORD>(static_cast<u64>(size) >> 32), static_cast<DWORD>(size & 0xFFFFFFFF), nullptr);
    if (!writable_handle)
        return Error::from_windows_error();
    ScopeGuard close_writable_handle = [&] { CloseHandle(writable_handle); };

    auto* view = MapViewOfFile(writable_handle, FILE_MAP_WRITE, 0, 0, size);
    if (!view)
        return Error::from_windows_error();
    bytes.copy_to({ static_cast<u8*>(view), bytes.size() });
    UnmapViewOfFile(view);

    // The only handle that is left allows nothing but reading, and so does each one another process gets from it.
    HANDLE read_only_handle = nullptr;
    if (!DuplicateHandle(GetCurrentProcess(), writable_handle, GetCurrentProcess(), &read_only_handle, FILE_MAP_READ, FALSE, 0))
        return Error::from_windows_error();
    return to_fd(read_only_handle);
}

ErrorOr<void> ImmutableSharedBuffer::check_fd(int, size_t)
{
    // NB: Mapping a view fails if the section is smaller than it.
    return {};
}

#elif defined(HAVE_FILE_SEALS)

ErrorOr<int> ImmutableSharedBuffer::create_immutable_fd(ReadonlyBytes bytes)
{
    // Written through the descriptor: the write seal fails with EBUSY while any process maps the memory writable, which
    // a helper forked by the main thread would do until it execs.
    auto fd = TRY(System::anon_create(bytes.size(), O_CLOEXEC, System::AllowSealing::Yes));
    ArmedScopeGuard close_fd = [fd] { (void)System::close(fd); };
    while (!bytes.is_empty())
        bytes = bytes.slice(TRY(System::write(fd, bytes)));
    TRY(System::fcntl(fd, F_ADD_SEALS, F_SEAL_GROW | F_SEAL_SHRINK | F_SEAL_WRITE | F_SEAL_SEAL));
    close_fd.disarm();
    return fd;
}

ErrorOr<void> ImmutableSharedBuffer::check_fd(int fd, size_t size)
{
    constexpr auto required_seals = F_SEAL_SHRINK | F_SEAL_WRITE;
    auto seals = TRY(System::fcntl(fd, F_GET_SEALS, static_cast<uintptr_t>(0)));
    if ((seals & required_seals) != required_seals)
        return Error::from_string_literal("The data of an immutable shared buffer can still change");
    auto status = TRY(System::fstat(fd));
    if (status.st_size < 0 || static_cast<u64>(status.st_size) < size)
        return Error::from_string_literal("An immutable shared buffer is smaller than its claimed size");
    return {};
}

#else

ErrorOr<int> ImmutableSharedBuffer::create_immutable_fd(ReadonlyBytes bytes)
{
    // Without file seals, hand out a descriptor that was opened read-only, so that no process can map the data writable
    // and change it for every other process that uses it. Fill the object through a descriptor that nobody else sees.
    auto name = ByteString::formatted("/shm-{:016x}-ro", get_random<u64>());
    auto writable_fd = shm_open(name.characters(), O_RDWR | O_CREAT | O_EXCL, 0600);
    if (writable_fd < 0)
        return Error::from_syscall("shm_open"sv, errno);
    ScopeGuard unlink_and_close_writable_fd = [&] {
        shm_unlink(name.characters());
        close(writable_fd);
    };
    if (::ftruncate(writable_fd, static_cast<off_t>(max(bytes.size(), 1uz))) < 0)
        return Error::from_syscall("ftruncate"sv, errno);
    if (!bytes.is_empty()) {
        auto* mapping = ::mmap(nullptr, bytes.size(), PROT_READ | PROT_WRITE, MAP_SHARED, writable_fd, 0);
        if (mapping == MAP_FAILED)
            return Error::from_syscall("mmap"sv, errno);
        bytes.copy_to({ static_cast<u8*>(mapping), bytes.size() });
        ::munmap(mapping, bytes.size());
    }
    auto read_only_fd = shm_open(name.characters(), O_RDONLY, 0);
    if (read_only_fd < 0)
        return Error::from_syscall("shm_open"sv, errno);
    if (::fcntl(read_only_fd, F_SETFD, FD_CLOEXEC) < 0) {
        auto saved_errno = errno;
        close(read_only_fd);
        return Error::from_syscall("fcntl"sv, saved_errno);
    }
    return read_only_fd;
}

ErrorOr<void> ImmutableSharedBuffer::check_fd(int fd, size_t size)
{
    auto status = TRY(System::fstat(fd));
    if (status.st_size < 0 || static_cast<u64>(status.st_size) < size)
        return Error::from_string_literal("An immutable shared buffer is smaller than its claimed size");
    return {};
}

#endif

void ImmutableSharedBuffer::populate_for_reading() const
{
    auto bytes = this->bytes();
    if (bytes.is_empty())
        return;
    auto* data = const_cast<u8*>(bytes.data());
#if defined(AK_OS_WINDOWS)
    WIN32_MEMORY_RANGE_ENTRY range { data, bytes.size() };
    (void)PrefetchVirtualMemory(GetCurrentProcess(), 1, &range, 0);
#elif defined(AK_OS_LINUX) && defined(MADV_POPULATE_READ)
    // Kernels before 5.14 refuse this advice.
    (void)madvise(data, bytes.size(), MADV_POPULATE_READ);
#else
    (void)madvise(data, bytes.size(), MADV_WILLNEED);
#endif
}

}
