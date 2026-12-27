/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

//! `CheckNumber` and `BoxFloat64`, whose code in the block only handles
//! doubles that are surely no int32. All other numbers are handled out of
//! line.

use crate::asm::Condition;
use crate::asm::DoubleCondition;
use crate::asm::Fpr;
use crate::asm::Gpr;
use crate::asm::Label;
use crate::asm::PortableMacroAssembler;
use crate::codegen::Codegen;
use crate::ir::NodeId;
use crate::ir::value;

/// The mantissa bits that are 0 in every double with the value of an int32,
/// which has at most 31 significant bits (and -2^31 has one).
const LOW_MANTISSA_BITS: u32 = (1 << 22) - 1;

/// The bits of every value but doubles, without the sign and shifted up by
/// one, are at least this. Those of the canonical NaN are below.
const TWICE_LOWEST_TAGGED: u64 = value::tagged(value::BASE_TAG + 1) << 1;

/// The out of line part of a conversion between a tagged value and a double.
pub(super) struct DeferredNumber {
    node: NodeId,
    entry: Label,
    resume: Label,
    kind: DeferredNumberKind,
}

enum DeferredNumberKind {
    /// Converts a tagged int32, and exits for values that are no numbers.
    Unbox { output: Fpr, input: Gpr, exit: Label },
    /// Boxes any double.
    Box { output: Gpr, input: Fpr },
}

impl<M: PortableMacroAssembler> Codegen<'_, '_, M> {
    fn defer_number(&mut self, node: NodeId, kind: DeferredNumberKind) -> (Label, Label) {
        let (entry, resume) = (self.masm.new_label(), self.masm.new_label());
        self.deferred_numbers.push(DeferredNumber {
            node,
            entry,
            resume,
            kind,
        });
        (entry, resume)
    }

    /// `CheckNumber`: the double of a tagged number, which exits for other
    /// values.
    pub(super) fn emit_check_number(&mut self, node: NodeId) {
        let exit = self.exit_site(node);
        let (input, output, scratch) = (self.input(node, 0), self.float_output(node), self.pinned.scratch);
        let (entry, resume) = self.defer_number(node, DeferredNumberKind::Unbox { output, input, exit });
        self.masm.add64(scratch, input, input);
        self.masm.branch64_imm(
            Condition::AboveOrEqual,
            scratch,
            TWICE_LOWEST_TAGGED.cast_signed(),
            entry,
        );
        self.masm.move_gpr_to_double(output, input);
        self.masm.bind(resume);
    }

    /// `BoxFloat64`: the tagged number of a double.
    pub(super) fn emit_box_float64(&mut self, node: NodeId) {
        let (input, output) = (self.float_input(node, 0), self.output(node));
        let (entry, resume) = self.defer_number(node, DeferredNumberKind::Box { output, input });
        self.masm.move_double_to_gpr(output, input);
        self.masm
            .branch_test32(Condition::Zero, output, LOW_MANTISSA_BITS, entry);
        // NB: A NaN with other bits than the canonical one could look like any other value.
        self.masm.branch_double(DoubleCondition::Unordered, input, input, entry);
        self.masm.bind(resume);
    }

    pub(super) fn emit_deferred_numbers(&mut self) {
        for number in self.deferred_numbers.take() {
            self.annotate(super::CodeAnnotation::Deferred(number.node));
            self.masm.bind(number.entry);
            match number.kind {
                DeferredNumberKind::Unbox { output, input, exit } => {
                    self.branch_on_tag(Condition::NotEqual, input, value::INT32_TAG, self.pinned.scratch, exit);
                    self.masm.convert_int32_to_double(output, input);
                }
                DeferredNumberKind::Box { output, input } => self.box_number(output, input),
            }
            self.masm.jump(number.resume);
        }
    }
}
