/*
 * Copyright (c) 2025, Psychpsyo <psychpsyo@gmail.com>
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/HashMap.h>
#include <AK/Time.h>
#include <AK/Optional.h>
#include <LibGfx/DecodedImageFrame.h>
#include <LibGfx/Forward.h>
#include <LibWeb/Animations/KeyframeSetHandle.h>
#include <LibWeb/Bindings/Wrappable.h>
#include <LibWeb/CSS/EasingFunction.h>
#include <LibWeb/CSS/StyleValues/RustStyleValueHandle.h>
#include <LibWeb/DOM/PseudoElement.h>
#include <LibWeb/Export.h>
#include <LibWeb/Forward.h>
#include <LibWebCommon/CSS/PreferredColorScheme.h>
#include <LibWebCommon/PixelUnits.h>

namespace Web::ViewTransition {

// A translate() <transform-function> style value built as a bare Rust handle: captured transforms
// are only stored and (eventually) serialized into the dynamic view transition style sheet, so no
// C++ wrapper facade is needed.
CSS::RustStyleValueHandle make_translation_transform(CSSPixels x, CSSPixels y);

// https://drafts.csswg.org/css-view-transitions-1/#named-view-transition-pseudo
class NamedViewTransitionPseudoElement
    : public DOM::SyntheticPseudoElementTreeNode {
    GC_CELL(NamedViewTransitionPseudoElement, DOM::SyntheticPseudoElementTreeNode);
    GC_DECLARE_ALLOCATOR(NamedViewTransitionPseudoElement);

    NamedViewTransitionPseudoElement(CSS::PseudoElement, Utf16FlyString);

    // Several of the view transition pseudo-elements are named view transition pseudo-elements, which are
    // functional tree-abiding view transition pseudo-elements associated with a view transition name.
    Utf16FlyString m_view_transition_name;
};

// https://drafts.csswg.org/css-view-transitions-1/#::view-transition-old
// https://drafts.csswg.org/css-view-transitions-1/#::view-transition-new
class ReplacedNamedViewTransitionPseudoElement
    : public NamedViewTransitionPseudoElement {
    GC_CELL(ReplacedNamedViewTransitionPseudoElement, NamedViewTransitionPseudoElement);
    GC_DECLARE_ALLOCATOR(ReplacedNamedViewTransitionPseudoElement);

    ReplacedNamedViewTransitionPseudoElement(CSS::PseudoElement, Utf16FlyString, Optional<Gfx::DecodedImageFrame>);

    Optional<Gfx::DecodedImageFrame> m_content;
};

// https://drafts.csswg.org/css-view-transitions-1/#captured-element
// https://drafts.csswg.org/css-animations-1/#animations
// One of the CSS animations a view transition pseudo-element names, as its style gave it when the transition began to
// animate.
struct PseudoElementAnimation {
    Utf16FlyString name;
    double delay_ms { 0 };
    double duration_ms { 0 };
    double iteration_count { 1 };
    bool reverse { false };
    bool alternate { false };
    bool fills_backwards { false };
    bool fills_forwards { false };
    Optional<CSS::EasingFunction> easing;
    // The keyframes of an animation the page defines, which the transition samples where its own are not named.
    Animations::KeyframeSetHandle keyframes;

    double end_time_ms() const { return delay_ms + duration_ms * iteration_count; }
};

struct CapturedElement : public JS::Cell {
    GC_CELL(CapturedElement, JS::Cell)
    GC_DECLARE_ALLOCATOR(CapturedElement);

    Optional<Gfx::DecodedImageFrame> old_image {};
    // Where the element showed in the viewport when its old image was captured.
    CSSPixelRect old_rect {};
    // The image of the new element as the last frame captured it.
    Optional<Gfx::DecodedImageFrame> new_image {};
    // The declarations the group styles rule was last written with.
    Utf16String group_styles_declarations;
    CSSPixels old_width = 0;
    CSSPixels old_height = 0;
    CSS::RustStyleValueHandle old_transform = make_translation_transform(0, 0);
    Optional<CSS::WritingMode> old_writing_mode {};
    Optional<CSS::Direction> old_direction {};
    // FIXME: old_text_orientation
    Optional<CSS::MixBlendMode> old_mix_blend_mode {};
    CSS::RustStyleValueHandle old_backdrop_filter {};
    Optional<CSS::PreferredColorScheme> old_color_scheme {};
    GC::Ptr<DOM::Element> new_element {};

    // The animations of the ::view-transition-group(), ::view-transition-old() and ::view-transition-new() of the name.
    Vector<PseudoElementAnimation> group_animations;
    Vector<PseudoElementAnimation> old_animations;
    Vector<PseudoElementAnimation> new_animations;
    // The opacities the style of ::view-transition-old() and ::view-transition-new() give them.
    double old_opacity { 1 };
    double new_opacity { 1 };

    GC::Ptr<CSS::CSSKeyframesRule> group_keyframes {};
    GC::Ptr<CSS::CSSStyleRule> group_animation_name_rule {};
    GC::Ptr<CSS::CSSStyleRule> group_styles_rule {};
    GC::Ptr<CSS::CSSStyleRule> image_pair_isolation_rule {};
    GC::Ptr<CSS::CSSStyleRule> image_animation_name_rule {};

private:
    virtual void visit_edges(JS::Cell::Visitor&) override;
};

// https://drafts.csswg.org/css-view-transitions-1/#callbackdef-viewtransitionupdatecallback
// https://drafts.csswg.org/css-view-transitions-2/#view-transition-params
struct ViewTransitionParams : public JS::Cell {
    GC_CELL(ViewTransitionParams, JS::Cell)
    GC_DECLARE_ALLOCATOR(ViewTransitionParams);

    OrderedHashMap<Utf16FlyString, GC::Ptr<CapturedElement>> named_elements;
    Optional<CSSPixelSize> initial_snapshot_containing_block_size;

private:
    virtual void visit_edges(JS::Cell::Visitor&) override;
};

using ViewTransitionUpdateCallback = GC::Ptr<WebIDL::CallbackType>;

class ViewTransition final : public Bindings::GCAllocatedWrappable {
    WEB_WRAPPABLE(ViewTransition, Bindings::GCAllocatedWrappable);
    GC_DECLARE_ALLOCATOR(ViewTransition);

public:
    static GC::Ref<ViewTransition> create(GC::Ref<DOM::Document>, GC::Ref<WebIDL::Promise> ready_promise,
        GC::Ref<WebIDL::Promise> update_callback_done_promise, GC::Ref<WebIDL::Promise> finished_promise);
    virtual ~ViewTransition() override = default;

    // https://drafts.csswg.org/css-view-transitions-1/#dom-viewtransition-updatecallbackdone
    GC::Ref<WebIDL::Promise> update_callback_done() const { return m_update_callback_done_promise; }
    // https://drafts.csswg.org/css-view-transitions-1/#dom-viewtransition-ready
    GC::Ref<WebIDL::Promise> ready() const { return m_ready_promise; }
    // https://drafts.csswg.org/css-view-transitions-1/#dom-viewtransition-finished
    GC::Ref<WebIDL::Promise> finished() const { return m_finished_promise; }
    // https://drafts.csswg.org/css-view-transitions-1/#dom-viewtransition-skiptransition
    void skip_transition();

    // https://drafts.csswg.org/css-view-transitions-1/#setup-view-transition
    void setup_view_transition();

    // https://drafts.csswg.org/css-view-transitions-1/#activate-view-transition
    void activate_view_transition();

    // https://drafts.csswg.org/css-view-transitions-1/#capture-the-old-state
    ErrorOr<void> capture_the_old_state();

    // https://drafts.csswg.org/css-view-transitions-1/#capture-the-new-state
    ErrorOr<void> capture_the_new_state();

    // https://drafts.csswg.org/css-view-transitions-1/#setup-transition-pseudo-elements
    void setup_transition_pseudo_elements();

    // https://drafts.csswg.org/css-view-transitions-1/#call-the-update-callback
    void call_the_update_callback();

    // https://drafts.csswg.org/css-view-transitions-1/#schedule-the-update-callback
    void schedule_the_update_callback();

    // https://drafts.csswg.org/css-view-transitions-1/#skip-the-view-transition
    void skip_the_view_transition(JS::Value reason);
    void skip_the_view_transition(GC::Ref<WebIDL::DOMException> reason);

    // https://drafts.csswg.org/css-view-transitions-1/#handle-transition-frame
    void handle_transition_frame();

    // https://drafts.csswg.org/css-view-transitions-1/#update-pseudo-element-styles
    ErrorOr<void> update_pseudo_element_styles();

    // https://drafts.csswg.org/css-view-transitions-1/#clear-view-transition
    void clear_view_transition();

    // An image of a ::view-transition-old() or ::view-transition-new() pseudo-element, as it paints in this frame.
    struct PaintLayer {
        Gfx::DecodedImageFrame const* image { nullptr };
        CSSPixelRect rect;
        float opacity { 1 };
    };
    // The elements the transition captures, which paint as its pseudo-elements and not where they are, and the images
    // of the pseudo-elements in paint order, as the transition shows them in this frame.
    void collect_paint_inputs(Layout::BegunRead const&, Vector<Layout::Node const*>& skipped_boxes, Vector<PaintLayer>& layers) const;

    // https://drafts.csswg.org/css-view-transitions-1/#viewtransition-phase
    enum class Phase : u8 {
        PendingCapture,
        UpdateCallbackCalled,
        Animating,
        Done,
    };
    Phase phase() const { return m_phase; }
    void set_update_callback(ViewTransitionUpdateCallback callback) { m_update_callback = callback; }

    // https://drafts.csswg.org/css-view-transitions-2/#resolve-view-transition-rule
    // The types of the document's @view-transition rule, or nothing to skip the transition.
    static Optional<Vector<String>> resolve_view_transition_rule(DOM::Document&);

    // https://drafts.csswg.org/css-view-transitions-2/#setup-cross-document-view-transition
    // AD-HOC: newDocument is created once oldDocument is unloaded, so the params are handed over through the navigable.
    static GC::Ptr<ViewTransition> setup_cross_document_view_transition(DOM::Document& old_document, HTML::Navigable& navigable, URL::Origin const& new_document_origin, GC::Ref<GC::Function<void()>> proceed_with_navigation);

    // https://drafts.csswg.org/css-view-transitions-2/#resolve-inbound-cross-document-view-transition
    static GC::Ptr<ViewTransition> resolve_inbound_cross_document_view_transition(DOM::Document&);

    bool has_outbound_post_capture_steps() const { return !!m_outbound_post_capture_steps; }

    // https://drafts.csswg.org/css-view-transitions-2/#viewtransition-active-types
    Vector<String> const& active_types() const { return m_active_types; }
    void set_active_types(Vector<String>);
    // https://drafts.csswg.org/css-view-transitions-2/#proceed-with-cross-document-view-transition-after-capturing-old-state
    void run_outbound_capture();

private:
    ViewTransition(GC::Ref<DOM::Document>, GC::Ref<WebIDL::Promise>, GC::Ref<WebIDL::Promise>, GC::Ref<WebIDL::Promise>);

    DOM::Document& document() const { return m_document; }

    virtual void visit_edges(GC::Cell::Visitor&) override;

    GC::Ref<DOM::Document> m_document;

    // https://drafts.csswg.org/css-view-transitions-1/#viewtransition-named-elements
    OrderedHashMap<Utf16FlyString, GC::Ptr<CapturedElement>> m_named_elements = {};

    // The elements capture the old state captures, while it captures their images.
    Vector<GC::Ref<DOM::Element>> m_elements_being_captured;

    // Reads the animations of the pseudo-elements from their style, as they begin to animate.
    void read_pseudo_element_animations();

    // When the last of the animations of the pseudo-elements ends, in milliseconds after they began.
    double m_animations_end_time_ms { 0 };

    // When the transition's pseudo-elements began to animate.
    Optional<MonotonicTime> m_animation_start_time;

    // https://drafts.csswg.org/css-view-transitions-1/#viewtransition-phase
    Phase m_phase = Phase::PendingCapture;

    // https://drafts.csswg.org/css-view-transitions-1/#viewtransition-update-callback
    ViewTransitionUpdateCallback m_update_callback = {};

    // https://drafts.csswg.org/css-view-transitions-1/#viewtransition-ready-promise
    GC::Ref<WebIDL::Promise> m_ready_promise;

    // https://drafts.csswg.org/css-view-transitions-1/#viewtransition-update-callback-done-promise
    GC::Ref<WebIDL::Promise> m_update_callback_done_promise;

    // https://drafts.csswg.org/css-view-transitions-1/#viewtransition-finished-promise
    GC::Ref<WebIDL::Promise> m_finished_promise;

    // https://drafts.csswg.org/css-view-transitions-1/#viewtransition-transition-root-pseudo-element
    GC::Ref<DOM::SyntheticPseudoElementTreeNode> m_transition_root_pseudo_element;

    // https://drafts.csswg.org/css-view-transitions-1/#viewtransition-initial-snapshot-containing-block-size
    Optional<CSSPixelSize> m_initial_snapshot_containing_block_size;

    // https://drafts.csswg.org/css-view-transitions-2/#viewtransition-active-types
    Vector<String> m_active_types;

    // https://drafts.csswg.org/css-view-transitions-2/#viewtransition-outbound-post-capture-steps
    GC::Ptr<GC::Function<void(GC::Ptr<ViewTransitionParams>)>> m_outbound_post_capture_steps;
    GC::Ptr<Platform::Timer> m_outbound_capture_timeout;
};

}
