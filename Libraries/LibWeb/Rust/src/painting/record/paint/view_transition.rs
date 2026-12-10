/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

//! The pseudo-elements of an active view transition, painted above the document as the transition shows them in a
//! frame: each `::view-transition-old()` and `::view-transition-new()` image where its group is, with its opacity.
//!
//! https://drafts.csswg.org/css-view-transitions-1/#view-transition-pseudos

use crate::painting::display_list::commands::ContextRef;
use crate::painting::display_list::recorder::IsolatedGroupEffects;
use crate::painting::force_dark::ForceDarkRole;
use crate::painting::record::PaintRecorder;
use crate::painting::record::trace::Observer;
use libgfx_rust::{CompositingAndBlendingOperator, MaskKind, ScalingMode};

pub(crate) fn record_view_transition_layers<O: Observer>(recorder: &mut PaintRecorder<'_, O>) {
    let inputs = recorder.inputs;
    // The ::view-transition pseudo-element is fixed to the snapshot containing block, the viewport.
    recorder.recorder.set_accumulated_visual_context(ContextRef::default());
    for layer in inputs.view_transition_layers.iter() {
        if layer.opacity <= 0.0 {
            continue;
        }
        let dest_rect = recorder.converter.rounded_device_rect(layer.rect).to_float();
        if dest_rect.is_empty() {
            continue;
        }
        // An image shown at its captured size is copied as it is, without resampling blurring its edges.
        let scaling_mode = if dest_rect.width == layer.image.width() as f32 && dest_rect.height == layer.image.height() as f32 {
            ScalingMode::None
        } else {
            ScalingMode::Bilinear
        };
        let frame_id = recorder.resources.note_image_frame(&layer.image);
        let draw = |recorder: &mut PaintRecorder<'_, O>| {
            recorder.recorder.draw_scaled_decoded_image_frame(
                dest_rect,
                None,
                frame_id,
                scaling_mode,
                CompositingAndBlendingOperator::Normal,
                None,
                ForceDarkRole::None,
            );
        };
        if layer.opacity >= 1.0 {
            draw(recorder);
            continue;
        }
        let group = recorder.recorder.begin_isolated_group();
        draw(recorder);
        recorder.recorder.finish_group_with_effects(
            group,
            IsolatedGroupEffects {
                clip_rect: dest_rect,
                opacity: layer.opacity,
                filter: None,
                compositing_and_blending_operator: CompositingAndBlendingOperator::Normal,
                mask_kind: MaskKind::Alpha,
            },
        );
    }
}
