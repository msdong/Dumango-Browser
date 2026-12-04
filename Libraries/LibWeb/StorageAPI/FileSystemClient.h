/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <LibWeb/Export.h>

namespace Web::StorageAPI {

// Whether a script of this process, on any thread, held a lock on a file of the origin private file system.
WEB_API bool process_has_used_file_system_locks();

}
