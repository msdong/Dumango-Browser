/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

//! CSSViewTransitionRule, https://drafts.csswg.org/css-view-transitions-2/#cssviewtransitionrule

use super::css_rule::CSSRule;
use super::css_rule::RuleText;
use super::css_rule::impl_rule_wrappable;
use crate::bindings::interface::{Inherits, Ref, allocate};
use crate::bindings::{CallContext, WebIdlResult};
use ak::Utf16String;
use libjs_rust::api::{Trace, Vm};
use libweb_rust::NativeRule;
use std::rc::Rc;

/// The index of `view-transition` among the at-rules of Descriptors.json.
const VIEW_TRANSITION_AT_RULE: u8 = 5;

#[derive(Trace)]
#[gc(crate = libjs_rust)]
pub(crate) struct CSSViewTransitionRule {
    rule: CSSRule,
}

impl_rule_wrappable!(CSSViewTransitionRule);

impl Inherits<CSSRule> for CSSViewTransitionRule {
    fn parent(&self) -> &CSSRule {
        &self.rule
    }
}

impl CSSViewTransitionRule {
    pub(crate) fn create(vm: &Vm, native_rule: Rc<NativeRule>) -> Ref<Self> {
        allocate(vm, |_| Self {
            rule: CSSRule::new(native_rule),
        })
    }

    pub(crate) fn rule(&self) -> &CSSRule {
        &self.rule
    }

    fn descriptor(&self, name: &str) -> Option<Utf16String> {
        self.rule.native_rule().descriptor_text(VIEW_TRANSITION_AT_RULE, name)
    }

    // https://drafts.csswg.org/css-view-transitions-2/#dom-cssviewtransitionrule-navigation
    pub(crate) fn navigation(&self, _: &mut CallContext) -> WebIdlResult<Utf16String> {
        Ok(self.descriptor("navigation").unwrap_or_default())
    }

    // https://drafts.csswg.org/css-view-transitions-2/#dom-cssviewtransitionrule-types
    pub(crate) fn types(&self, _: &mut CallContext) -> WebIdlResult<Vec<Utf16String>> {
        let Some(types) = self.descriptor("types") else {
            return Ok(Vec::new());
        };
        let units = types.to_utf16();
        let text = String::from_utf16_lossy(&units);
        if text.eq_ignore_ascii_case("none") {
            return Ok(Vec::new());
        }
        Ok(text.split_ascii_whitespace().map(Utf16String::from_utf8).collect())
    }

    pub(crate) fn serialized(&self, _: &Vm) -> Utf16String {
        // AD-HOC: There is no spec for serializing CSSViewTransitionRule. This matches other browsers.
        let mut text = RuleText::new("@view-transition {");
        for name in ["navigation", "types"] {
            if let Some(value) = self.descriptor(name) {
                text.push_str(" ");
                text.push_str(name);
                text.push_str(": ");
                text.push(&value);
                text.push_str(";");
            }
        }
        text.push_str(" }");
        text.finish()
    }
}
