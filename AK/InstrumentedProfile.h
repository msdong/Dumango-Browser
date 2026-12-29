/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

// Only instrumented builds for profile-guided optimization (LADYBIRD_RUST_PGO=GENERATE) have these functions.
namespace AK {

// Adds a function that writes the profile of the Rust code of one library or executable.
void add_instrumented_profile_writer(int (*)());

// Calls these functions, for a process that ends without exit().
void write_instrumented_profiles();

}
