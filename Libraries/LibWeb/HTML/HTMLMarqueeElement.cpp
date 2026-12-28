/*
 * Copyright (c) 2020, the SerenityOS developers.
 * Copyright (c) 2024, Jamie Mansfield <jmansfield@cadixdev.org>
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/Math.h>
#include <AK/Utf16StringBuilder.h>
#include <LibGC/Heap.h>
#include <LibJS/Runtime/NativeFunction.h>
#include <LibWeb/CSS/CSSStyleProperties.h>
#include <LibWeb/CSS/PropertyID.h>
#include <LibWeb/CSS/StyleValues/ColorStyleValue.h>
#include <LibWeb/CSS/Zoom.h>
#include <LibWeb/DOM/Document.h>
#include <LibWeb/DOM/ElementFactory.h>
#include <LibWeb/DOM/IDLEventListener.h>
#include <LibWeb/DOM/ShadowRoot.h>
#include <LibWeb/HTML/EventNames.h>
#include <LibWeb/HTML/HTMLMarqueeElement.h>
#include <LibWeb/HTML/Numbers.h>
#include <LibWeb/HTML/Parser/HTMLParser.h>
#include <LibWeb/HTML/Scripting/Environments.h>
#include <LibWeb/Layout/Node.h>
#include <LibWeb/Namespace.h>
#include <LibWeb/Painting/BoxViews.h>
#include <LibWeb/WebIDL/CallbackType.h>

namespace Web::HTML {

GC_DEFINE_ALLOCATOR(HTMLMarqueeElement);

HTMLMarqueeElement::HTMLMarqueeElement(DOM::Document& document, DOM::QualifiedName qualified_name)
    : HTMLElement(document, move(qualified_name))
{
}

HTMLMarqueeElement::~HTMLMarqueeElement() = default;

void HTMLMarqueeElement::visit_edges(Cell::Visitor& visitor)
{
    Base::visit_edges(visitor);
    visitor.visit(m_viewport_element);
    visitor.visit(m_contents_element);
}

void HTMLMarqueeElement::inserted()
{
    Base::inserted();
    if (!is_connected())
        return;
    create_shadow_tree_if_needed();
    document().register_marquee_element({}, *this);
}

void HTMLMarqueeElement::removed_from(IsSubtreeRoot is_subtree_root, Node* old_ancestor, Node& old_root)
{
    Base::removed_from(is_subtree_root, old_ancestor, old_root);
    document().unregister_marquee_element({}, *this);
}

void HTMLMarqueeElement::attribute_changed(Utf16FlyString const& name, Optional<Utf16String> const& old_value, Optional<Utf16String> const& value, Optional<Utf16FlyString> const& namespace_)
{
    Base::attribute_changed(name, old_value, value, namespace_);

    if (name == HTML::AttributeNames::direction) {
        update_shadow_tree_layout();
        // NB: The sizes along another axis are known once layout has run again.
        m_extents = {};
    }
    if (first_is_one_of(name, HTML::AttributeNames::behavior, HTML::AttributeNames::direction, HTML::AttributeNames::loop,
            HTML::AttributeNames::scrollamount, HTML::AttributeNames::scrolldelay, HTML::AttributeNames::truespeed))
        update_animation();
}

// The contents move in a shadow tree, on a CSS animation that the Compositor can run without the page:
//
//     <div>        as wide as the marquee, but without a min-content width
//         <div>    as large as the contents, and the box that moves
//             <slot>
void HTMLMarqueeElement::create_shadow_tree_if_needed()
{
    if (shadow_root())
        return;

    auto shadow_root = DOM::ShadowRoot::create(document(), *this, Web::DOM::ShadowRootMode::Closed);
    shadow_root->set_user_agent_internal(true);
    set_shadow_root(shadow_root);

    m_viewport_element = MUST(DOM::create_element(document(), HTML::TagNames::div, Namespace::HTML));
    MUST(shadow_root->append_child(*m_viewport_element));

    m_contents_element = MUST(DOM::create_element(document(), HTML::TagNames::div, Namespace::HTML));
    MUST(m_viewport_element->append_child(*m_contents_element));

    // NB: The slot keeps the custom properties that the animation is given from the contents of the page.
    auto slot = MUST(DOM::create_element(document(), HTML::TagNames::slot, Namespace::HTML));
    slot->set_attribute_value(HTML::AttributeNames::style, "--ua-marquee-from: initial; --ua-marquee-to: initial"_utf16);
    MUST(m_contents_element->append_child(slot));

    auto& realm = HTML::relevant_realm(*this);
    auto on_animation_end_function = JS::NativeFunction::create(
        realm, GC::create_function<JS::ThrowCompletionOr<JS::Value>(JS::VM&)>(GC::Heap::the(), GC::captures(*this), [](auto& self, JS::VM&) {
            self.finish_animation();
            return JS::js_undefined();
        }),
        0, Utf16FlyString {}, &realm);
    auto on_animation_end = GC::Heap::the().allocate<WebIDL::CallbackType>(*on_animation_end_function, realm);
    shadow_root->add_event_listener_without_options(HTML::EventNames::animationend, DOM::IDLEventListener::create(on_animation_end));

    update_shadow_tree_layout();
    update_animation();
}

void HTMLMarqueeElement::update_shadow_tree_layout()
{
    if (!m_viewport_element)
        return;

    // NB: Contents that move sideways are never wrapped to fit the marquee, and must not make what the marquee is in, such
    //     as a table cell, any wider either. A grid column that can shrink to nothing has no min-content width.
    auto viewport_style = moves_horizontally()
        ? u"display: grid; grid-template-columns: minmax(0, max-content); justify-content: left"sv
        : u"display: block"sv;
    auto contents_style = moves_horizontally()
        ? u"width: max-content; justify-self: left"sv
        : u"width: auto; justify-self: auto"sv;
    m_viewport_element->set_attribute_value(HTML::AttributeNames::style, Utf16String::from_utf16(viewport_style));
    m_contents_element->set_attribute_value(HTML::AttributeNames::style, Utf16String::formatted("display: flow-root; {}", contents_style));
    m_animation_style = {};
}

// https://html.spec.whatwg.org/multipage/obsolete.html#attr-marquee-behavior
HTMLMarqueeElement::Behavior HTMLMarqueeElement::behavior() const
{
    auto value = get_attribute(HTML::AttributeNames::behavior);
    if (value.has_value() && value->equals_ignoring_ascii_case(u"slide"sv))
        return Behavior::Slide;
    if (value.has_value() && value->equals_ignoring_ascii_case(u"alternate"sv))
        return Behavior::Alternate;
    // The attribute's missing value default and invalid value default are both the scroll state.
    return Behavior::Scroll;
}

// https://html.spec.whatwg.org/multipage/obsolete.html#attr-marquee-direction
HTMLMarqueeElement::Direction HTMLMarqueeElement::direction() const
{
    auto value = get_attribute(HTML::AttributeNames::direction);
    if (value.has_value() && value->equals_ignoring_ascii_case(u"right"sv))
        return Direction::Right;
    if (value.has_value() && value->equals_ignoring_ascii_case(u"up"sv))
        return Direction::Up;
    if (value.has_value() && value->equals_ignoring_ascii_case(u"down"sv))
        return Direction::Down;
    // The attribute's missing value default and invalid value default are both the left state.
    return Direction::Left;
}

// https://html.spec.whatwg.org/multipage/obsolete.html#marquee-scroll-interval
double HTMLMarqueeElement::scroll_interval_in_milliseconds()
{
    // 1. If the element has a scrolldelay attribute, and parsing its value using the rules for parsing non-negative
    //    integers does not return an error, then let delay be the parsed value. Otherwise, let delay be 85.
    auto delay = scroll_delay();

    // 2. If the element does not have a truespeed attribute, and the delay value is less than 60, then let delay be 60
    //    instead.
    if (!has_attribute(HTML::AttributeNames::truespeed) && delay < 60)
        delay = 60;

    // 3. The marquee scroll interval is delay, interpreted in milliseconds.
    return delay;
}

// https://html.spec.whatwg.org/multipage/obsolete.html#marquee-loop-count
WebIDL::Long HTMLMarqueeElement::loop() const
{
    // A marquee element has a marquee loop count, which, if the element has a loop attribute, and parsing its value using
    // the rules for parsing integers does not return an error or a number less than 1, is the parsed value, and otherwise
    // is -1.
    if (auto value = get_attribute(HTML::AttributeNames::loop); value.has_value()) {
        if (auto loop_count = parse_integer(*value); loop_count.has_value() && *loop_count >= 1)
            return *loop_count;
    }
    return -1;
}

// https://html.spec.whatwg.org/multipage/obsolete.html#dom-marquee-loop
void HTMLMarqueeElement::set_loop(WebIDL::Long value)
{
    // on setting, if the new value is different than the element's marquee loop count and either greater than zero or equal
    // to -1, must set the element's loop content attribute (adding it if necessary) to the valid integer that represents
    // the new value. (Other values are ignored.)
    if (value != loop() && (value > 0 || value == -1))
        set_attribute_value(HTML::AttributeNames::loop, Utf16String::number(value));
}

// How many loops the animation runs for from here, or -1 if it never ends.
WebIDL::Long HTMLMarqueeElement::loops_to_run() const
{
    auto loop_count = loop();
    if (loop_count == -1) {
        // INTEROP: Contents that slide in stay where they arrive in other browsers, unless the page asks for more loops.
        if (behavior() != Behavior::Slide)
            return -1;
        loop_count = 1;
    }
    // NB: A marquee that is turned on again after its last loop runs until the current loop index is incremented next.
    return max(1, loop_count - m_current_loop_index);
}

// https://html.spec.whatwg.org/multipage/obsolete.html#dom-marquee-start
void HTMLMarqueeElement::start()
{
    // When the start() method is called, the marquee element must be turned on.
    m_is_turned_on = true;
    if (exchange(m_has_finished, false))
        m_uses_other_animation_name = !m_uses_other_animation_name;
    update_animation();
}

// https://html.spec.whatwg.org/multipage/obsolete.html#dom-marquee-stop
void HTMLMarqueeElement::stop()
{
    // When the stop() method is called, the marquee element must be turned off.
    m_is_turned_on = false;
    update_animation();
}

// https://html.spec.whatwg.org/multipage/obsolete.html#marquee-current-loop-index
void HTMLMarqueeElement::finish_animation()
{
    // NB: Only an animation with a last loop ends, which is when the current loop index reaches the loop count.
    // 2. Increment the marquee current loop index by one.
    m_current_loop_index += loops_to_run();

    // 3. If the marquee current loop index is now greater than or equal to the element's marquee loop count, turn off the
    //    marquee element.
    m_is_turned_on = false;
    m_has_finished = true;
}

bool HTMLMarqueeElement::update_animation_after_layout(Layout::BegunRead const& read)
{
    if (!m_contents_element)
        return false;

    auto extent_of = [&](DOM::Element const& element) -> Optional<double> {
        auto const* layout_node = element.unsafe_layout_node(read);
        // NB: An inline box has no size to move the contents through.
        if (!layout_node || layout_node->is_inline_node() || !Painting::has_committed_box(*layout_node))
            return {};
        auto extent = moves_horizontally() ? Painting::content_width(*layout_node) : Painting::content_height(*layout_node);
        return CSS::unscaled(extent.to_double(), CSS::effective_zoom(*layout_node));
    };

    Optional<Extents> extents;
    if (auto marquee = extent_of(*this); marquee.has_value()) {
        if (auto contents = extent_of(*m_contents_element); contents.has_value())
            extents = Extents { *marquee, *contents };
    }
    if (extents == m_extents)
        return false;
    m_extents = extents;
    return update_animation();
}

// https://html.spec.whatwg.org/multipage/rendering.html#the-marquee-element-2
bool HTMLMarqueeElement::update_animation()
{
    if (!m_contents_element || !m_extents.has_value())
        return false;

    // NB: The last animation stays as it ended, with the contents where they arrived, until the marquee is turned on again.
    if (m_has_finished)
        return false;

    auto [marquee, contents] = *m_extents;
    auto moves_to_the_start = first_is_one_of(direction(), Direction::Left, Direction::Up);

    // The offsets at which the contents lie flush with each edge of the marquee, and just outside of it.
    double const flush_with_start = 0;
    double const flush_with_end = marquee - contents;
    double const outside_start = -contents;
    double const outside_end = marquee;

    double from = 0;
    double to = 0;
    switch (behavior()) {
    case Behavior::Scroll:
        // INTEROP: The specification describes scroll as ending flush with the end side and slide as ending off of it, but
        //          every browser does it the other way around, as the names say.
        from = moves_to_the_start ? outside_end : outside_start;
        to = moves_to_the_start ? outside_start : outside_end;
        break;
    case Behavior::Slide:
        from = moves_to_the_start ? outside_end : outside_start;
        to = moves_to_the_start ? flush_with_start : flush_with_end;
        break;
    case Behavior::Alternate:
        // NB: Contents larger than the marquee move until their other edge shows, still in the given direction first.
        from = moves_to_the_start ? max(flush_with_start, flush_with_end) : min(flush_with_start, flush_with_end);
        to = moves_to_the_start ? min(flush_with_start, flush_with_end) : max(flush_with_start, flush_with_end);
        break;
    }

    // In any case, the animation should proceed such that there is a delay given by the marquee scroll interval between each
    // frame, and such that the content moves at most the distance given by the marquee scroll distance with each frame.
    // NB: The contents move evenly at the speed that gives, as they do in other browsers.
    auto distance_per_step = static_cast<double>(scroll_amount());
    auto duration = distance_per_step > 0 ? AK::abs(to - from) * scroll_interval_in_milliseconds() / distance_per_step : 0;

    Utf16String animation;
    if (duration > 0) {
        auto loops = loops_to_run();
        // When the marquee current loop index is odd, slide the contents of the element in the opposite direction
        auto starts_reversed = m_current_loop_index % 2 != 0;
        auto direction = behavior() != Behavior::Alternate ? u"normal"sv
            : starts_reversed                              ? u"alternate-reverse"sv
                                                           : u"alternate"sv;
        animation = Utf16String::formatted("{} {}ms linear {} {} forwards {}",
            m_uses_other_animation_name ? u"-ua-marquee-again"sv : u"-ua-marquee"sv,
            duration,
            loops == -1 ? "infinite"_utf16 : Utf16String::number(loops),
            direction,
            m_is_turned_on ? u"running"sv : u"paused"sv);
    }

    auto axis = moves_horizontally() ? u"X"sv : u"Y"sv;
    auto animation_style = Utf16String::formatted("{}/{}/{}/{}", animation, axis, from, to);
    if (m_animation_style == animation_style)
        return false;
    m_animation_style = move(animation_style);

    auto style = m_contents_element->style();
    auto from_transform = Utf16String::formatted("translate{}({}px)", axis, from);
    auto to_transform = Utf16String::formatted("translate{}({}px)", axis, to);
    MUST(style->set_property("--ua-marquee-from"_utf16_fly_string, from_transform.utf16_view(), {}));
    MUST(style->set_property("--ua-marquee-to"_utf16_fly_string, to_transform.utf16_view(), {}));
    if (animation.is_empty())
        (void)MUST(style->remove_property(CSS::PropertyID::Animation));
    else
        MUST(style->set_property(CSS::PropertyID::Animation, animation.utf16_view()));
    return true;
}

bool HTMLMarqueeElement::is_presentational_hint(Utf16FlyString const& name) const
{
    if (Base::is_presentational_hint(name))
        return true;

    return first_is_one_of(name,
        HTML::AttributeNames::bgcolor,
        HTML::AttributeNames::height,
        HTML::AttributeNames::hspace,
        HTML::AttributeNames::vspace,
        HTML::AttributeNames::width);
}

void HTMLMarqueeElement::apply_presentational_hints(Vector<CSS::StyleProperty>& properties) const
{
    HTMLElement::apply_presentational_hints(properties);
    for_each_attribute([&](Utf16FlyString const& name, Utf16View value) {
        if (name == HTML::AttributeNames::bgcolor) {
            // https://html.spec.whatwg.org/multipage/rendering.html#the-marquee-element-2:rules-for-parsing-a-legacy-colour-value
            auto color = parse_legacy_color_value(value);
            if (color.has_value())
                properties.append({ .property_id = CSS::PropertyID::BackgroundColor, .value = CSS::ColorStyleValue::create_from_color(color.value(), CSS::ColorSyntax::Legacy) });
        } else if (name == HTML::AttributeNames::height) {
            // https://html.spec.whatwg.org/multipage/rendering.html#the-marquee-element-2:maps-to-the-dimension-property
            if (auto parsed_value = parse_dimension_value(value)) {
                properties.append({ .property_id = CSS::PropertyID::Height, .value = *parsed_value });
            }
        } else if (name == HTML::AttributeNames::hspace) {
            if (auto parsed_value = parse_dimension_value(value)) {
                properties.append({ .property_id = CSS::PropertyID::MarginLeft, .value = *parsed_value });
                properties.append({ .property_id = CSS::PropertyID::MarginRight, .value = *parsed_value });
            }
        } else if (name == HTML::AttributeNames::vspace) {
            if (auto parsed_value = parse_dimension_value(value)) {
                properties.append({ .property_id = CSS::PropertyID::MarginTop, .value = *parsed_value });
                properties.append({ .property_id = CSS::PropertyID::MarginBottom, .value = *parsed_value });
            }
        } else if (name == HTML::AttributeNames::width) {
            if (auto parsed_value = parse_dimension_value(value)) {
                properties.append({ .property_id = CSS::PropertyID::Width, .value = *parsed_value });
            }
        }
    });
}

// https://html.spec.whatwg.org/multipage/obsolete.html#dom-marquee-scrollamount
WebIDL::UnsignedLong HTMLMarqueeElement::scroll_amount()
{
    // The scrollAmount IDL attribute must reflect the scrollamount content attribute. The default value is 6.
    if (auto scroll_amount_string = get_attribute(HTML::AttributeNames::scrollamount); scroll_amount_string.has_value()) {
        if (auto scroll_amount = parse_non_negative_integer(*scroll_amount_string); scroll_amount.has_value() && *scroll_amount <= 2147483647)
            return *scroll_amount;
    }
    return 6;
}

// https://html.spec.whatwg.org/multipage/obsolete.html#dom-marquee-scrollamount
void HTMLMarqueeElement::set_scroll_amount(WebIDL::UnsignedLong value)
{
    if (value > 2147483647)
        value = 6;
    set_attribute_value(HTML::AttributeNames::scrollamount, Utf16String::number(value));
}

// https://html.spec.whatwg.org/multipage/obsolete.html#dom-marquee-scrolldelay
WebIDL::UnsignedLong HTMLMarqueeElement::scroll_delay()
{
    // The scrollDelay IDL attribute must reflect the scrolldelay content attribute. The default value is 85.
    if (auto scroll_delay_string = get_attribute(HTML::AttributeNames::scrolldelay); scroll_delay_string.has_value()) {
        if (auto scroll_delay = parse_non_negative_integer(*scroll_delay_string); scroll_delay.has_value() && *scroll_delay <= 2147483647)
            return *scroll_delay;
    }
    return 85;
}

// https://html.spec.whatwg.org/multipage/obsolete.html#dom-marquee-scrolldelay
void HTMLMarqueeElement::set_scroll_delay(WebIDL::UnsignedLong value)
{
    if (value > 2147483647)
        value = 85;
    set_attribute_value(HTML::AttributeNames::scrolldelay, Utf16String::number(value));
}

}
