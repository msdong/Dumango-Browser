/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

//! The parts of Scheduling/Scheduler.idl that the interfaces implemented in Rust use. Scheduler itself is
//! implemented in C++ (LibWeb/Scheduling/Scheduler.cpp).

/// https://wicg.github.io/scheduling-apis/#enumdef-taskpriority
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub(crate) enum TaskPriority {
    UserBlocking,
    UserVisible,
    Background,
}

impl TaskPriority {
    /// The value of the priority as LibWeb's C++ code passes it: 0, 1 and 2 from the highest priority to the lowest.
    pub(crate) fn to_abi(self) -> u8 {
        match self {
            Self::UserBlocking => 0,
            Self::UserVisible => 1,
            Self::Background => 2,
        }
    }
}
