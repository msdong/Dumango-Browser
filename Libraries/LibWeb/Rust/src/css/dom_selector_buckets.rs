/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

//! The selectors of a long list, by a name their subject requires, for the DOM query APIs.
//!
//! An element can only match a selector whose subject compound names an id, a class or a lowercase tag name if it has
//! that id, class or local name, and one whose subject only names an attribute if it carries that. Looking up the
//! element's names in tables of such selectors leaves only those worth matching, where a list of hundreds, like the
//! detectors of the cookie banner rules, would otherwise try every one on every element.

use smallvec::SmallVec;

use super::dom_selector_matching::names_a_filtered_attribute;
use super::selector::SelectorRef;
use super::selector::SimpleSelector;
use super::style::fast_hash::FastMap as HashMap;

/// Fewer selectors than this are matched one after another, which costs less than looking them up.
const MIN_SELECTORS_TO_BUCKET: usize = 8;

type Indices = SmallVec<[u32; 2]>;

#[derive(Default)]
pub(super) struct SubjectBuckets {
    by_id: HashMap<usize, Indices>,
    by_class: HashMap<usize, Indices>,
    by_attribute: HashMap<usize, Indices>,
    by_local_name: HashMap<usize, Indices>,
    /// The selectors whose subject requires none of those names.
    rest: Vec<u32>,
}

/// The names of an element that the buckets are looked up by, all raw identities, zero for none.
pub(super) struct ElementNames<'a> {
    pub local_name: usize,
    pub id: usize,
    pub classes: &'a [usize],
    /// Of the attribute names the selectors compare, those the element carries. None where they are not all known.
    pub attributes: Option<&'a [usize]>,
}

enum SubjectKey {
    Id(usize),
    Class(usize),
    Attribute(usize),
    LocalName(usize),
    None,
}

/// The most selective name the subject compound of `selector` requires: an id before a class before an attribute before
/// a tag name.
fn subject_key(selector: &SelectorRef, raw_of: &impl Fn(super::style::index::StyleAtomID) -> usize) -> SubjectKey {
    let mut class = None;
    let mut attribute_name = None;
    let mut local_name = None;
    for simple in selector.view().first_compound().simple_selectors.iter() {
        match simple {
            SimpleSelector::Id(name) => {
                let raw = raw_of(name.name);
                if raw != 0 {
                    return SubjectKey::Id(raw);
                }
            }
            SimpleSelector::Class(name) if class.is_none() => {
                let raw = raw_of(name.name);
                if raw != 0 {
                    class = Some(raw);
                }
            }
            SimpleSelector::Attribute(attribute)
                if attribute_name.is_none() && names_a_filtered_attribute(&attribute) =>
            {
                let raw = raw_of(attribute.qualified_name.name);
                if raw != 0 {
                    attribute_name = Some(raw);
                }
            }
            // NB: As in the walk of a query, a tag name compares with the element's local name as it is only where it
            //     is written in lowercase.
            SimpleSelector::TagName(name) if name.name_is_ascii_lowercase && local_name.is_none() => {
                let raw = raw_of(name.name);
                if raw != 0 {
                    local_name = Some(raw);
                }
            }
            _ => {}
        }
    }
    match (class, attribute_name, local_name) {
        (Some(class), _, _) => SubjectKey::Class(class),
        (None, Some(attribute_name), _) => SubjectKey::Attribute(attribute_name),
        (None, None, Some(local_name)) => SubjectKey::LocalName(local_name),
        (None, None, None) => SubjectKey::None,
    }
}

impl SubjectBuckets {
    /// Whether any selector is found by an attribute, so that the element's are worth reading.
    pub(super) fn asks_for_attributes(&self) -> bool {
        !self.by_attribute.is_empty()
    }

    /// The buckets of a list long enough to gain from them.
    pub(super) fn of(
        selectors: &[SelectorRef],
        raw_of: impl Fn(super::style::index::StyleAtomID) -> usize,
    ) -> Option<Self> {
        if selectors.len() < MIN_SELECTORS_TO_BUCKET {
            return None;
        }
        let mut buckets = Self::default();
        for (index, selector) in selectors.iter().enumerate() {
            let index = index as u32;
            match subject_key(selector, &raw_of) {
                SubjectKey::Id(raw) => buckets.by_id.entry(raw).or_default().push(index),
                SubjectKey::Class(raw) => buckets.by_class.entry(raw).or_default().push(index),
                SubjectKey::Attribute(raw) => buckets.by_attribute.entry(raw).or_default().push(index),
                SubjectKey::LocalName(raw) => buckets.by_local_name.entry(raw).or_default().push(index),
                SubjectKey::None => buckets.rest.push(index),
            }
        }
        Some(buckets)
    }

    /// Calls `matches` with the index of each selector the element may match, until it answers true. Each index comes
    /// once at most: a selector is in one bucket, and an element has an id, a local name and distinct classes and
    /// attribute names.
    pub(super) fn any_candidate(&self, element: ElementNames<'_>, mut matches: impl FnMut(usize) -> bool) -> bool {
        let mut try_all = |indices: &[u32]| indices.iter().any(|&index| matches(index as usize));
        if try_all(&self.rest) {
            return true;
        }
        if element.id != 0
            && let Some(indices) = self.by_id.get(&element.id)
            && try_all(indices)
        {
            return true;
        }
        if element.local_name != 0
            && let Some(indices) = self.by_local_name.get(&element.local_name)
            && try_all(indices)
        {
            return true;
        }
        if !self.by_attribute.is_empty() {
            match element.attributes {
                Some(attributes) => {
                    for (position, attribute) in attributes.iter().enumerate() {
                        // NB: Attributes of two namespaces can have the same local name.
                        if !attributes[..position].contains(attribute)
                            && let Some(indices) = self.by_attribute.get(attribute)
                            && try_all(indices)
                        {
                            return true;
                        }
                    }
                }
                None => {
                    if self.by_attribute.values().any(|indices| try_all(indices)) {
                        return true;
                    }
                }
            }
        }
        if !self.by_class.is_empty() {
            let mut seen = SmallVec::<[usize; 8]>::new();
            for &class in element.classes {
                // NB: A class attribute can name a class twice.
                if class == 0 || seen.contains(&class) {
                    continue;
                }
                seen.push(class);
                if let Some(indices) = self.by_class.get(&class)
                    && try_all(indices)
                {
                    return true;
                }
            }
        }
        false
    }
}
