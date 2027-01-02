/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <LibGC/Ptr.h>
#include <LibGC/RootVector.h>
#include <LibWeb/Forward.h>

namespace Web::HTML {

// The fields of a sign-in form, as the password manager sees them: the account's name, and the password fields. A form
// with more than one password field changes a password or creates an account; the last one holds the new password.
struct LoginFields {
    GC::Ptr<HTMLInputElement> username;
    // NB: Filling in a field runs script of the page, which may drop the other fields.
    GC::RootVector<GC::Ref<HTMLInputElement>> passwords;
};

// The fields of the form the input belongs to, or of the inputs without a form in its document.
LoginFields login_fields_around(HTMLInputElement&);
LoginFields login_fields_of(HTMLFormElement&);
// The sign-in fields inside a subtree, such as one a page took out of the document.
LoginFields login_fields_in(DOM::Node&);

bool is_text_like_login_field(HTMLInputElement const&);

}
