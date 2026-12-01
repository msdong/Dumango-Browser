/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#[cfg(feature = "allocator")]
extern crate ladybird_allocator;

#[path = "../../../../RustDemangle.rs"]
mod rust_demangle;

#[path = "../../../../RustPanic.rs"]
mod rust_panic;

use crate::rust_panic::abort_on_panic;
use std::collections::HashMap;
use std::collections::HashSet;

#[repr(C)]
pub struct ContentBlockerString {
    data: *mut u8,
    length: usize,
}

pub struct ContentBlockerEngine {
    engine: adblock::engine::Engine,
    generic_selector_list_rules: GenericSelectorListRules,
}

#[derive(Default)]
struct GenericSelectorListRules {
    always_needed: HashSet<String>,
    by_class: HashMap<String, Vec<String>>,
    by_id: HashMap<String, Vec<String>>,
}

enum SelectorKey {
    Class(String),
    Id(String),
}

/// The bytes as a string, or none where they are not UTF-8.
fn as_str(bytes: ak::Span<'_, u8>) -> Option<&str> {
    std::str::from_utf8(bytes.as_slice()).ok()
}

fn string_to_ffi(string: String) -> ContentBlockerString {
    if string.is_empty() {
        return ContentBlockerString {
            data: std::ptr::null_mut(),
            length: 0,
        };
    }

    let bytes = Box::leak(string.into_bytes().into_boxed_slice());
    let data = bytes.as_mut_ptr();
    let length = bytes.len();

    ContentBlockerString { data, length }
}

fn for_each_selector_list_item(selector: &str, mut callback: impl FnMut(&str)) {
    let mut start = 0;
    let mut parenthesis_depth: u32 = 0;
    let mut bracket_depth: u32 = 0;
    let mut quote = None;
    let mut escaped = false;

    for (index, character) in selector.char_indices() {
        if escaped {
            escaped = false;
            continue;
        }

        if character == '\\' {
            escaped = true;
            continue;
        }

        if let Some(quote_character) = quote {
            if character == quote_character {
                quote = None;
            }
            continue;
        }

        match character {
            '"' | '\'' => quote = Some(character),
            '(' => parenthesis_depth += 1,
            ')' => parenthesis_depth = parenthesis_depth.saturating_sub(1),
            '[' => bracket_depth += 1,
            ']' => bracket_depth = bracket_depth.saturating_sub(1),
            ',' if parenthesis_depth == 0 && bracket_depth == 0 => {
                callback(&selector[start..index]);
                start = index + character.len_utf8();
            }
            _ => {}
        }
    }

    callback(&selector[start..]);
}

fn selector_key_from_start(selector: &str) -> Option<SelectorKey> {
    let selector = selector.trim_start();
    let marker = selector.chars().next()?;
    if marker != '.' && marker != '#' {
        return None;
    }

    let mut end = marker.len_utf8();
    for (offset, character) in selector[end..].char_indices() {
        if character == '\\' {
            return None;
        }
        if !character.is_alphanumeric() && character != '_' && character != '-' {
            break;
        }
        end = marker.len_utf8() + offset + character.len_utf8();
    }

    if end == marker.len_utf8() {
        return None;
    }

    let key = selector[marker.len_utf8()..end].to_string();
    match marker {
        '.' => Some(SelectorKey::Class(key)),
        '#' => Some(SelectorKey::Id(key)),
        _ => None,
    }
}

/// The selector lists of the generic hiding rules, which the index keeps so that a renderer need not parse every rule.
fn generic_hiding_selectors(rules: &str) -> Vec<String> {
    let mut selectors = Vec::new();

    for line in rules.lines() {
        let trimmed_line = line.trim();
        if trimmed_line.is_empty() || trimmed_line.starts_with('!') || trimmed_line.starts_with('[') {
            continue;
        }

        let Ok(filter) = adblock::filters::cosmetic::CosmeticFilter::parse(
            trimmed_line,
            false,
            adblock::resources::PermissionMask::default(),
        ) else {
            continue;
        };

        let generic_filter = if filter.has_hostname_constraint() {
            filter.hidden_generic_rule()
        } else {
            Some(filter)
        };

        let Some(generic_filter) = generic_filter else {
            continue;
        };
        let Some(selector) = generic_filter.plain_css_selector() else {
            continue;
        };
        selectors.push(selector.to_string());
    }

    selectors
}

impl GenericSelectorListRules {
    fn from_selectors<'a>(selectors: impl IntoIterator<Item = &'a str>) -> Self {
        let mut selector_list_rules = Self::default();
        for selector in selectors {
            selector_list_rules.add_selector(selector);
        }
        selector_list_rules
    }

    fn add_selector(&mut self, selector: &str) {
        let mut selector_list_item_count = 0;
        let mut has_unkeyable_item = false;
        let mut class_keys = HashSet::new();
        let mut id_keys = HashSet::new();
        for_each_selector_list_item(selector, |selector_list_item| {
            selector_list_item_count += 1;

            match selector_key_from_start(selector_list_item) {
                Some(SelectorKey::Class(class)) => {
                    class_keys.insert(class);
                }
                Some(SelectorKey::Id(id)) => {
                    id_keys.insert(id);
                }
                None => has_unkeyable_item = true,
            }
        });

        if selector_list_item_count < 2 {
            return;
        }

        let selector = selector.to_string();
        if has_unkeyable_item {
            self.always_needed.insert(selector);
            return;
        }

        for class in class_keys {
            self.by_class.entry(class).or_default().push(selector.clone());
        }
        for id in id_keys {
            self.by_id.entry(id).or_default().push(selector.clone());
        }
    }

    fn hidden_selectors(
        &self,
        classes: impl IntoIterator<Item = impl AsRef<str>>,
        ids: impl IntoIterator<Item = impl AsRef<str>>,
        exceptions: &HashSet<String>,
    ) -> Vec<String> {
        let mut selectors: Vec<_> = self
            .always_needed
            .iter()
            .filter(|selector| !exceptions.contains(*selector))
            .cloned()
            .collect();

        for class in classes {
            if let Some(class_selectors) = self.by_class.get(class.as_ref()) {
                selectors.extend(
                    class_selectors
                        .iter()
                        .filter(|selector| !exceptions.contains(*selector))
                        .cloned(),
                );
            }
        }

        for id in ids {
            if let Some(id_selectors) = self.by_id.get(id.as_ref()) {
                selectors.extend(
                    id_selectors
                        .iter()
                        .filter(|selector| !exceptions.contains(*selector))
                        .cloned(),
                );
            }
        }

        selectors
    }

    fn has_hidden_selectors_for_class_or_id(
        &self,
        classes: impl IntoIterator<Item = impl AsRef<str>>,
        ids: impl IntoIterator<Item = impl AsRef<str>>,
        exceptions: &HashSet<String>,
    ) -> bool {
        for class in classes {
            if let Some(class_selectors) = self.by_class.get(class.as_ref())
                && class_selectors.iter().any(|selector| !exceptions.contains(selector))
            {
                return true;
            }
        }

        for id in ids {
            if let Some(id_selectors) = self.by_id.get(id.as_ref())
                && id_selectors.iter().any(|selector| !exceptions.contains(selector))
            {
                return true;
            }
        }

        false
    }
}

/// How a cosmetic selector of a rule is applied. The parser of the lists keeps procedural operators, such as
/// `:has-text()`, in the selector, so they are split out here.
enum CosmeticSelector {
    /// Plain CSS, for the style sheet.
    Css,
    /// Operators for the page script, as `(type, argument)`.
    Procedural(Vec<(&'static str, String)>),
    /// Operators this browser does not apply; the rule is left out.
    Unsupported,
}

/// The procedural operators of uBlock Origin and Adblock Plus, and the operator each one is applied as.
const PROCEDURAL_OPERATORS: &[(&str, &str)] = &[
    ("-abp-contains", "has-text"),
    ("-abp-has", "has"),
    ("contains", "has-text"),
    ("has-text", "has-text"),
    ("if-not", "unsupported"),
    ("if", "has"),
    ("matches-attr", "matches-attr"),
    ("matches-css-after", "matches-css-after"),
    ("matches-css-before", "matches-css-before"),
    ("matches-css", "matches-css"),
    ("matches-media", "unsupported"),
    ("matches-path", "matches-path"),
    ("matches-prop", "unsupported"),
    ("min-text-length", "min-text-length"),
    ("nth-ancestor", "upward"),
    ("others", "unsupported"),
    ("shadow", "unsupported"),
    ("upward", "upward"),
    ("watch-attr", "ignore"),
    ("xpath", "xpath"),
];

/// The procedural operator whose name follows the colon at `colon`, as `(name length, operator)`.
fn procedural_operator_at(selector: &str, colon: usize) -> Option<(usize, &'static str)> {
    let rest = &selector[colon + 1..];
    PROCEDURAL_OPERATORS
        .iter()
        .filter(|(name, _)| rest.starts_with(name) && rest[name.len()..].starts_with('('))
        .max_by_key(|(name, _)| name.len())
        .map(|(name, operator)| (name.len(), *operator))
}

/// The end of the argument that starts at `start`, just after its opening parenthesis: the index of its closing one.
fn procedural_argument_end(selector: &str, start: usize) -> Option<usize> {
    let bytes = selector.as_bytes();
    // A regular expression may hold unbalanced parentheses; it ends with a slash, its flags and the parenthesis.
    if bytes.get(start) == Some(&b'/') {
        let mut index = start + 1;
        while index < bytes.len() {
            match bytes[index] {
                b'\\' => index += 2,
                b'/' => {
                    let mut end = index + 1;
                    while end < bytes.len() && bytes[end].is_ascii_alphabetic() {
                        end += 1;
                    }
                    if bytes.get(end) == Some(&b')') {
                        return Some(end);
                    }
                    index += 1;
                }
                _ => index += 1,
            }
        }
    }

    let mut depth = 0usize;
    let mut index = start;
    let mut quote = None;
    while index < bytes.len() {
        let byte = bytes[index];
        if byte == b'\\' {
            index += 2;
            continue;
        }
        if let Some(quote_byte) = quote {
            if byte == quote_byte {
                quote = None;
            }
        } else {
            match byte {
                b'"' | b'\'' => quote = Some(byte),
                b'(' => depth += 1,
                b')' if depth == 0 => return Some(index),
                b')' => depth -= 1,
                _ => {}
            }
        }
        index += 1;
    }
    None
}

fn contains_procedural_operator(selector: &str) -> bool {
    selector
        .match_indices(':')
        .any(|(colon, _)| procedural_operator_at(selector, colon).is_some())
}

fn classify_cosmetic_selector(selector: &str) -> CosmeticSelector {
    if !contains_procedural_operator(selector) {
        return CosmeticSelector::Css;
    }

    let mut operators: Vec<(&'static str, String)> = Vec::new();
    let mut css = String::new();
    let bytes = selector.as_bytes();
    let mut index = 0;
    let mut depth = 0usize;
    let mut quote = None;

    while index < bytes.len() {
        let byte = bytes[index];
        if byte == b'\\' {
            let mut end = (index + 2).min(bytes.len());
            while end < bytes.len() && !selector.is_char_boundary(end) {
                end += 1;
            }
            css.push_str(&selector[index..end]);
            index = end;
            continue;
        }
        if let Some(quote_byte) = quote {
            if byte == quote_byte {
                quote = None;
            }
        } else if byte == b'"' || byte == b'\'' {
            quote = Some(byte);
        } else if byte == b'(' || byte == b'[' {
            depth += 1;
        } else if byte == b')' || byte == b']' {
            depth = depth.saturating_sub(1);
        } else if byte == b',' && depth == 0 {
            // NB: A list of selectors with procedural operators would need each item applied on its own.
            return CosmeticSelector::Unsupported;
        } else if byte == b':'
            && depth == 0
            && let Some((name_length, operator)) = procedural_operator_at(selector, index)
        {
            let argument_start = index + 1 + name_length + 1;
            let Some(argument_end) = procedural_argument_end(selector, argument_start) else {
                return CosmeticSelector::Unsupported;
            };
            let argument = &selector[argument_start..argument_end];
            match operator {
                "unsupported" => return CosmeticSelector::Unsupported,
                "ignore" => {}
                // `:-abp-has()` is CSS `:has()` where its argument is plain CSS.
                "has" => {
                    if contains_procedural_operator(argument) {
                        return CosmeticSelector::Unsupported;
                    }
                    css.push_str(":has(");
                    css.push_str(argument);
                    css.push(')');
                }
                _ => {
                    if contains_procedural_operator(argument) {
                        return CosmeticSelector::Unsupported;
                    }
                    if !css.trim().is_empty() || operators.is_empty() {
                        operators.push(("css-selector", std::mem::take(&mut css)));
                    }
                    css.clear();
                    let argument = argument.trim();
                    // NB: Quotes around a plain argument are not part of it.
                    let argument = if argument.len() >= 2
                        && ((argument.starts_with('"') && argument.ends_with('"'))
                            || (argument.starts_with('\'') && argument.ends_with('\'')))
                        && operator != "matches-attr"
                    {
                        &argument[1..argument.len() - 1]
                    } else {
                        argument
                    };
                    operators.push((operator, argument.to_string()));
                }
            }
            index = argument_end + 1;
            continue;
        }
        // NB: Characters of several bytes are copied whole.
        let Some(character) = selector[index..].chars().next() else {
            break;
        };
        css.push(character);
        index += character.len_utf8();
    }

    if !css.trim().is_empty() {
        operators.push(("css-selector", css));
    }
    // A first part that selects nothing in particular selects every element.
    if let Some(first) = operators.first_mut()
        && first.0 == "css-selector"
        && first.1.trim().is_empty()
    {
        first.1 = "*".to_string();
    }
    if operators.iter().all(|(operator, _)| *operator == "css-selector") {
        return CosmeticSelector::Css;
    }
    CosmeticSelector::Procedural(operators)
}

/// The procedural filter for the page script, as the JSON it reads.
fn procedural_filter_json(
    operators: &[(&'static str, String)],
    action: Option<&adblock::filters::cosmetic::CosmeticFilterAction>,
) -> String {
    let selector: Vec<serde_json::Value> = operators
        .iter()
        .map(|(operator, argument)| serde_json::json!({ "type": operator, "arg": argument }))
        .collect();
    let mut filter = serde_json::json!({ "selector": selector });
    if let Some(action) = action
        && let Ok(action) = serde_json::to_value(action)
    {
        filter["action"] = action;
    }
    filter.to_string()
}

fn cosmetic_css_for_url(engine: &ContentBlockerEngine, url: &str, classes: &[&str], ids: &[&str]) -> String {
    let resources = engine.engine.url_cosmetic_resources(url);
    let mut selectors = resources.hide_selectors;

    if !resources.generichide {
        selectors.extend(engine.engine.hidden_class_id_selectors(
            classes.iter().copied(),
            ids.iter().copied(),
            &resources.exceptions,
        ));
        selectors.extend(engine.generic_selector_list_rules.hidden_selectors(
            classes.iter().copied(),
            ids.iter().copied(),
            &resources.exceptions,
        ));
    }

    // NB: Selectors with procedural operators are applied by the page script.
    let mut selector_styles: Vec<_> = selectors
        .into_iter()
        .filter(|selector| matches!(classify_cosmetic_selector(selector), CosmeticSelector::Css))
        .map(|selector| (selector, "display: none !important".to_string()))
        .collect();

    for action in resources.procedural_actions {
        let Ok(filter) = serde_json::from_str::<adblock::cosmetic_filter_cache::ProceduralOrActionFilter>(&action)
        else {
            continue;
        };
        if let Some((selector, style)) = filter.as_css()
            && matches!(classify_cosmetic_selector(&selector), CosmeticSelector::Css)
        {
            selector_styles.push((selector, style));
        }
    }

    selector_styles.sort_unstable();
    selector_styles.dedup();

    let mut css = String::new();
    for (selector, style) in selector_styles {
        css.push_str(&selector);
        css.push_str(" { ");
        css.push_str(&style);
        if !style.trim_end().ends_with(';') {
            css.push(';');
        }
        css.push_str(" }\n");
    }
    css
}

fn has_generic_cosmetic_selectors_for_url(
    engine: &ContentBlockerEngine,
    url: &str,
    classes: &[&str],
    ids: &[&str],
) -> bool {
    let resources = engine.engine.url_cosmetic_resources(url);
    if resources.generichide {
        return false;
    }

    !engine
        .engine
        .hidden_class_id_selectors(classes.iter().copied(), ids.iter().copied(), &resources.exceptions)
        .is_empty()
        || engine.generic_selector_list_rules.has_hidden_selectors_for_class_or_id(
            classes.iter().copied(),
            ids.iter().copied(),
            &resources.exceptions,
        )
}

/// Only selector lists of two or more items are hidden by class or ID; the engine handles the others.
fn is_selector_list(selector: &str) -> bool {
    let mut count = 0;
    for_each_selector_list_item(selector, |_| count += 1);
    count >= 2
}

/// Whether a line is a cosmetic rule the content blocker applies: `##`, `#@#`, `#?#` or `#@?#` between its parts.
fn line_looks_like_supported_cosmetic_rule(line: &str) -> bool {
    let line = line.trim();
    if line.is_empty() || line.starts_with('!') || line.starts_with('[') {
        return false;
    }
    let Some(sharp_index) = line.find('#') else {
        return false;
    };
    let after_sharp = &line[sharp_index + 1..];
    let Some(second_sharp_index) = after_sharp.find('#') else {
        return false;
    };
    let mut between_sharps = &after_sharp[..second_sharp_index];
    if let Some(rest) = between_sharps.strip_prefix('@') {
        if sharp_index == 0 {
            return false;
        }
        between_sharps = rest;
    }
    if let Some(rest) = between_sharps.strip_prefix('?') {
        between_sharps = rest;
    }
    between_sharps.is_empty()
}

/// The scriptlets that `##+js(...)` rules inject, and the runtime of cosmetic rules that CSS cannot express.
const SCRIPTLETS_SOURCE: &str = include_str!("scriptlets.js");
const PROCEDURAL_SOURCE: &str = include_str!("procedural.js");

fn base64_encode(bytes: &[u8]) -> String {
    const ALPHABET: &[u8; 64] = b"ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    let mut output = String::with_capacity(bytes.len().div_ceil(3) * 4);
    for chunk in bytes.chunks(3) {
        let triple = (u32::from(chunk[0]) << 16)
            | (u32::from(*chunk.get(1).unwrap_or(&0)) << 8)
            | u32::from(*chunk.get(2).unwrap_or(&0));
        for index in 0..4 {
            if index <= chunk.len() {
                output.push(ALPHABET[((triple >> (18 - 6 * index)) & 0x3f) as usize] as char);
            } else {
                output.push('=');
            }
        }
    }
    output
}

/// The resources in `scriptlets.js`, each of which starts with a line `//! name [aliases: ...] [deps: ...]`.
fn scriptlet_resources() -> Vec<adblock::resources::Resource> {
    use adblock::resources::{MimeType, Resource, ResourceType};

    let mut resources = Vec::new();
    let mut current: Option<(String, Vec<String>, Vec<String>, String)> = None;

    let mut finish = |current: Option<(String, Vec<String>, Vec<String>, String)>| {
        let Some((name, aliases, dependencies, content)) = current else {
            return;
        };
        // NB: A scriptlet is called by the name of its function, so its content must start with the function.
        let content: String = content
            .lines()
            .skip_while(|line| line.trim().is_empty() || line.trim_start().starts_with("//"))
            .collect::<Vec<_>>()
            .join("\n");
        let mime = if name.ends_with(".fn") {
            MimeType::FnJavascript
        } else {
            MimeType::ApplicationJavascript
        };
        resources.push(Resource {
            name,
            aliases,
            kind: ResourceType::Mime(mime),
            content: base64_encode(content.as_bytes()),
            dependencies,
            permission: Default::default(),
        });
    };

    for line in SCRIPTLETS_SOURCE.lines() {
        if let Some(header) = line.strip_prefix("//! ") {
            finish(current.take());
            let mut words = header.split_whitespace();
            let Some(name) = words.next() else {
                continue;
            };
            let mut aliases = Vec::new();
            let mut dependencies = Vec::new();
            let mut target = None;
            for word in words {
                match word {
                    "aliases:" => target = Some(&mut aliases),
                    "deps:" => target = Some(&mut dependencies),
                    _ => {
                        if let Some(list) = target.as_mut() {
                            list.push(word.to_string());
                        }
                    }
                }
            }
            current = Some((name.to_string(), aliases, dependencies, String::new()));
            continue;
        }
        if let Some((_, _, _, content)) = current.as_mut() {
            content.push_str(line);
            content.push('\n');
        }
    }
    finish(current.take());
    resources
}

/// Whether a `!#if` condition of uBlock Origin's preprocessor holds for this browser.
fn preprocessor_condition_holds(expression: &str) -> bool {
    // NB: Only the capabilities this content blocker has are true; every platform-specific branch is skipped.
    fn token_holds(token: &str) -> bool {
        matches!(token, "cap_user_stylesheet")
    }

    fn parse_or(tokens: &[&str], position: &mut usize) -> bool {
        let mut value = parse_and(tokens, position);
        while tokens.get(*position) == Some(&"||") {
            *position += 1;
            let right = parse_and(tokens, position);
            value = value || right;
        }
        value
    }

    fn parse_and(tokens: &[&str], position: &mut usize) -> bool {
        let mut value = parse_not(tokens, position);
        while tokens.get(*position) == Some(&"&&") {
            *position += 1;
            let right = parse_not(tokens, position);
            value = value && right;
        }
        value
    }

    fn parse_not(tokens: &[&str], position: &mut usize) -> bool {
        match tokens.get(*position) {
            Some(&"!") => {
                *position += 1;
                !parse_not(tokens, position)
            }
            Some(&"(") => {
                *position += 1;
                let value = parse_or(tokens, position);
                if tokens.get(*position) == Some(&")") {
                    *position += 1;
                }
                value
            }
            Some(token) => {
                *position += 1;
                token_holds(token)
            }
            None => false,
        }
    }

    let spaced = expression
        .replace("&&", " && ")
        .replace("||", " || ")
        .replace('!', " ! ")
        .replace('(', " ( ")
        .replace(')', " ) ");
    let tokens: Vec<&str> = spaced.split_whitespace().collect();
    let mut position = 0;
    parse_or(&tokens, &mut position)
}

/// The rules without the lines that `!#if` blocks leave out for this browser.
fn preprocess_rules(rules: &str) -> std::borrow::Cow<'_, str> {
    if !rules.contains("!#if") {
        return std::borrow::Cow::Borrowed(rules);
    }

    let mut output = String::with_capacity(rules.len());
    // Whether each open block is active, and whether the blocks around it are.
    let mut stack: Vec<(bool, bool)> = Vec::new();
    let mut active = true;
    for line in rules.lines() {
        let trimmed = line.trim();
        if let Some(condition) = trimmed.strip_prefix("!#if ") {
            let holds = preprocessor_condition_holds(condition);
            stack.push((holds, active));
            active = active && holds;
            continue;
        }
        if trimmed == "!#else" {
            if let Some((holds, outer)) = stack.last_mut() {
                *holds = !*holds;
                active = *outer && *holds;
            }
            continue;
        }
        if trimmed == "!#endif" {
            if let Some((_, outer)) = stack.pop() {
                active = outer;
            }
            continue;
        }
        if active {
            output.push_str(line);
            output.push('\n');
        }
    }
    std::borrow::Cow::Owned(output)
}

fn engine_for_rules(rules: &str) -> adblock::engine::Engine {
    let mut filter_set = adblock::lists::FilterSet::new(false);
    filter_set.add_filter_list(rules.to_string(), adblock::lists::ParseOptions::default());
    let mut engine = adblock::engine::Engine::new_with_filter_set(filter_set);
    engine.use_resources(scriptlet_resources());
    engine
}

/// The script a page runs as its document is created: the scriptlets its rules inject, and its cosmetic rules that CSS
/// cannot express. Everything runs inside one function, which keeps the page's globals as they were.
fn page_script_for_url(engine: &ContentBlockerEngine, url: &str) -> String {
    let resources = engine.engine.url_cosmetic_resources(url);

    let mut procedural_filters: Vec<String> = Vec::new();
    for selector in &resources.hide_selectors {
        if let CosmeticSelector::Procedural(operators) = classify_cosmetic_selector(selector) {
            procedural_filters.push(procedural_filter_json(&operators, None));
        }
    }
    for action in &resources.procedural_actions {
        let Ok(filter) = serde_json::from_str::<adblock::cosmetic_filter_cache::ProceduralOrActionFilter>(action)
        else {
            continue;
        };
        // The style sheet holds the rules that are plain CSS; the others are split into operators here.
        let mut operators: Vec<(&'static str, String)> = Vec::new();
        let mut supported = true;
        let mut procedural = false;
        for part in &filter.selector {
            match part {
                adblock::filters::cosmetic::CosmeticFilterOperator::CssSelector(selector) => {
                    match classify_cosmetic_selector(selector) {
                        CosmeticSelector::Css => operators.push(("css-selector", selector.clone())),
                        CosmeticSelector::Procedural(parts) => {
                            procedural = true;
                            operators.extend(parts);
                        }
                        CosmeticSelector::Unsupported => supported = false,
                    }
                }
                _ => supported = false,
            }
        }
        if !supported {
            continue;
        }
        if !procedural && filter.as_css().is_some() {
            continue;
        }
        procedural_filters.push(procedural_filter_json(&operators, filter.action.as_ref()));
    }

    if resources.injected_script.trim().is_empty() && procedural_filters.is_empty() {
        return String::new();
    }

    let mut script = String::from("(function() {\n");
    if !resources.injected_script.trim().is_empty() {
        script.push_str(&resources.injected_script);
        script.push('\n');
    }
    if !procedural_filters.is_empty() {
        script.push_str(PROCEDURAL_SOURCE);
        script.push_str("\ntry {\ndumangoProcedural([");
        script.push_str(&procedural_filters.join(","));
        script.push_str("]);\n} catch (e) {}\n");
    }
    script.push_str("})();\n");
    script
}

/// An engine for `rules`, which C++ frees with `rust_content_blocker_free`, or null where the rules are not UTF-8.
#[unsafe(no_mangle)]
pub extern "C" fn rust_content_blocker_create(rules: ak::Span<'_, u8>) -> *mut ContentBlockerEngine {
    abort_on_panic(|| {
        let Some(rules) = as_str(rules) else {
            return std::ptr::null_mut();
        };
        let rules = preprocess_rules(rules);
        let rules = rules.as_ref();

        let selectors = generic_hiding_selectors(rules);
        let engine = ContentBlockerEngine {
            engine: engine_for_rules(rules),
            generic_selector_list_rules: GenericSelectorListRules::from_selectors(selectors.iter().map(String::as_str)),
        };
        Box::into_raw(Box::new(engine))
    })
}

// The index of a list state holds what building an engine works out, so that each renderer loads it instead of
// parsing the rules again:
//   the magic, a byte that says whether there are cosmetic rules, the selector lists as a count and lengths, and the
//   engine as adblock serializes it, whose own checksum rejects a truncated or damaged index.
const INDEX_MAGIC: &[u8; 8] = b"DGCBIDX2";

/// Whether `bytes` are an index rather than rules, which never start with the magic.
#[unsafe(no_mangle)]
pub extern "C" fn rust_content_blocker_is_index(bytes: ak::Span<'_, u8>) -> bool {
    bytes.as_slice().starts_with(INDEX_MAGIC)
}

/// The index for `rules`, which C++ frees with `rust_content_blocker_free_string`, or empty where the rules are not
/// UTF-8.
#[unsafe(no_mangle)]
pub extern "C" fn rust_content_blocker_build_index(rules: ak::Span<'_, u8>) -> ContentBlockerString {
    abort_on_panic(|| {
        let Some(rules) = as_str(rules) else {
            return string_to_ffi(String::new());
        };
        let rules = preprocess_rules(rules);
        let rules = rules.as_ref();

        let has_cosmetic_rules = rules.lines().any(line_looks_like_supported_cosmetic_rule);
        let selectors: Vec<String> = generic_hiding_selectors(rules)
            .into_iter()
            .filter(|selector| is_selector_list(selector))
            .collect();
        let engine = engine_for_rules(rules).serialize();

        let mut index = Vec::with_capacity(
            INDEX_MAGIC.len() + 1 + 4 + engine.len() + selectors.iter().map(|s| s.len() + 4).sum::<usize>(),
        );
        index.extend_from_slice(INDEX_MAGIC);
        index.push(u8::from(has_cosmetic_rules));
        index.extend_from_slice(&(selectors.len() as u32).to_le_bytes());
        for selector in &selectors {
            index.extend_from_slice(&(selector.len() as u32).to_le_bytes());
            index.extend_from_slice(selector.as_bytes());
        }
        index.extend_from_slice(&engine);

        let bytes = Box::leak(index.into_boxed_slice());
        ContentBlockerString {
            data: bytes.as_mut_ptr(),
            length: bytes.len(),
        }
    })
}

struct IndexReader<'a> {
    bytes: &'a [u8],
}

impl<'a> IndexReader<'a> {
    fn take(&mut self, count: usize) -> Option<&'a [u8]> {
        if self.bytes.len() < count {
            return None;
        }
        let (taken, rest) = self.bytes.split_at(count);
        self.bytes = rest;
        Some(taken)
    }

    fn take_u32(&mut self) -> Option<usize> {
        let bytes: [u8; 4] = self.take(4)?.try_into().ok()?;
        Some(u32::from_le_bytes(bytes) as usize)
    }
}

fn engine_from_index(index: &[u8]) -> Option<(ContentBlockerEngine, bool)> {
    let mut reader = IndexReader { bytes: index };
    if reader.take(INDEX_MAGIC.len())? != INDEX_MAGIC {
        return None;
    }
    let has_cosmetic_rules = match reader.take(1)?[0] {
        0 => false,
        1 => true,
        _ => return None,
    };

    let selector_count = reader.take_u32()?;
    let mut selectors = Vec::new();
    for _ in 0..selector_count {
        let length = reader.take_u32()?;
        selectors.push(std::str::from_utf8(reader.take(length)?).ok()?);
    }

    let mut engine = adblock::engine::Engine::default();
    engine.deserialize(reader.bytes).ok()?;
    engine.use_resources(scriptlet_resources());
    let engine = ContentBlockerEngine {
        engine,
        generic_selector_list_rules: GenericSelectorListRules::from_selectors(selectors),
    };
    Some((engine, has_cosmetic_rules))
}

/// The engine an index holds, which C++ frees with `rust_content_blocker_free`, or null where the index is not one or is
/// damaged.
#[unsafe(no_mangle)]
pub extern "C" fn rust_content_blocker_create_from_index(
    index: ak::Span<'_, u8>,
    has_cosmetic_rules: &mut bool,
) -> *mut ContentBlockerEngine {
    abort_on_panic(|| {
        let Some((engine, has_cosmetic)) = engine_from_index(index.as_slice()) else {
            return std::ptr::null_mut();
        };
        *has_cosmetic_rules = has_cosmetic;
        Box::into_raw(Box::new(engine))
    })
}

/// # Safety
/// - `engine` must be null or a valid pointer returned by `rust_content_blocker_create`
#[unsafe(no_mangle)]
pub unsafe extern "C" fn rust_content_blocker_free(engine: *mut ContentBlockerEngine) {
    abort_on_panic(|| {
        if !engine.is_null() {
            drop(unsafe { Box::from_raw(engine) });
        }
    });
}

#[unsafe(no_mangle)]
pub extern "C" fn rust_content_blocker_matches(
    engine: Option<&ContentBlockerEngine>,
    url: ak::Span<'_, u8>,
    source_url: ak::Span<'_, u8>,
    request_type: ak::Span<'_, u8>,
) -> bool {
    abort_on_panic(|| {
        let Some(engine) = engine else {
            return false;
        };
        let Some(url) = as_str(url) else {
            return false;
        };
        let Some(source_url) = as_str(source_url) else {
            return false;
        };
        let Some(request_type) = as_str(request_type) else {
            return false;
        };

        // The content blocker interface does not currently provide the request method.
        let Ok(request) = adblock::request::Request::new(url, source_url, request_type, "") else {
            return false;
        };

        engine.engine.check_network_request(&request).should_block()
    })
}

/// C++ frees the returned string with `rust_content_blocker_free_string`.
#[unsafe(no_mangle)]
pub extern "C" fn rust_content_blocker_cosmetic_css(
    engine: Option<&ContentBlockerEngine>,
    url: ak::Span<'_, u8>,
    classes: ak::Span<'_, u8>,
    ids: ak::Span<'_, u8>,
) -> ContentBlockerString {
    abort_on_panic(|| {
        let Some(engine) = engine else {
            return string_to_ffi(String::new());
        };
        let Some(url) = as_str(url) else {
            return string_to_ffi(String::new());
        };
        let Some(classes) = as_str(classes) else {
            return string_to_ffi(String::new());
        };
        let Some(ids) = as_str(ids) else {
            return string_to_ffi(String::new());
        };

        let classes: Vec<_> = classes.lines().collect();
        let ids: Vec<_> = ids.lines().collect();
        string_to_ffi(cosmetic_css_for_url(engine, url, &classes, &ids))
    })
}

/// C++ frees the returned string with `rust_content_blocker_free_string`.
#[unsafe(no_mangle)]
pub extern "C" fn rust_content_blocker_page_script(
    engine: Option<&ContentBlockerEngine>,
    url: ak::Span<'_, u8>,
) -> ContentBlockerString {
    abort_on_panic(|| {
        let Some(engine) = engine else {
            return string_to_ffi(String::new());
        };
        let Some(url) = as_str(url) else {
            return string_to_ffi(String::new());
        };
        string_to_ffi(page_script_for_url(engine, url))
    })
}

#[unsafe(no_mangle)]
pub extern "C" fn rust_content_blocker_has_generic_cosmetic_selectors(
    engine: Option<&ContentBlockerEngine>,
    url: ak::Span<'_, u8>,
    classes: ak::Span<'_, u8>,
    ids: ak::Span<'_, u8>,
) -> bool {
    abort_on_panic(|| {
        let Some(engine) = engine else {
            return false;
        };
        let Some(url) = as_str(url) else {
            return false;
        };
        let Some(classes) = as_str(classes) else {
            return false;
        };
        let Some(ids) = as_str(ids) else {
            return false;
        };

        let classes: Vec<_> = classes.lines().collect();
        let ids: Vec<_> = ids.lines().collect();
        has_generic_cosmetic_selectors_for_url(engine, url, &classes, &ids)
    })
}

/// # Safety
/// - `data` and `length` must match a string returned by `rust_content_blocker_cosmetic_css`
#[unsafe(no_mangle)]
pub unsafe extern "C" fn rust_content_blocker_free_string(data: *mut u8, length: usize) {
    abort_on_panic(|| {
        if !data.is_null() {
            drop(unsafe { Box::from_raw(std::ptr::slice_from_raw_parts_mut(data, length)) });
        }
    });
}
