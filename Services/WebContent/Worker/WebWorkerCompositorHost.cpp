/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <LibCore/Timer.h>
#include <LibGC/Function.h>
#include <LibWeb/Compositor/CompositorHost.h>
#include <LibWeb/HTML/EventLoop/EventLoop.h>
#include <LibWeb/Platform/EventLoopPlugin.h>
#include <WebContent/Worker/ConnectionFromClient.h>
#include <WebContent/Worker/WebWorkerCompositorHost.h>

namespace WebWorker {

class WebWorkerCompositorHost final : public Web::Compositor::CompositorHost {
public:
    explicit WebWorkerCompositorHost(ConnectionFromClient& client)
        : m_client(client)
    {
    }

private:
    virtual Web::Compositor::CompositorConnection* compositor_connection() const override
    {
        return m_client.compositor_process_connection();
    }

    ConnectionFromClient& m_client;
};

// How long a worker waits for the Browser's first Compositor, as long as a page's canvas waits for its own.
static constexpr auto max_wait_for_compositor_launch = AK::Duration::from_seconds(10);

// A worker that draws (OffscreenCanvas, WebGL) before the Browser launched its first Compositor would get no backing
// store: convertToBlob() would fail and getContext("webgl") would return null for good. So, like a page's canvas, it
// waits for the Compositor with its event loop paused, as a sync XHR send() does. The Browser tells every worker when
// the Compositor is up, which lets it ask again.
bool ConnectionFromClient::wait_for_compositor_launch()
{
    auto deadline = MonotonicTime::now() + max_wait_for_compositor_launch;
    // NB: The timer only wakes the event loop, so that the deadline is checked even if nothing else arrives.
    auto wake_up = Core::Timer::create_single_shot(max_wait_for_compositor_launch, [] { });
    wake_up->start();
    {
        auto pause_handle = Web::HTML::current_event_loop().pause(Web::HTML::EventLoop::UpdateTheRendering::No);
        Web::Platform::EventLoopPlugin::the().spin_until(GC::create_function(GC::Heap::the(), GC::captures(make_weak_ptr<ConnectionFromClient>(), deadline), [](WeakPtr<ConnectionFromClient>& connection, MonotonicTime deadline) {
            return !connection || !connection->m_did_ask_for_compositor_connection || connection->m_lost_browser_connection || !connection->is_open() || MonotonicTime::now() >= deadline;
        }));
    }
    wake_up->stop();
    if (m_did_ask_for_compositor_connection)
        return false;
    m_did_ask_for_compositor_connection = true;
    return true;
}

NonnullOwnPtr<Web::Compositor::CompositorHost> create_web_worker_compositor_host(ConnectionFromClient& client)
{
    return make<WebWorkerCompositorHost>(client);
}

}
