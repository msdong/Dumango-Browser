/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/Utf16String.h>
#include <LibWeb/WebIDL/DOMException.h>

namespace Web::MediaCapture {

// https://w3c.github.io/mediacapture-main/#overconstrainederror-interface
// The error a page gets when no device satisfies a required constraint, such as a camera asked for by an id that is gone.
// Pages tell it apart from a missing device by its name and retry with looser constraints.
class OverconstrainedError final : public WebIDL::DOMException {
    WEB_WRAPPABLE(OverconstrainedError, WebIDL::DOMException);
    GC_DECLARE_ALLOCATOR(OverconstrainedError);

public:
    [[nodiscard]] static GC::Ref<OverconstrainedError> create(Utf16String constraint, Utf16String const& message);
    static WebIDL::ExceptionOr<GC::Ref<OverconstrainedError>> construct_impl(Utf16String const& constraint, Utf16String const& message);
    virtual ~OverconstrainedError() override;

    // https://w3c.github.io/mediacapture-main/#dom-overconstrainederror-constraint
    Utf16String const& constraint() const { return m_constraint; }

private:
    OverconstrainedError(Utf16String constraint, Utf16String const& message);

    Utf16String m_constraint;
};

}
