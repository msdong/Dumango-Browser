/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

//! Partial relayout of an in-flow box that establishes an independent formatting context, laid out in a block flow
//! whose layout reads nothing of the box but its outer size, as layout engines confine a change to a relayout
//! boundary. The box is laid out again for the request its parent last made of it, and its layout is kept where its
//! size and box sides come out as committed: the flow around it then stands as it was. Otherwise the round lays out the
//! whole document instead.
//!
//! NB: The parent reads the box's intrinsic sizes and baselines only where some ancestor sizes it to its contents or
//!     aligns it by its baselines, which the walk over the ancestors rules out, and the box's placement depends on its
//!     size alone where no float is in reach of it, which the stored layout of its parent's contents tells.

use super::*;


/// How many children a block container has at least before a change inside one of them is confined to it: walking a
/// few siblings again costs less than a relayout of the child that may not stand.
const MIN_SIBLINGS_FOR_CONFINED_RELAYOUT: usize = 16;

impl LayoutNodeArena {
    fn has_at_least_children(&self, parent_data: &NodeData, count: usize) -> bool {
        let mut child = parent_data.first_child.get();
        for _ in 0..count {
            if child.is_invalid() {
                return false;
            }
            child = self.data(child).next_sibling.get();
        }
        true
    }

    /// Whether `node` qualifies by its own facts and its parent's as a boundary whose relayout may be confined to it.
    /// The planned relayout checks its ancestors and its committed layout before it confines anything.
    pub(crate) fn node_is_in_flow_independent_boundary(
        &self,
        data: &NodeData,
        style: Option<ComputedValuesView<'_>>,
    ) -> bool {
        let Some(style) = style else {
            return false;
        };
        let unqualified_flags = [
            NodeFlag::Anonymous,
            NodeFlag::IsBody,
            NodeFlag::IsDocumentElement,
            NodeFlag::IsFlexItem,
            NodeFlag::IsGridItem,
            NodeFlag::IsReplacedElement,
            NodeFlag::UsesButtonLayout,
            NodeFlag::IsPseudoElementPrincipalBox,
        ];
        if unqualified_flags.iter().any(|&flag| node_facts::has_flag(data, flag))
            || !node_facts::has_flag(data, NodeFlag::HasCommittedFragmentLink)
        {
            return false;
        }
        let parent = data.parent.get();
        if parent.is_invalid() {
            return false;
        }
        let parent_data = self.data(parent);
        if !node_facts::kind_is_block_container(parent_data.kind.get())
            || node_facts::has_flag(parent_data, NodeFlag::ChildrenAreInline)
            || !self.has_at_least_children(parent_data, MIN_SIBLINGS_FOR_CONFINED_RELAYOUT)
        {
            return false;
        }
        if node_facts::node_is_floating(data, Some(style))
            || node_facts::node_is_inline_outside(Some(style))
            || style.width().is_intrinsic_sizing_constraint()
            || style.min_width().is_intrinsic_sizing_constraint()
            || style.max_width().is_intrinsic_sizing_constraint()
        {
            return false;
        }
        matches!(
            formatting_context_type_created_by_node_data(data, Some(style), false, || {
                self.style_view(parent).map(|style| style.writing_mode())
            }),
            Some(FormattingContextType::Block | FormattingContextType::Flex | FormattingContextType::Grid)
        )
    }
}

/// Whether the layout of `ancestor`, an ancestor of a boundary, reads nothing of the boundary but its outer size: it is
/// a block container in a block flow, sized by its containing block, that neither fragments nor clamps its contents.
fn ancestor_reads_only_outer_size_of_boundary(pass: &LayoutPass<'_>, ancestor: Node, writing_mode: Option<u8>) -> bool {
    let facts = NodeFacts::new(pass, ancestor);
    let data = pass.node_data(ancestor);
    let Some(style) = pass.computed_values_view_if_styled(ancestor) else {
        // An anonymous block wrapper takes its parent's flow.
        return facts.is_anonymous() && facts.is_block_container() && !facts.is_anonymous_button_content_wrapper();
    };
    !(facts.is_floating_or_absolutely_positioned()
        || facts.is_inline()
        || facts.is_atomic_inline()
        || !facts.is_block_container()
        || facts.children_are_inline()
        || node_facts::has_flag(data, NodeFlag::IsFlexItem)
        || node_facts::has_flag(data, NodeFlag::IsGridItem)
        || facts.is_replaced_box_with_children()
        || facts.is_fieldset_box()
        || facts.has_fieldset_content_wrapper()
        || facts.lays_out_in_columns()
        || facts.is_table_wrapper()
        || facts.is_table_cell()
        || block_formatting_context::is_line_clamp_container(pass, ancestor)
        || style.width().is_intrinsic_sizing_constraint()
        || style.min_width().is_intrinsic_sizing_constraint()
        || style.max_width().is_intrinsic_sizing_constraint()
        || Some(style.writing_mode()) != writing_mode
        || !matches!(formatting_context_type_created_by_box(facts), None | Some(FormattingContextType::Block)))
}

/// Whether `node` holds a float in the block formatting context it takes part in, outside the formatting contexts its
/// descendants establish.
fn holds_float_in_its_flow(pass: &LayoutPass<'_>, node: Node) -> bool {
    let facts = NodeFacts::new(pass, node);
    if !facts.is_box() {
        return false;
    }
    if facts.is_floating() {
        return true;
    }
    if formatting_context_type_created_by_box(facts).is_some() {
        return false;
    }
    pass.children(node).any(|child| holds_float_in_its_flow(pass, child))
}

/// Whether no float comes before `root` in the block formatting context it is placed in, where its placement depends on
/// nothing but its size: the placement of a box that establishes a formatting context avoids the floats in reach of it,
/// and only a float before a box in the flow reaches it.
fn no_float_precedes_in_its_flow(pass: &LayoutPass<'_>, root: Node) -> bool {
    let mut node = root;
    loop {
        let mut sibling = pass.node_data(node).previous_sibling.get();
        while !sibling.is_invalid() {
            if holds_float_in_its_flow(pass, sibling) {
                return false;
            }
            sibling = pass.node_data(sibling).previous_sibling.get();
        }
        let parent = pass.parent(node);
        if parent.is_invalid() || formatting_context_type_created_by_box(NodeFacts::new(pass, parent)).is_some() {
            return true;
        }
        node = parent;
    }
}

/// The request the parent of `root` made of it for the layout it committed, where a relayout of `root` alone for that
/// request leaves the rest of the document as committed whenever the root's size and box sides come out as committed.
pub(super) fn confined_replay_request(pass: &LayoutPass<'_>, root: Node) -> Option<fc_run_cache::LayoutRequest> {
    let data = pass.node_data(root);
    if node_facts::has_flag(data, NodeFlag::NeedsOwnGeometryUpdate) {
        return None;
    }
    let writing_mode = pass.computed_values_view_if_styled(root).map(|style| style.writing_mode());
    let parent = data.parent.get();
    let mut ancestor = parent;
    while !ancestor.is_invalid() {
        if !ancestor_reads_only_outer_size_of_boundary(pass, ancestor, writing_mode) {
            return None;
        }
        if node_facts::has_flag(pass.node_data(ancestor), NodeFlag::IsDocumentElement) {
            break;
        }
        ancestor = pass.node_data(ancestor).parent.get();
    }
    if ancestor.is_invalid() || !no_float_precedes_in_its_flow(pass, root) {
        return None;
    }
    let entry = pass.fc_run_cache_store()?.committed_entry_of(pass.arena(), root)?;
    let request = entry.key().clone();
    let fc_type = formatting_context_type_created_by_box(NodeFacts::new(pass, root))?;
    // The request stands for the parent's frame, the box's own kind and the space its parent gave it.
    let rebuilt_key = fc_run_cache::LayoutRequest::new(pass, fc_type, request.input.clone(), request.root_cells);
    (rebuilt_key == request
        && matches!(
            request.input.participation,
            ParticipationInParentFormattingContext::BlockLevel
        ))
    .then_some(request)
}

/// Lays out the root of `run` again for `request`, the request its parent made of it for its committed layout, and
/// places it as committed. Answers whether its size and box sides came out as committed, without which the layout
/// around the root does not stand.
pub(super) fn lay_out_subtree_for_committed_request(
    run: &FormattingContextRun<'_>,
    request: fc_run_cache::LayoutRequest,
) -> bool {
    let root = run.box_;
    let pass = &run.pass;
    let Some(committed_root_link) = pass.committed_fragment_link(root) else {
        return false;
    };
    let committed_cells = used_values::RootInputCells::of_committed_fragment_link(&committed_root_link, pass.frame);
    let fragments = run.fragments.expect("partial relayout must build fragments");
    let mut run_request = RunRequest::new(
        pass,
        root,
        request.fc_type,
        request.input.clone(),
        request.root_cells,
        pass.in_flow_containing_block(root),
        RunCaller::Parent {
            collects_fragments: true,
        },
        false,
    );
    run_request.key = request;
    let root_layout = run_formatting_context(*pass, run_request, RunSideInputs::default());
    let keeps_committed_geometry = sizes_and_box_sides(root_layout.cells()) == sizes_and_box_sides(committed_cells);
    let root_geometry = root_layout.placed_child().geometry;
    let fragment_arrival = root_layout.into_fragment_arrival(run);
    let facts_decided_by_parent = run_state::FactsDecidedByParent::of_committed_link(
        &committed_root_link,
        pass.frame,
        fragment_tree::committed_content_size_of(pass, committed_root_link.placement.containing_block),
    );
    let (Some(placement), Some(run_root_fragment)) = (facts_decided_by_parent.placement, fragment_arrival) else {
        return false;
    };
    fragments.take_in_child_root_at_placement(root, run_root_fragment, pass);
    fragments.note_placed_box(
        &run.pass,
        root,
        placement,
        cells_kept_for_contained_abspos(run, root, || root_geometry.cells),
    );
    fragments.build_fragment_for_placed_box(
        pass,
        root,
        None,
        root_geometry,
        facts_decided_by_parent,
        None,
        None,
        None,
        FfiCssPixelPoint::default(),
    );
    keeps_committed_geometry
}
