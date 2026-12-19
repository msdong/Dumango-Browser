/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/NeverDestroyed.h>
#include <LibCore/Timer.h>
#include <LibWebView/Application.h>
#include <LibWebView/BrowsingSession.h>
#include <LibWebView/HelperProcess.h>
#include <LibWebView/SpareVideoDecoderServer.h>
#include <LibWebView/VideoDecoderServerControlClient.h>

namespace WebView {

// The page that took a server starts its video now, so the next server starts a moment later, not alongside it.
static constexpr auto delay_before_starting_a_spare = AK::Duration::from_seconds(2);
// A spare that nobody took for this long goes, as video is likely over for a while.
static constexpr auto time_a_spare_is_kept = AK::Duration::from_seconds(5 * 60);

namespace {

struct Spare {
    RefPtr<VideoDecoderServerControlClient> server;
    Optional<Gfx::GpuDeviceIdentity> gpu_device_identity;
    ByteString platform_features;
    RefPtr<Core::Timer> start_timer;
    RefPtr<Core::Timer> retire_timer;
};

}

static Spare& spare()
{
    static NeverDestroyed<Spare> s_spare;
    return *s_spare;
}

static ByteString current_platform_features()
{
    return Application::the().platform_features_for(PlatformFeatures::FeatureProcess::VideoDecoderServer).to_byte_string();
}

static void retire_spare()
{
    auto& state = spare();
    if (state.server)
        state.server->shutdown();
    state.server = nullptr;
    state.retire_timer = nullptr;
}

static void start_spare_soon(Optional<Gfx::GpuDeviceIdentity> gpu_device_identity)
{
    auto& state = spare();
    if (state.start_timer && state.start_timer->is_active())
        return;
    state.start_timer = Core::Timer::create_single_shot(delay_before_starting_a_spare, [gpu_device_identity = move(gpu_device_identity)] {
        auto& state = spare();
        if (state.server && state.server->is_open())
            return;
        // NB: The spare belongs to no page until one takes it up; it is listed with the browser until then.
        auto server = launch_video_decoder_server_process(0, IsPrivate::No, gpu_device_identity);
        if (server.is_error()) {
            dbgln("Unable to start a spare VideoDecoderServer: {}", server.error());
            return;
        }
        state.server = server.release_value();
        state.gpu_device_identity = gpu_device_identity;
        state.platform_features = current_platform_features();
        state.retire_timer = Core::Timer::create_single_shot(time_a_spare_is_kept, [] { retire_spare(); });
        state.retire_timer->start();
    });
    state.start_timer->start();
}

RefPtr<VideoDecoderServerControlClient> take_spare_video_decoder_server(u64 owner_child_id, IsPrivate is_private, Optional<Gfx::GpuDeviceIdentity> const& gpu_device_identity)
{
    // NB: A private window's processes start for it alone.
    if (is_private == IsPrivate::Yes)
        return nullptr;

    auto& state = spare();
    RefPtr<VideoDecoderServerControlClient> taken;
    // NB: A spare that was started for another GPU, or with what the platform could do then, would decode wrongly.
    if (state.server && state.server->is_open() && state.gpu_device_identity == gpu_device_identity && state.platform_features == current_platform_features()) {
        taken = move(state.server);
        if (auto process = Application::process_manager().find_child(taken->child_id()); process.has_value())
            process->set_owner_child_id(owner_child_id);
    } else if (state.server) {
        retire_spare();
    }
    state.server = nullptr;
    state.retire_timer = nullptr;

    start_spare_soon(gpu_device_identity);
    return taken;
}

}
