/*
 * Copyright (c) 2020, the SerenityOS developers.
 * Copyright (c) 2024, Jamie Mansfield <jmansfield@cadixdev.org>
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/Optional.h>
#include <LibWeb/HTML/HTMLElement.h>
#include <LibWebCommon/WebIDL/Types.h>

namespace Web::HTML {

// NOTE: This element is marked as obsolete, but is still listed as required by the specification.
class HTMLMarqueeElement final : public HTMLElement {
    WEB_WRAPPABLE(HTMLMarqueeElement, HTMLElement);
    GC_DECLARE_ALLOCATOR(HTMLMarqueeElement);

public:
    virtual ~HTMLMarqueeElement() override;

    WebIDL::UnsignedLong scroll_amount();
    void set_scroll_amount(WebIDL::UnsignedLong);

    WebIDL::UnsignedLong scroll_delay();
    void set_scroll_delay(WebIDL::UnsignedLong);

    WebIDL::Long loop() const;
    void set_loop(WebIDL::Long);

    void start();
    void stop();

    // Fits the animation to the sizes that layout gave the element and its contents. Returns whether that changed the
    // style of the element's shadow tree, so that style and layout have to be updated again.
    bool update_animation_after_layout(Layout::BegunRead const&);

private:
    HTMLMarqueeElement(DOM::Document&, DOM::QualifiedName);

    enum class Behavior {
        Scroll,
        Slide,
        Alternate,
    };
    Behavior behavior() const;

    enum class Direction {
        Left,
        Right,
        Up,
        Down,
    };
    Direction direction() const;
    bool moves_horizontally() const { return first_is_one_of(direction(), Direction::Left, Direction::Right); }

    double scroll_interval_in_milliseconds();
    WebIDL::Long loops_to_run() const;

    // The sizes of the marquee and its contents along the axis they move on, in CSS pixels.
    struct Extents {
        double marquee { 0 };
        double contents { 0 };

        bool operator==(Extents const&) const = default;
    };

    void create_shadow_tree_if_needed();
    void update_shadow_tree_layout();
    bool update_animation();
    void finish_animation();

    // ^DOM::Node
    virtual void visit_edges(Cell::Visitor&) override;
    virtual void inserted() override;
    virtual void removed_from(IsSubtreeRoot, Node* old_ancestor, Node& old_root) override;

    // ^DOM::Element
    virtual void attribute_changed(Utf16FlyString const& name, Optional<Utf16String> const& old_value, Optional<Utf16String> const& value, Optional<Utf16FlyString> const& namespace_) override;

    virtual bool is_presentational_hint(Utf16FlyString const&) const override;
    virtual void apply_presentational_hints(Vector<CSS::StyleProperty>&) const override;

    GC::Ptr<DOM::Element> m_viewport_element;
    GC::Ptr<DOM::Element> m_contents_element;

    Optional<Extents> m_extents;
    Utf16String m_animation_style;

    // https://html.spec.whatwg.org/multipage/obsolete.html#concept-marquee-on
    bool m_is_turned_on { true };

    // https://html.spec.whatwg.org/multipage/obsolete.html#marquee-current-loop-index
    // NB: This counts the loops of finished animations. The running one keeps count of its own.
    WebIDL::Long m_current_loop_index { 0 };

    // Whether the contents stay where the last loop left them.
    bool m_has_finished { false };
    // Style only starts an animation anew when it has another name.
    bool m_uses_other_animation_name { false };
};

}
