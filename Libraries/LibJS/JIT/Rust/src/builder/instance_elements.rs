/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

//! Fields and private methods of `this` in inlined constructs.
//!
//! The bytecode of a base class constructor starts with
//! `InitializeInstanceElements`. Where all fields have literal values,
//! `construct_this()` allocates `this` with them. Otherwise the code here
//! adds the elements one by one, each with the shape it always led to, and
//! inlines the initializers of the fields. The operands of the instruction
//! say which element is next (see its handler in `interpreter.flap`), so that
//! exits continue there: those of an inlined initializer return its value to
//! the interpreter after the instruction, where another
//! `InitializeInstanceElements` defines the field and the rest.

use super::{Flow, GraphBuilder};
use crate::CompileFailure;
use crate::bytecode::{Instruction, OpCode, Operand, THIS_VALUE_REGISTER};
use crate::code::ExitKind;
use crate::ir::{NodeId, Op, ShapeCheck, value};
use crate::snapshot::{CellId, InstanceElementStep, InstanceElementValue};

impl GraphBuilder<'_, '_> {
    /// Builds `InitializeInstanceElements`.
    pub(super) fn build_instance_elements(
        &mut self,
        instruction: &Instruction,
        state: Operand,
        field_value: Operand,
    ) -> Result<Flow, CompileFailure> {
        let state_value = self.read(state)?;
        match self.graph.constant_value(state_value) {
            // NB: The instruction before initialized them all.
            Some(value::UNDEFINED) => return Ok(Flow::Continue),
            Some(value::EMPTY) => {
                if let Some(flow) = self.add_instance_elements(state, field_value)? {
                    return Ok(flow);
                }
            }
            _ => {}
        }
        let flow = self.build_by_handling(instruction)?;
        if matches!(flow, Flow::Continue) {
            // NB: Where the slow path continues, it initialized all elements.
            self.set_instance_element_state(state, value::UNDEFINED, field_value)?;
        }
        Ok(flow)
    }

    /// Notes in the operands of the instruction which element is next, whose
    /// initializer did not run yet, for the exits from here on.
    fn set_instance_element_state(
        &mut self,
        state: Operand,
        next: u64,
        field_value: Operand,
    ) -> Result<(), CompileFailure> {
        let next = self.constant(next);
        self.write(state, next)?;
        let empty = self.constant(value::EMPTY);
        self.write(field_value, empty)?;
        self.function.eager_frame_state = None;
        Ok(())
    }

    /// Adds the instance elements to `this` of an inlined construct that
    /// allocated it in the graph, as `ExecutableSnapshot::instance_element_steps`
    /// says. Returns `None` if the slow path has to add those from the one
    /// the operands say on.
    fn add_instance_elements(&mut self, state: Operand, field_value: Operand) -> Result<Option<Flow>, CompileFailure> {
        let Some(call) = self.function.inline.as_ref() else {
            return Ok(None);
        };
        let Some(steps) = self.function.executable.instance_element_steps else {
            return Ok(None);
        };
        if !call.construct || call.derived_construct.is_some() || !self.may_speculate(ExitKind::BadShape) {
            return Ok(None);
        }
        let this = call.this;
        let steps = &self.snapshot[steps];
        let allocation = self.graph.unrefined(this);
        let Op::AllocateObject {
            shape: allocated_shape,
            property_count,
            reserve,
        } = self.graph.node(allocation).op
        else {
            return Ok(None);
        };
        let added_count = steps.iter().map(|step| step.property_offset + 1).max().unwrap_or(0);
        let reserve = reserve.max(added_count);
        if self
            .runtime
            .object_allocation
            .size_class_for(self.snapshot, reserve)
            .is_none()
        {
            return Ok(None);
        }
        self.graph.nodes[allocation.index()].op = Op::AllocateObject {
            shape: allocated_shape,
            property_count,
            reserve,
        };

        // NB: Exits of inlined initializers need the second instruction.
        let next_instruction = self.function.instructions.get(self.function.instruction_index + 1);
        let may_inline_initializers =
            next_instruction.is_some_and(|next| next.instruction.opcode() == OpCode::InitializeInstanceElements);

        // 7.3.34 InitializeInstanceElements ( O, constructor ), https://tc39.es/ecma262/#sec-initializeinstanceelements
        // 2. For each PrivateElement method of methods, do
        // 4. For each element fieldRecord of fields, do
        let mut expected_shape = allocated_shape;
        for (index, step) in (0i32..).zip(steps.iter()) {
            self.set_instance_element_state(state, value::int32(index), field_value)?;
            let value = match step.value {
                InstanceElementValue::Known { bits, cell } => {
                    if let Some(cell) = cell {
                        self.embed(cell);
                    }
                    self.constant(bits)
                }
                // 7.3.33 DefineField ( receiver, fieldRecord ), https://tc39.es/ecma262/#sec-definefield
                // 3.a. Let initValue be ? Call(initializer, receiver).
                InstanceElementValue::Initializer(initializer) => {
                    if !may_inline_initializers {
                        return Ok(None);
                    }
                    let this_register = Operand::from_raw(THIS_VALUE_REGISTER);
                    let flow = self.try_inline_getter_call(initializer, None, this_register, field_value)?;
                    self.function.eager_frame_state = None;
                    match flow {
                        Some(Flow::Continue) => self.read(field_value)?,
                        Some(flow) => return Ok(Some(flow)),
                        None => return Ok(None),
                    }
                }
            };
            self.add_instance_element(this, expected_shape, step, value);
            expected_shape = step.shape;
        }
        // NB: The snapshot leaves out what follows a field whose initializer it does not have.
        if steps.len() < self.function.executable.instance_element_count as usize {
            let next = i32::try_from(steps.len()).expect("the element count fits in i32");
            self.set_instance_element_state(state, value::int32(next), field_value)?;
            return Ok(None);
        }
        self.set_instance_element_state(state, value::UNDEFINED, field_value)?;
        Ok(Some(Flow::Continue))
    }

    /// Adds the private method or field of `step` with `value` to `this`,
    /// which must have the shape `expected_shape`.
    fn add_instance_element(
        &mut self,
        this: NodeId,
        expected_shape: CellId,
        step: &InstanceElementStep,
        value: NodeId,
    ) {
        // NB: An initializer may have changed `this`.
        let this = if self.fresh_shape(this) == Some(expected_shape) {
            this
        } else {
            self.check_shapes(
                this,
                &[ShapeCheck {
                    shape: expected_shape,
                    dictionary_generation: None,
                }],
            )
        };
        // NB: The shape tells that the object does not have the element yet and allows the addition, which gives it
        //     the next shape. HostEnsureCanAddPrivateElement succeeds for plain objects.
        self.embed(step.shape);
        let address = self.cell_address(this);
        self.emit(
            Op::AddNamed {
                offset: step.property_offset,
                shape: step.shape,
                property_count: step.property_offset + 1,
            },
            &[this, value, address],
            None,
        );
    }
}
