/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <LibGC/Heap.h>
#include <LibWeb/MediaCapture/OverconstrainedError.h>
#include <LibWeb/WebIDL/ExceptionOr.h>

namespace Web::MediaCapture {

GC_DEFINE_ALLOCATOR(OverconstrainedError);

GC::Ref<OverconstrainedError> OverconstrainedError::create(Utf16String constraint, Utf16String const& message)
{
    return GC::Heap::the().allocate<OverconstrainedError>(move(constraint), message);
}

// https://w3c.github.io/mediacapture-main/#dom-overconstrainederror-constructor
WebIDL::ExceptionOr<GC::Ref<OverconstrainedError>> OverconstrainedError::construct_impl(Utf16String const& constraint, Utf16String const& message)
{
    // 1. Let constraint be the constructor's first argument.
    // 2. Let message be the constructor's second argument.
    // 3. Let e be a new OverconstrainedError object.
    // 4. Invoke the DOMException constructor of e with the message argument set to message and the name argument set to
    //    "OverconstrainedError".
    // 5. Set e.constraint to constraint.
    // 6. Return e.
    return create(constraint, message);
}

OverconstrainedError::OverconstrainedError(Utf16String constraint, Utf16String const& message)
    : WebIDL::DOMException("OverconstrainedError"_fly_string, message)
    , m_constraint(move(constraint))
{
}

OverconstrainedError::~OverconstrainedError() = default;

}
