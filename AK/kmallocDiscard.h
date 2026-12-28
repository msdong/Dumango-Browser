/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <mimalloc.h>

namespace AK::Detail {

// Gives the system pages of a heap that hold nothing but free blocks back to the system. The blocks stay free. Only the
// thread that owns the heap may call this, after collecting it.
void discard_free_blocks(mi_heap_t*);

}
