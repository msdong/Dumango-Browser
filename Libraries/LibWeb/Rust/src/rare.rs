/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

//! Values most of their many holders have the default of.

use std::ops::{Deref, DerefMut};
use std::sync::Arc;

/// A type whose default value every holder of a [`Rare`] one without a value of its own reads.
pub(crate) trait RareValue: Clone + Default + PartialEq + 'static {
    fn shared_default() -> &'static Self;
}

/// Makes a type the value of a [`Rare`].
macro_rules! rare_value {
    ($type:ty) => {
        impl crate::rare::RareValue for $type {
            fn shared_default() -> &'static Self {
                static DEFAULT: std::sync::LazyLock<$type> = std::sync::LazyLock::new(Default::default);
                &DEFAULT
            }
        }
    };
}
pub(crate) use rare_value;

/// A value that is the default in most of its holders, which then take no more than a pointer for it. Copies share the
/// value until one of them is written.
///
/// Writing through [`DerefMut`] gives the holder a value of its own, so a writer that may store what is there already
/// should compare first.
pub(crate) struct Rare<T: RareValue>(Option<Arc<T>>);

impl<T: RareValue> Rare<T> {
    /// Whether the holder has no value of its own. One it was given through [`DerefMut`] may be the default all the same.
    pub(crate) fn is_default(&self) -> bool {
        self.0.is_none()
    }

    pub(crate) fn new(value: T) -> Self {
        Self((value != *T::shared_default()).then(|| Arc::new(value)))
    }
}

impl<T: RareValue> Default for Rare<T> {
    fn default() -> Self {
        Self(None)
    }
}

impl<T: RareValue> Clone for Rare<T> {
    fn clone(&self) -> Self {
        Self(self.0.clone())
    }
}

impl<T: RareValue> Deref for Rare<T> {
    type Target = T;

    fn deref(&self) -> &T {
        self.0.as_deref().unwrap_or_else(|| T::shared_default())
    }
}

impl<T: RareValue> DerefMut for Rare<T> {
    fn deref_mut(&mut self) -> &mut T {
        Arc::make_mut(self.0.get_or_insert_default())
    }
}

impl<T: RareValue> PartialEq for Rare<T> {
    fn eq(&self, other: &Self) -> bool {
        match (&self.0, &other.0) {
            (None, None) => true,
            (Some(a), Some(b)) if Arc::ptr_eq(a, b) => true,
            _ => **self == **other,
        }
    }
}

impl<T: RareValue + Eq> Eq for Rare<T> {}

impl<T: RareValue + std::fmt::Debug> std::fmt::Debug for Rare<T> {
    fn fmt(&self, formatter: &mut std::fmt::Formatter<'_>) -> std::fmt::Result {
        (**self).fmt(formatter)
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[derive(Clone, Debug, Default, PartialEq)]
    struct Value(u32);
    rare_value!(Value);

    #[test]
    fn only_a_value_other_than_the_default_takes_memory() {
        assert!(Rare::new(Value(0)).0.is_none());
        assert_eq!(*Rare::new(Value(0)), Value(0));
        assert_eq!(*Rare::new(Value(3)), Value(3));
    }

    #[test]
    fn writing_a_copy_leaves_the_other_as_it_was() {
        let original = Rare::new(Value(3));
        let mut copy = original.clone();
        assert!(copy == original);
        *copy = Value(4);
        assert_eq!((*original).clone(), Value(3));
        *copy = Value(0);
        assert!(copy == Rare::default());
    }
}
