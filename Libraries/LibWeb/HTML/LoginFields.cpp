/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <LibWeb/DOM/Document.h>
#include <LibWeb/DOM/ShadowRoot.h>
#include <LibWeb/HTML/HTMLFormElement.h>
#include <LibWeb/HTML/HTMLInputElement.h>
#include <LibWeb/HTML/LoginFields.h>

namespace Web::HTML {

bool is_text_like_login_field(HTMLInputElement const& input)
{
    using enum HTMLInputElement::TypeAttributeState;
    auto type = input.type_state();
    return type == Text || type == Email || type == Telephone;
}

static bool has_autocomplete_token(HTMLInputElement const& input, Utf16View token)
{
    for (auto const& value : input.autocomplete_tokens()) {
        if (value.equals_ignoring_ascii_case(token))
            return true;
    }
    return false;
}

static LoginFields login_fields_from(GC::RootVector<GC::Ref<HTMLInputElement>> const& inputs)
{
    LoginFields fields;
    GC::Ptr<HTMLInputElement> named_username;
    GC::Ptr<HTMLInputElement> text_before_password;
    for (auto const& input : inputs) {
        if (input->is_actually_disabled())
            continue;
        if (input->type_state() == HTMLInputElement::TypeAttributeState::Password) {
            fields.passwords.append(input);
            continue;
        }
        if (!is_text_like_login_field(input))
            continue;
        if (has_autocomplete_token(input, u"username"sv) || has_autocomplete_token(input, u"email"sv))
            named_username = input;
        // NB: Without autocomplete, the account's name is the text field right before the first password field.
        if (fields.passwords.is_empty())
            text_before_password = input;
    }
    fields.username = named_username ? named_username : text_before_password;
    return fields;
}

LoginFields login_fields_of(HTMLFormElement& form)
{
    GC::RootVector<GC::Ref<HTMLInputElement>> inputs;
    for (auto const& element : form.get_submittable_elements()) {
        if (auto* input = as_if<HTMLInputElement>(*element))
            inputs.append(*input);
    }
    return login_fields_from(inputs);
}

// The inputs of a subtree as the user sees them, also those inside the shadow trees of custom elements, which many sites
// build their sign-in forms with. The browser's own shadow trees inside form controls hold no fields of the page.
template<typename Callback>
static void for_each_page_input(DOM::Node& root, Callback callback)
{
    root.for_each_shadow_including_inclusive_descendant([&](DOM::Node& node) {
        if (auto* input = as_if<HTMLInputElement>(node)) {
            auto shadow_root = input->containing_shadow_root();
            if (!shadow_root || !shadow_root->is_user_agent_internal())
                callback(*input);
        }
        return TraversalDecision::Continue;
    });
}

LoginFields login_fields_in(DOM::Node& root)
{
    GC::RootVector<GC::Ref<HTMLInputElement>> inputs;
    for_each_page_input(root, [&](auto& input) { inputs.append(input); });
    return login_fields_from(inputs);
}

LoginFields login_fields_around(HTMLInputElement& input)
{
    if (auto* form = input.form())
        return login_fields_of(*form);

    // NB: A field inside a shadow tree has no form outside it, so the fields without a form of the whole document
    //     belong together, shadow trees included.
    GC::RootVector<GC::Ref<HTMLInputElement>> inputs;
    for_each_page_input(input.document(), [&](auto& element) {
        if (!element.form())
            inputs.append(element);
    });
    return login_fields_from(inputs);
}
}
