/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

//! The fast path of CopyDataProperties for object spread (`{ x, ...source }`) and rest (`{ x, ...rest } = source`)
//! between ordinary objects: which slot each value goes to only depends on the shapes of the two objects, so the shape
//! of the source keeps that for the last few shapes of targets.

use std::ops::ControlFlow;
use std::rc::Rc;

use crate::gc::visitor::{Trace, Visitor};
use crate::interpreter::vm::Vm;
use crate::layout::cell::Gc;
use crate::runtime::object::{IndexedStorageKind, MAX_TRANSITIONS_BEFORE_CONVERTING_TO_DICTIONARY, Object};
use crate::runtime::property_attributes::DEFAULT_ATTRIBUTES;
use crate::runtime::property_key::PropertyKey;
use crate::runtime::shape::Shape;

#[derive(Clone, Copy)]
struct CopiedSlot {
    source: u32,
    target: u32,
}

/// How to copy the enumerable own properties of objects of one shape onto objects of another one.
pub struct DataPropertyCopy {
    target_shape: Gc<Shape>,
    /// The shape the target has afterwards.
    result_shape: Gc<Shape>,
    /// In the order of the source's properties.
    slots: Box<[CopiedSlot]>,
}

// SAFETY: The shapes are the only cells a copy reaches.
unsafe impl Trace for DataPropertyCopy {
    fn trace(&self, visitor: &mut Visitor) {
        visitor.visit(self.target_shape);
        visitor.visit(self.result_shape);
    }
}

/// The copies that the shape of a source keeps: those onto the shapes of targets it was copied to last.
#[derive(Default)]
pub struct DataPropertyCopies {
    copies: Vec<Rc<DataPropertyCopy>>,
    next_to_replace: usize,
}

impl DataPropertyCopies {
    const MAX_COUNT: usize = 4;

    pub fn find(&self, target_shape: Gc<Shape>) -> Option<Rc<DataPropertyCopy>> {
        self.copies
            .iter()
            .find(|copy| copy.target_shape == target_shape)
            .cloned()
    }

    pub fn remember(&mut self, copy: Rc<DataPropertyCopy>) {
        if self.copies.len() < Self::MAX_COUNT {
            self.copies.push(copy);
            return;
        }
        self.copies[self.next_to_replace] = copy;
        self.next_to_replace = (self.next_to_replace + 1) % Self::MAX_COUNT;
    }
}

// SAFETY: Visits every copy.
unsafe impl Trace for DataPropertyCopies {
    fn trace(&self, visitor: &mut Visitor) {
        for copy in &self.copies {
            copy.trace(visitor);
        }
    }
}

impl DataPropertyCopy {
    /// Returns nothing if defining the properties takes more than adding data properties and replacing the values of
    /// those with the default attributes.
    fn create(
        vm: &Vm,
        source_shape: Gc<Shape>,
        target_shape: Gc<Shape>,
        is_excluded_key: impl Fn(&PropertyKey) -> bool,
    ) -> Option<Self> {
        // NB: Transitions allocate, which must not happen while the properties of the source are borrowed.
        #[cfg_attr(
            ladybird_gc_lints,
            expect(
                gc_container_on_stack,
                reason = "the keys are those of `source_shape`, which keeps their symbols alive"
            )
        )]
        let mut properties = Vec::with_capacity(source_shape.property_count() as usize);
        source_shape.for_each_property_in_insertion_order(|property_key, metadata| {
            if metadata.attributes.is_enumerable() && !is_excluded_key(property_key) {
                properties.push((property_key.clone(), metadata.offset));
            }
            ControlFlow::Continue(())
        });

        let mut result_shape = target_shape;
        let mut slots = Vec::with_capacity(properties.len());
        for (property_key, source) in &properties {
            let target = match result_shape.lookup(property_key) {
                // NB: Accessors are never writable, so this is a data property.
                Some(metadata) if metadata.attributes == DEFAULT_ATTRIBUTES => metadata.offset,
                Some(_) => return None,
                None => {
                    if result_shape.property_count() >= MAX_TRANSITIONS_BEFORE_CONVERTING_TO_DICTIONARY {
                        return None;
                    }
                    result_shape = result_shape.create_put_transition(vm, property_key, DEFAULT_ATTRIBUTES);
                    result_shape.property_count() - 1
                }
            };
            slots.push(CopiedSlot {
                source: *source,
                target,
            });
        }
        Some(Self {
            target_shape,
            result_shape,
            slots: slots.into_boxed_slice(),
        })
    }

    /// Copies the properties, unless one is an accessor, whose getter has to run. Returns whether it did.
    fn apply(&self, vm: &Vm, source: &Object, target: &Object) -> bool {
        if self
            .slots
            .iter()
            .any(|slot| source.get_direct(slot.source).is_accessor())
        {
            return false;
        }
        let target_property_count = self.target_shape.property_count();
        if self.result_shape != self.target_shape {
            // NB: The object leaves its shape without a transition away from it.
            self.target_shape.mark_unstable(vm);
            target.unsafe_set_shape(self.result_shape);
        }
        for slot in &self.slots {
            let value = source.get_direct(slot.source);
            if slot.target < target_property_count {
                target.replace_direct(vm, slot.target, value);
            } else {
                target.initialize_direct(slot.target, value);
            }
        }
        true
    }
}

/// Whether the own properties of `object` are exactly those of its shape, which other objects share.
fn has_only_properties_of_a_shared_shape(object: &Object) -> bool {
    let shape = object.shape();
    object.own_property_keys_are_those_of_its_shape()
        && object.indexed_storage_kind() == IndexedStorageKind::None
        && object.eligible_for_own_property_enumeration_fast_path()
        && !object.has_intrinsic_accessors()
        && !object.may_interfere_with_indexed_property_access()
        && !object.has_global_object_flag()
        && !shape.is_dictionary()
}

/// CopyDataProperties ( target, source, excludedKeys ) for objects whose shapes say it all. Returns false, having done
/// nothing that can be observed, for others.
pub fn copy_data_properties_by_shape(
    vm: &Vm,
    source: &Object,
    target: &Object,
    excludes_keys: bool,
    is_excluded_key: impl Fn(&PropertyKey) -> bool,
) -> bool {
    let (source_shape, target_shape) = (source.shape(), target.shape());
    if core::ptr::eq(source, target)
        || !has_only_properties_of_a_shared_shape(source)
        || !has_only_properties_of_a_shared_shape(target)
        || !target.is_plain_ordinary_object()
        || target.requires_slow_add_own_property()
        || target_shape.is_prototype_shape()
        || target_shape.is_non_extensible()
        // NB: The shape of a source must not keep the shapes of another realm alive.
        || source_shape.realm() != target_shape.realm()
    {
        return false;
    }
    if excludes_keys {
        return DataPropertyCopy::create(vm, source_shape, target_shape, is_excluded_key)
            .is_some_and(|copy| copy.apply(vm, source, target));
    }
    if let Some(copy) = source_shape.cached_data_property_copy(target_shape) {
        return copy.apply(vm, source, target);
    }
    let Some(copy) = DataPropertyCopy::create(vm, source_shape, target_shape, is_excluded_key) else {
        return false;
    };
    let copy = Rc::new(copy);
    source_shape.cache_data_property_copy(vm, copy.clone());
    copy.apply(vm, source, target)
}
