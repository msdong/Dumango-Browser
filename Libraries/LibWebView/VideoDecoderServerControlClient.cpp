/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <LibCore/Timer.h>
#include <LibWebView/Application.h>
#include <LibWebView/HelperProcess.h>
#include <LibWebView/VideoDecoderServerControlClient.h>

namespace WebView {

VideoDecoderServerControlClient::VideoDecoderServerControlClient(NonnullOwnPtr<IPC::Transport> transport)
    : IPC::ConnectionToServer<VideoDecoderServerControlClientEndpoint, VideoDecoderServerControlEndpoint>(*this, move(transport))
{
}

VideoDecoderServerControlClient::~VideoDecoderServerControlClient() = default;

void VideoDecoderServerControlClient::die()
{
    // The holder launches a new VideoDecoderServer when its MediaServer next asks for one; the MediaServer hears about
    // the loss from its own connection. Whoever waits for this one to start finds it gone.
    run_start_callbacks();
}

void VideoDecoderServerControlClient::did_start()
{
    m_has_started = true;
    m_start_timeout = nullptr;
    run_start_callbacks();
}

void VideoDecoderServerControlClient::when_started(Function<void()> callback)
{
    if (m_has_started || !is_open()) {
        callback();
        return;
    }
    m_start_callbacks.append(move(callback));
    // NB: A server that neither starts nor exits is ended, as a helper that does not answer a request would be.
    if (!m_start_timeout) {
        m_start_timeout = Core::Timer::create_single_shot(helper_startup_timeout, [weak_this = make_weak_ptr<VideoDecoderServerControlClient>()] {
            if (auto self = weak_this.strong_ref(); self && !self->m_has_started && self->is_open())
                end_unresponsive_helper(*self);
        });
        m_start_timeout->start();
    }
}

void VideoDecoderServerControlClient::run_start_callbacks()
{
    auto callbacks = move(m_start_callbacks);
    for (auto& callback : callbacks)
        callback();
}

}
