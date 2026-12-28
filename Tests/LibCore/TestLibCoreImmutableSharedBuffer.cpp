/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/Platform.h>
#include <LibCore/AnonymousBuffer.h>
#include <LibCore/ImmutableSharedBuffer.h>
#include <LibCore/System.h>
#include <LibTest/TestCase.h>

#ifdef AK_OS_WINDOWS
#    include <AK/Windows.h>
#else
#    include <sys/mman.h>
#    include <unistd.h>
#endif

TEST_CASE(create_copy)
{
    auto buffer = MUST(Core::ImmutableSharedBuffer::create_copy("filters"sv.bytes()));
    EXPECT(buffer.is_valid());
    EXPECT_EQ(StringView { buffer.bytes() }, "filters"sv);

    auto same_buffer = buffer;
    buffer = {};
    EXPECT(!buffer.is_valid());
    EXPECT(buffer.bytes().is_empty());
    EXPECT_EQ(StringView { same_buffer.bytes() }, "filters"sv);
    same_buffer.populate_for_reading();
}

TEST_CASE(empty_buffer)
{
    auto buffer = MUST(Core::ImmutableSharedBuffer::create_copy({}));
    EXPECT(buffer.is_valid());
    EXPECT(buffer.bytes().is_empty());
}

TEST_CASE(received_descriptor_reads_the_same_data)
{
    auto buffer = MUST(Core::ImmutableSharedBuffer::create_copy("filters"sv.bytes()));
    auto received = MUST(Core::ImmutableSharedBuffer::create_from_fd(MUST(Core::System::dup(buffer.fd())), buffer.size()));
    EXPECT_EQ(StringView { received.bytes() }, "filters"sv);
}

TEST_CASE(descriptor_cannot_be_used_to_write)
{
    auto buffer = MUST(Core::ImmutableSharedBuffer::create_copy("filters"sv.bytes()));
#ifdef AK_OS_WINDOWS
    EXPECT(!MapViewOfFile(to_handle(buffer.fd()), FILE_MAP_WRITE, 0, 0, buffer.size()));
    HANDLE writable_handle = nullptr;
    if (DuplicateHandle(GetCurrentProcess(), to_handle(buffer.fd()), GetCurrentProcess(), &writable_handle, FILE_MAP_WRITE, FALSE, 0)) {
        EXPECT(!MapViewOfFile(writable_handle, FILE_MAP_WRITE, 0, 0, buffer.size()));
        CloseHandle(writable_handle);
    }
#else
    EXPECT(mmap(nullptr, buffer.size(), PROT_READ | PROT_WRITE, MAP_SHARED, buffer.fd(), 0) == MAP_FAILED);
    EXPECT(mprotect(const_cast<u8*>(buffer.bytes().data()), buffer.size(), PROT_READ | PROT_WRITE) < 0);
    EXPECT(Core::System::write(buffer.fd(), "x"sv.bytes()).is_error());
    EXPECT(::ftruncate(buffer.fd(), 0) < 0);
#endif
    EXPECT_EQ(StringView { buffer.bytes() }, "filters"sv);
}

TEST_CASE(size_beyond_the_data_is_refused)
{
    auto buffer = MUST(Core::ImmutableSharedBuffer::create_copy("filters"sv.bytes()));
    EXPECT(Core::ImmutableSharedBuffer::create_from_fd(MUST(Core::System::dup(buffer.fd())), 1024 * 1024).is_error());
}

#ifdef AK_OS_LINUX
TEST_CASE(data_that_can_still_change_is_refused)
{
    auto writable = MUST(Core::AnonymousBuffer::create_with_size(4096));
    EXPECT(Core::ImmutableSharedBuffer::create_from_fd(MUST(Core::System::dup(writable.fd())), writable.size()).is_error());
}
#endif
