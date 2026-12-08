/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <LibWeb/Bindings/WakeLockSentinel.h>
#include <LibWeb/DOM/EventTarget.h>
#include <LibWeb/Forward.h>
#include <LibWeb/ScreenWakeLock/WakeLock.h>

namespace Web::ScreenWakeLock {

// https://w3c.github.io/screen-wake-lock/#the-wakelocksentinel-interface
class WakeLockSentinel final : public DOM::EventTarget {
    WEB_WRAPPABLE(WakeLockSentinel, DOM::EventTarget);
    GC_DECLARE_ALLOCATOR(WakeLockSentinel);

public:
    [[nodiscard]] static GC::Ref<WakeLockSentinel> create(HTML::Window&, WakeLock&, WakeLockType);
    virtual ~WakeLockSentinel() override;

    bool released() const { return m_released; }
    WakeLockType type() const { return m_type; }
    GC::Ref<WebIDL::Promise> release();

    WebIDL::CallbackType* onrelease();
    void set_onrelease(WebIDL::CallbackType*);

    void set_released(Badge<WakeLock>) { m_released = true; }

private:
    WakeLockSentinel(HTML::Window&, WakeLock&, WakeLockType);

    virtual void visit_edges(GC::Cell::Visitor&) override;
    virtual GC::Ptr<Bindings::Wrappable> relevant_global_impl() const override;

    GC::Ref<HTML::Window> m_window;
    GC::Ref<WakeLock> m_wake_lock;
    bool m_released { false };
    WakeLockType m_type { WakeLockType::Screen };
};

}
