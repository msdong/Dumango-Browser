/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/Optional.h>
#include <AK/Vector.h>
#include <LibWeb/Bindings/WakeLock.h>
#include <LibWeb/Bindings/Wrappable.h>
#include <LibWeb/Forward.h>
#include <LibWeb/Page/ScreenWakeLockHandle.h>

namespace Web::ScreenWakeLock {

using WakeLockType = Bindings::WakeLockType;

// https://w3c.github.io/screen-wake-lock/#the-wakelock-interface
class WakeLock final : public Bindings::GCAllocatedWrappable {
    WEB_WRAPPABLE(WakeLock, Bindings::GCAllocatedWrappable);
    GC_DECLARE_ALLOCATOR(WakeLock);

public:
    [[nodiscard]] static GC::Ref<WakeLock> create(HTML::Window&);
    virtual ~WakeLock() override;

    GC::Ref<WebIDL::Promise> request(WakeLockType);

    // https://w3c.github.io/screen-wake-lock/#dfn-release-a-wake-lock
    void release_a_wake_lock(WakeLockSentinel&);

private:
    explicit WakeLock(HTML::Window&);

    virtual void visit_edges(GC::Cell::Visitor&) override;
    virtual GC::Ptr<Bindings::Wrappable> relevant_global_impl() const override;

    void release_all_locks();

    GC::Ref<HTML::Window> m_window;
    GC::Ptr<DOM::DocumentObserver> m_document_observer;

    // The document's [[ActiveLocks]]["screen"].
    Vector<GC::Ref<WakeLockSentinel>> m_active_screen_locks;

    // Held while the active screen locks are not empty: the platform's screen wake lock.
    Optional<ScreenWakeLockHandle> m_platform_lock;
};

}
