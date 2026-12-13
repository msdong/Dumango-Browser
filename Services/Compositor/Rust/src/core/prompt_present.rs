/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

use super::CompositorCore;
use libcompositing_rust::display_list::commands::CompositorContextId;
use libcompositing_rust::time::{Duration, MonotonicTime};

impl CompositorCore {
    // INTEROP: Like Chromium, which draws a frame as soon as the page committed it rather than at the next display
    //          tick, a frame that comes after a quiet while, as for a key press, is presented at once. Waiting for the
    //          next tick would show it up to one tick later, and typing would lag behind the keyboard. While frames
    //          come at about every tick, as for an animation, they keep to the ticks, so that each one shows for as
    //          long as the others.
    pub(super) fn try_present_page_frame_at_once(&self, context_id: CompositorContextId, now: MonotonicTime) -> bool {
        let Some(presenting) = self.presenting_of(context_id) else {
            return false;
        };
        {
            let presenting = presenting.borrow();
            if !presenting.presents_to_client || presenting.window_resize_in_progress() {
                return false;
            }
            if !presenting.was_quiet_before(now, quiet_while(presenting.display_refresh_rate)) {
                return false;
            }
        }
        if !self.context_is_effectively_visible_inner(context_id) {
            return false;
        }
        let pending_frame = presenting.borrow_mut().take_pending_present_frame_if_unblocked();
        let Some(pending_frame) = pending_frame else {
            return false;
        };
        self.present_frame(context_id, pending_frame, now);
        // The display tick does more than present frames, such as running the context's animations.
        self.request_vsync_for(context_id);
        true
    }
}

// Frames that come more than one and a half ticks apart do not keep to the ticks anyway.
fn quiet_while(display_refresh_rate: f64) -> Duration {
    let refresh_rate = if display_refresh_rate.is_finite() && display_refresh_rate > 0.0 {
        display_refresh_rate
    } else {
        60.0
    };
    Duration::from_seconds_f64(1.5 / refresh_rate)
}
