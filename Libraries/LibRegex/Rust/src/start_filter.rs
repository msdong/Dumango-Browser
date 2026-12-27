/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

//! Which code units a match can have at its first few positions.
//!
//! Most positions of a text start no match, and finding that out by running the matcher there costs far more than
//! looking up the next code units in a table: the matcher tries every alternative, and which instruction comes next is
//! hard to predict for the CPU.

use core::cell::{Cell, OnceCell};

use crate::bytecode::{Instruction, Program, SimpleMatch};
use crate::vm::{ActiveModifiers, Input, match_simple_with_modifiers};

/// How many positions a filter looks at, at most: one per bit of its table's entries.
const MAX_DEPTH: usize = 8;

/// How many code units searches for a pattern look at before it gets a filter, as building one takes a few
/// microseconds.
const CODE_UNITS_BEFORE_BUILD: usize = 512;

/// How many instructions building a filter visits, at most.
const MAX_INSTRUCTIONS_VISITED: usize = 256;

pub(crate) struct StartFilter {
    /// Bit `n` of the entry of a Latin-1 code unit says whether a match can have it at position `n`.
    positions: [u8; 256],
    /// How many positions the filter looks at. No match is shorter.
    depth: usize,
}

impl StartFilter {
    /// The filter of `program`, unless there is nothing to know about the start of its matches.
    fn build(program: &Program) -> Option<Self> {
        // NB: Unicode mode reads code points, which can take two positions.
        if program.unicode {
            return None;
        }
        let modifiers = ActiveModifiers {
            ignore_case: program.ignore_case,
            multiline: program.multiline,
            dot_all: program.dot_all,
        };
        let mut positions = [0u8; 256];
        let mut depth = 0;
        let mut states = vec![0usize];
        let mut visited = 0;
        while depth < MAX_DEPTH {
            let Some(consuming) = consuming_instructions(&program.instructions, &states) else {
                break;
            };
            visited += consuming.len();
            if visited > MAX_INSTRUCTIONS_VISITED {
                break;
            }
            states.clear();
            for pc in consuming {
                let instruction = &program.instructions[pc];
                for code_unit in 0..256u32 {
                    if can_consume(instruction, code_unit, &modifiers) {
                        positions[code_unit as usize] |= 1 << depth;
                    }
                }
                if matches!(instruction, Instruction::GreedyLoop { .. } | Instruction::LazyLoop { .. }) {
                    states.push(pc);
                }
                states.push(pc + 1);
            }
            depth += 1;
        }

        // A filter that lets most code units through at every position would only cost time.
        let is_selective = (0..depth).any(|position| {
            let accepted = positions.iter().filter(|&&entry| entry & (1 << position) != 0);
            accepted.count() < 128
        });
        is_selective.then_some(Self { positions, depth })
    }

    /// The positions at which a match can have `code_unit`.
    #[inline(always)]
    fn positions_of(&self, code_unit: u16) -> u8 {
        self.positions.get(usize::from(code_unit)).copied().unwrap_or(u8::MAX)
    }

    /// Whether a match can start at `pos`. If not, none does.
    #[inline(always)]
    pub(crate) fn can_start_at<I: Input>(&self, input: I, pos: usize) -> bool {
        pos + self.depth <= input.len()
            && (0..self.depth).all(|offset| self.positions_of(input.code_unit(pos + offset)) & (1 << offset) != 0)
    }

    /// The first position from `pos` on at which a match can start.
    #[inline]
    pub(crate) fn next_start<I: Input>(&self, input: I, pos: usize) -> Option<usize> {
        // Bit `n` of `partial` says whether the last `n + 1` code units can be the first ones of a match.
        let complete = 1u8 << (self.depth - 1);
        let mut partial = 0u8;
        for end in pos..input.len() {
            partial = ((partial << 1) | 1) & self.positions_of(input.code_unit(end));
            if partial & complete != 0 {
                return Some(end + 1 - self.depth);
            }
        }
        None
    }
}

/// The filter of a pattern, built once its searches have looked at enough text to be worth it.
#[derive(Default)]
pub(crate) struct LazyStartFilter {
    code_units_searched: Cell<usize>,
    filter: OnceCell<Option<Box<StartFilter>>>,
}

impl LazyStartFilter {
    /// The filter for a search through `code_unit_count` code units, if there is one.
    #[inline]
    pub(crate) fn for_search(&self, program: &Program, code_unit_count: usize) -> Option<&StartFilter> {
        if let Some(filter) = self.filter.get() {
            return filter.as_deref();
        }
        let searched = self.code_units_searched.get().saturating_add(code_unit_count);
        self.code_units_searched.set(searched);
        if searched < CODE_UNITS_BEFORE_BUILD {
            return None;
        }
        self.filter
            .get_or_init(|| StartFilter::build(program).map(Box::new))
            .as_deref()
    }
}

/// The instructions that consume the next code unit of a match that is at one of `states`, or None if the match may be
/// complete there, or if it goes on in a way a filter does not know about.
fn consuming_instructions(instructions: &[Instruction], states: &[usize]) -> Option<Vec<usize>> {
    let mut consuming = Vec::new();
    let mut seen = Vec::new();
    let mut pending = states.to_vec();
    while let Some(pc) = pending.pop() {
        if seen.contains(&pc) {
            continue;
        }
        if seen.len() >= MAX_INSTRUCTIONS_VISITED {
            return None;
        }
        seen.push(pc);
        match instructions.get(pc)? {
            Instruction::Char(_)
            | Instruction::CharNoCase(..)
            | Instruction::AnyChar { .. }
            | Instruction::CharClass { .. }
            | Instruction::BuiltinClass(_)
            | Instruction::UnicodeProperty(_) => consuming.push(pc),
            Instruction::GreedyLoop { min, .. } | Instruction::LazyLoop { min, .. } => {
                consuming.push(pc);
                // NB: A loop that already consumed its minimum is followed by the state after it (see build()).
                if *min == 0 {
                    pending.push(pc + 1);
                }
            }
            Instruction::Jump(target) => pending.push(*target as usize),
            Instruction::Split { prefer, other } => {
                pending.push(*prefer as usize);
                pending.push(*other as usize);
            }
            // NB: Assertions only make fewer matches possible, so a filter may ignore them.
            Instruction::LookStart { end, .. } => pending.push(*end as usize),
            Instruction::RepeatCheck { body, .. } => {
                pending.push(*body as usize);
                pending.push(pc + 1);
            }
            Instruction::Save(_)
            | Instruction::ClearRegister(_)
            | Instruction::AssertStart { .. }
            | Instruction::AssertEnd { .. }
            | Instruction::AssertWordBoundary
            | Instruction::AssertNonWordBoundary
            | Instruction::RepeatStart { .. }
            | Instruction::ProgressCheck { .. }
            | Instruction::Nop => pending.push(pc + 1),
            Instruction::Fail => {}
            Instruction::Match
            | Instruction::LookEnd
            | Instruction::Backref(_)
            | Instruction::BackrefNamed(_)
            | Instruction::PushModifiers { .. }
            | Instruction::PopModifiers
            | Instruction::StringPropertyMatch { .. } => return None,
        }
    }
    Some(consuming)
}

/// Whether `instruction`, one of consuming_instructions(), consumes `code_unit` as the matcher runs it outside of
/// Unicode mode.
fn can_consume(instruction: &Instruction, code_unit: u32, modifiers: &ActiveModifiers) -> bool {
    let matcher = match instruction {
        Instruction::GreedyLoop { matcher, .. } | Instruction::LazyLoop { matcher, .. } => {
            return match_simple_with_modifiers(matcher, code_unit, modifiers);
        }
        Instruction::Char(character) => SimpleMatch::Char(*character),
        Instruction::CharNoCase(lower, upper) => SimpleMatch::CharNoCase(*lower, *upper),
        Instruction::AnyChar { dot_all } => SimpleMatch::AnyChar { dot_all: *dot_all },
        Instruction::BuiltinClass(class) => SimpleMatch::BuiltinClass(*class),
        Instruction::CharClass { ranges, negated } => {
            return crate::vm::match_char_class(code_unit, ranges, modifiers.ignore_case, false, false) != *negated;
        }
        Instruction::UnicodeProperty(data) => return data.matches_resolved(code_unit) != data.negated,
        _ => unreachable!("only consuming instructions are asked"),
    };
    match_simple_with_modifiers(&matcher, code_unit, modifiers)
}
