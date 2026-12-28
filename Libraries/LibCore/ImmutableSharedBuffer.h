/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/AtomicRefCounted.h>
#include <AK/Error.h>
#include <AK/OwnPtr.h>
#include <AK/RefPtr.h>
#include <AK/Span.h>
#include <LibCore/Export.h>
#include <LibCore/MappedFile.h>

namespace Core {

// Data that several processes read from the same memory, and that none of them can change once it is made, not even the
// one that made it. So it can go to processes that must not be able to influence each other, such as renderers.
class CORE_API ImmutableSharedBuffer {
public:
    static ErrorOr<ImmutableSharedBuffer> create_copy(ReadonlyBytes);
    // Takes ownership of the descriptor. Refuses one whose data the sender could still change, where that shows.
    static ErrorOr<ImmutableSharedBuffer> create_from_fd(int fd, size_t size);

    ImmutableSharedBuffer() = default;

    bool is_valid() const { return m_impl; }
    int fd() const { return m_impl ? m_impl->fd : -1; }
    size_t size() const { return m_impl ? m_impl->size : 0; }
    ReadonlyBytes bytes() const { return m_impl && m_impl->mapping ? m_impl->mapping->bytes() : ReadonlyBytes {}; }

    // Worth calling only on a buffer about to be read in full.
    void populate_for_reading() const;

private:
    struct CORE_API Impl final : public AtomicRefCounted<Impl> {
        Impl(int fd, size_t size, OwnPtr<MappedFile> mapping);
        ~Impl();

        int fd { -1 };
        size_t size { 0 };
        OwnPtr<MappedFile> mapping;
    };

    explicit ImmutableSharedBuffer(NonnullRefPtr<Impl> impl)
        : m_impl(move(impl))
    {
    }

    static ErrorOr<int> create_immutable_fd(ReadonlyBytes);
    static ErrorOr<void> check_fd(int fd, size_t size);

    RefPtr<Impl> m_impl;
};

}
