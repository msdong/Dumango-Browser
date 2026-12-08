/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <LibGC/Heap.h>
#include <LibWeb/HTML/EventNames.h>
#include <LibWeb/HTML/Window.h>
#include <LibWeb/ScreenWakeLock/WakeLockSentinel.h>
#include <LibWeb/WebIDL/Promise.h>

namespace Web::ScreenWakeLock {

GC_DEFINE_ALLOCATOR(WakeLockSentinel);

GC::Ref<WakeLockSentinel> WakeLockSentinel::create(HTML::Window& window, WakeLock& wake_lock, WakeLockType type)
{
    return GC::Heap::the().allocate<WakeLockSentinel>(window, wake_lock, type);
}

WakeLockSentinel::WakeLockSentinel(HTML::Window& window, WakeLock& wake_lock, WakeLockType type)
    : m_window(window)
    , m_wake_lock(wake_lock)
    , m_type(type)
{
}

WakeLockSentinel::~WakeLockSentinel() = default;

void WakeLockSentinel::visit_edges(GC::Cell::Visitor& visitor)
{
    Base::visit_edges(visitor);
    visitor.visit(m_window);
    visitor.visit(m_wake_lock);
}

GC::Ptr<Bindings::Wrappable> WakeLockSentinel::relevant_global_impl() const
{
    return m_window;
}

// https://w3c.github.io/screen-wake-lock/#the-release-method
GC::Ref<WebIDL::Promise> WakeLockSentinel::release()
{
    // 1. If this's [[Released]] is false, then run release a wake lock with lock set to this and type set to the
    //    value of this's type attribute.
    if (!m_released)
        m_wake_lock->release_a_wake_lock(*this);

    // 2. Return a promise resolved with undefined.
    return WebIDL::create_resolved_promise_for(*m_window, JS::js_undefined());
}

WebIDL::CallbackType* WakeLockSentinel::onrelease()
{
    return event_handler_attribute(HTML::EventNames::release);
}

void WakeLockSentinel::set_onrelease(WebIDL::CallbackType* handler)
{
    set_event_handler_attribute(HTML::EventNames::release, handler);
}

}
