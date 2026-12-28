/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <mimalloc.h>

namespace AK::Detail {

// Gives the memory inside the free blocks of a heap back to the system. The blocks stay free, and their memory comes
// back filled with zeros when they are used. Only the thread that owns the heap may call this.
void discard_free_blocks(mi_heap_t*);

}
