/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

use crate::layout::node_data::NodeSlotId;
use crate::painting::display_list::commands::SpatialNodeIndex;
use crate::painting::record::hit_test_items::HitTestFacts;
use crate::painting::record::paint::inline_box::{InlineStrip, InlineStripKind};
use crate::painting::record::paint::text::SelectionStyleAnswer;
use crate::painting::record::row_memo::RowMemo;
use crate::painting::record::{BasePaintFacts, PatternTileKey};
use std::collections::HashMap;
use std::sync::Arc;

/// Reusable workspace borrowed exclusively by one recording at a time. Its values are
/// temporary derived facts, never persistent paint-cache entries or recording output.
#[derive(Default)]
pub(crate) struct RecordingScratch {
    base_paint_facts: RowMemo<BasePaintFacts>,
    hit_test_facts: RowMemo<HitTestFacts>,
    /// The records of each pattern tile, and whether they draw a placeholder for an SVG image.
    pub(super) pattern_tile_records: HashMap<PatternTileKey, (Arc<Vec<u8>>, bool)>,
    pub(super) selection_style_cache: HashMap<u32, Arc<SelectionStyleAnswer>>,
    pub(super) search_text_style_cache: HashMap<u32, Arc<SelectionStyleAnswer>>,
    pub(super) search_text_current_style_cache: HashMap<u32, Arc<SelectionStyleAnswer>>,
    pub(super) spelling_error_style_cache: HashMap<u32, Arc<SelectionStyleAnswer>>,
    pub(super) custom_highlight_style_cache:
        HashMap<(u32, crate::css::style::index::StyleAtomID), Option<Arc<SelectionStyleAnswer>>>,
    pub(super) wheel_hit_test_target_cache: HashMap<NodeSlotId, SpatialNodeIndex>,
    /// The strip each inline box sliced across lines draws its background images or its box shadow over, measured
    /// once for all of its pieces.
    pub(crate) inline_strips: HashMap<(NodeSlotId, InlineStripKind), Option<Arc<InlineStrip>>>,
}

macro_rules! memo_table {
    ($get:ident, $set:ident, $table:ident, $type:ty) => {
        pub(crate) fn $get(&self, paintable: NodeSlotId) -> Option<$type> {
            self.$table.get(paintable)
        }

        pub(crate) fn $set(&mut self, paintable: NodeSlotId, value: $type) {
            self.$table.set(paintable, value)
        }
    };
}

impl RecordingScratch {
    pub(crate) fn begin_recording(&mut self) {
        self.base_paint_facts.clear();
        self.hit_test_facts.clear();
        self.clear_temporary_caches();
    }

    // Retain the allocations, but release temporary records and styles before publication.
    pub(super) fn clear_temporary_caches(&mut self) {
        self.pattern_tile_records.clear();
        self.selection_style_cache.clear();
        self.search_text_style_cache.clear();
        self.search_text_current_style_cache.clear();
        self.spelling_error_style_cache.clear();
        self.custom_highlight_style_cache.clear();
        self.wheel_hit_test_target_cache.clear();
        self.inline_strips.clear();
    }

    memo_table!(base_paint_facts, set_base_paint_facts, base_paint_facts, BasePaintFacts);
    memo_table!(hit_test_facts, set_hit_test_facts, hit_test_facts, HitTestFacts);
}
