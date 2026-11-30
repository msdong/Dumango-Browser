/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/ByteString.h>
#include <AK/Error.h>
#include <AK/String.h>
#include <AK/StringView.h>

namespace Ladybird {

// The entry that starts an installed web app from the system's application menu. On Linux it is a desktop entry in
// the user's applications folder; Windows gets a Start menu entry once the browser can make shortcuts there.
ErrorOr<void> create_web_app_launcher(StringView id, StringView name, ByteString const& icon_path);
void remove_web_app_launcher(StringView id);

// What a desktop entry's Exec key holds for the arguments, quoted and escaped as the specification says.
ByteString desktop_entry_exec_argument(StringView);

}
