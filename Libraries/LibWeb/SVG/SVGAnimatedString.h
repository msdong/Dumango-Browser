/*
 * Copyright (c) 2023, Luke Wilde <lukew@serenityos.org>
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/Optional.h>
#include <AK/String.h>
#include <AK/Utf16String.h>
#include <LibWeb/Bindings/Wrappable.h>
#include <LibWeb/DOM/QualifiedName.h>
#include <LibWeb/Export.h>
#include <LibWeb/TrustedTypes/TrustedScriptURL.h>
#include <LibWeb/WebIDL/ExceptionOr.h>

namespace Web::SVG {

// https://svgwg.org/svg2-draft/types.html#InterfaceSVGAnimatedString
class WEB_API SVGAnimatedString final : public Bindings::GCAllocatedWrappable {
    WEB_WRAPPABLE(SVGAnimatedString, Bindings::GCAllocatedWrappable);
    GC_DECLARE_ALLOCATOR(SVGAnimatedString);

public:
    [[nodiscard]] static GC::Ref<SVGAnimatedString> create(GC::Ref<SVGElement> element, DOM::QualifiedName reflected_attribute, Optional<DOM::QualifiedName> deprecated_reflected_attribute = {}, Optional<Utf16String> initial_value = {});
    virtual ~SVGAnimatedString() override;

    Utf16String base_val() const;
    TrustedTypes::TrustedScriptURLOrString base_val_for_bindings() const { return base_val(); }
    WebIDL::ExceptionOr<void> set_base_val_for_bindings(TrustedTypes::TrustedScriptURLOrString const& base_val);

private:
    SVGAnimatedString(GC::Ref<SVGElement> element, DOM::QualifiedName reflected_attribute, Optional<DOM::QualifiedName> deprecated_reflected_attribute, Optional<Utf16String> initial_value);

    virtual void visit_edges(GC::Cell::Visitor&) override;

    GC::Ref<SVGElement> m_element;
    DOM::QualifiedName m_reflected_attribute;
    Optional<DOM::QualifiedName> m_deprecated_reflected_attribute;
    Optional<Utf16String> m_initial_value;
};

}
