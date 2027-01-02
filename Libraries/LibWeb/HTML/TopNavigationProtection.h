/*
 * Copyright (c) 2027-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <LibURL/Forward.h>
#include <LibWeb/Forward.h>

namespace Web::HTML {

// Whether sourceDocument may take the page it is embedded in to url. A frame of another site the user never touched,
// such as an advertisement, must not replace the page around it, which the user trusts.
// The HTML standard has no such rule yet, but the other browsers all do: https://github.com/whatwg/html/issues/8013
bool may_navigate_its_top_level_page(DOM::Document const& source_document, Navigable const& source, Navigable const& target, URL::URL const&);

}
