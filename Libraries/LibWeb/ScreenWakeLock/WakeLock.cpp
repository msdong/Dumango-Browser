/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <LibGC/Heap.h>
#include <LibGC/RootVector.h>
#include <LibWeb/Bindings/Wrappable.h>
#include <LibWeb/Bindings/WrapperWorld.h>
#include <LibWeb/DOM/Document.h>
#include <LibWeb/DOM/DocumentObserver.h>
#include <LibWeb/DOM/Event.h>
#include <LibWeb/HTML/EventNames.h>
#include <LibWeb/HTML/EventLoop/EventLoop.h>
#include <LibWeb/HTML/Scripting/Environments.h>
#include <LibWeb/HTML/Scripting/TemporaryExecutionContext.h>
#include <LibWeb/HTML/Window.h>
#include <LibWeb/ScreenWakeLock/WakeLock.h>
#include <LibWeb/ScreenWakeLock/WakeLockSentinel.h>
#include <LibWeb/WebIDL/DOMException.h>
#include <LibWeb/WebIDL/Promise.h>

namespace Web::ScreenWakeLock {

GC_DEFINE_ALLOCATOR(WakeLock);

GC::Ref<WakeLock> WakeLock::create(HTML::Window& window)
{
    auto wake_lock = GC::Heap::the().allocate<WakeLock>(window);

    // https://w3c.github.io/screen-wake-lock/#handling-document-loss-of-full-activity
    // https://w3c.github.io/screen-wake-lock/#handling-document-loss-of-visibility
    auto& document = window.associated_document();
    wake_lock->m_document_observer = DOM::DocumentObserver::create(document);
    wake_lock->m_document_observer->set_document_became_inactive(GC::create_function(GC::Heap::the(), GC::captures(*wake_lock), [](WakeLock& self) {
        self.release_all_locks();
    }));
    wake_lock->m_document_observer->set_document_visibility_state_observer(GC::create_function(GC::Heap::the(), GC::captures(*wake_lock), [](WakeLock& self, HTML::VisibilityState visibility_state) {
        if (visibility_state == HTML::VisibilityState::Hidden)
            self.release_all_locks();
    }));

    return wake_lock;
}

WakeLock::WakeLock(HTML::Window& window)
    : m_window(window)
{
}

WakeLock::~WakeLock() = default;

void WakeLock::visit_edges(GC::Cell::Visitor& visitor)
{
    Base::visit_edges(visitor);
    visitor.visit(m_window);
    visitor.visit(m_document_observer);
    visitor.visit(m_active_screen_locks);
    if (m_platform_lock.has_value())
        m_platform_lock->visit_edges(visitor);
}

GC::Ptr<Bindings::Wrappable> WakeLock::relevant_global_impl() const
{
    return m_window;
}

// https://w3c.github.io/screen-wake-lock/#the-request-method
GC::Ref<WebIDL::Promise> WakeLock::request(WakeLockType type)
{
    auto promise = WebIDL::create_promise_for(*m_window);

    // 1. Let document be this's relevant global object's associated Document.
    auto& document = m_window->associated_document();

    // 2. If document is not allowed to use the policy-controlled feature named "screen-wake-lock", return a promise
    //    rejected with a "NotAllowedError" DOMException.
    if (!document.is_allowed_to_use_feature(DOM::PolicyControlledFeature::ScreenWakeLock)) {
        WebIDL::reject_promise(promise, WebIDL::NotAllowedError::create("Screen Wake Lock is not allowed by the permissions policy"_utf16));
        return promise;
    }

    // 3. If the user agent denies the wake lock of this type for document, return a promise rejected with a
    //    "NotAllowedError" DOMException.
    // NB: The browser does not deny screen wake locks.

    // 4. If document is not fully active, return a promise rejected with with a "NotAllowedError" DOMException.
    if (!document.is_fully_active()) {
        WebIDL::reject_promise(promise, WebIDL::NotAllowedError::create("Document is not fully active"_utf16));
        return promise;
    }

    // 5. If the steps to determine the visibility state return hidden, return a promise rejected with
    //    "NotAllowedError" DOMException.
    if (document.hidden()) {
        WebIDL::reject_promise(promise, WebIDL::NotAllowedError::create("Document is hidden"_utf16));
        return promise;
    }

    // 6. Let promise be a new promise.
    // 7. Run the following steps in parallel:
    //    1. Let state be the result of requesting permission to use "screen-wake-lock".
    //    2. If state is "denied", then queue a global task on the screen wake lock task source given document's
    //       relevant global object to reject promise with a "NotAllowedError" DOMException, and abort these steps.
    // NB: The permission is always granted, like in other browsers: the lock is released as soon as the page is hidden.
    //    3. Queue a global task on the screen wake lock task source given document's relevant global object to run
    //       these steps:
    // NB: Queued on the DOM manipulation task source, as the event loop has no dedicated screen wake lock task source.
    HTML::queue_global_task(HTML::Task::Source::DOMManipulation, HTML::relevant_global_object(*m_window),
        GC::create_function(GC::Heap::the(), GC::captures(*this, promise, type), [](auto& self, auto& captured_promise, auto& type) {
            GC::Ref<WebIDL::Promise> promise = captured_promise;
            auto& realm = HTML::relevant_realm(*promise->promise());
            HTML::TemporaryExecutionContext context(realm);
            auto& document = self.m_window->associated_document();

            // 1. If the steps to determine the visibility state return hidden, then:
            if (document.hidden() || !document.is_fully_active()) {
                // 1. Reject promise with a "NotAllowedError" DOMException.
                // 2. Abort these steps.
                WebIDL::reject_promise(promise, WebIDL::NotAllowedError::create("Document is hidden"_utf16));
                return;
            }

            // 2. If document.[[ActiveLocks]]["screen"] is empty, then invoke the following steps in parallel:
            //    1. Invoke acquire a wake lock with "screen".
            if (self.m_active_screen_locks.is_empty() && !self.m_platform_lock.has_value())
                self.m_platform_lock.emplace(document.page());

            // 3. Let lock be a new WakeLockSentinel object with its type attribute set to type.
            auto lock = WakeLockSentinel::create(*self.m_window, self, type);

            // 4. Append lock to document.[[ActiveLocks]]["screen"].
            self.m_active_screen_locks.append(lock);

            // 5. Resolve promise with lock.
            WebIDL::resolve_promise(promise, Bindings::wrap(Bindings::host_defined_wrapper_world(realm), realm, lock));
        }));

    // 8. Return promise.
    return promise;
}

// https://w3c.github.io/screen-wake-lock/#dfn-release-a-wake-lock
void WakeLock::release_a_wake_lock(WakeLockSentinel& lock)
{
    // 1. If document.[[ActiveLocks]][type] does not contain lock, abort these steps.
    auto index = m_active_screen_locks.find_first_index_if([&](auto const& active_lock) { return active_lock.ptr() == &lock; });
    if (!index.has_value())
        return;

    // 2. Remove lock from document.[[ActiveLocks]][type].
    m_active_screen_locks.remove(*index);

    // 3. If document.[[ActiveLocks]][type] is empty, then run the following steps in parallel:
    //    1. Ask the underlying operating system to release the wake lock of type type and let success be true if the
    //       operation succeeded, or else false.
    if (m_active_screen_locks.is_empty())
        m_platform_lock.clear();

    // 4. Set lock's [[Released]] to true.
    lock.set_released({});

    // 5. Fire an event named "release" at lock.
    lock.dispatch_event(DOM::Event::create(HTML::relevant_global_object(*m_window), HTML::EventNames::release));
}

// https://w3c.github.io/screen-wake-lock/#handling-document-loss-of-full-activity
// https://w3c.github.io/screen-wake-lock/#handling-document-loss-of-visibility
void WakeLock::release_all_locks()
{
    // For each lock in document.[[ActiveLocks]]["screen"]: Run release a wake lock with document, lock, and "screen".
    // NB: The event of one lock runs script of the page, which may release and drop the locks that are still to come.
    GC::RootVector<GC::Ref<WakeLockSentinel>> locks;
    for (auto lock : m_active_screen_locks)
        locks.append(lock);
    for (auto& lock : locks)
        release_a_wake_lock(*lock);
    m_platform_lock.clear();
}

}
