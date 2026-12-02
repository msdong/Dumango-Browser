/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/String.h>
#include <LibWeb/Export.h>
#include <LibWeb/Forward.h>

namespace Web {

// The rules that "Element blockieren" offers for a node the user clicked in a page, as a JSON array of
// { node, host, selector, background, matches, width, height }, from the element itself out to the areas around it.
// A node in a frame stands for the frame element in the page, whose rules apply to the page alone.
WEB_API String element_blocking_candidates(DOM::Node& hit, DOM::Document& top_level_document);

}
