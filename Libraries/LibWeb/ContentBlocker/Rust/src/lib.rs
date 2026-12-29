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
    generic_exceptions: LastGenericExceptions,
}

/// What a page says of the generic rules: whether none of them apply to it, and the selectors it excepts from them.
struct GenericExceptions {
    url: String,
    generichide: bool,
    exceptions: HashSet<String>,
}

/// The exceptions of the page asked for last. A page asks each time it brings in a class or an id for the first time,
/// and finding its exceptions goes through all rules for its host.
#[derive(Default)]
struct LastGenericExceptions(std::sync::Mutex<Option<std::sync::Arc<GenericExceptions>>>);

impl LastGenericExceptions {
    fn of(&self, engine: &adblock::engine::Engine, url: &str) -> std::sync::Arc<GenericExceptions> {
        let mut last = self.0.lock().unwrap_or_else(std::sync::PoisonError::into_inner);
        if let Some(known) = last.as_ref()
            && known.url == url
        {
            return known.clone();
        }
        let resources = engine.url_cosmetic_resources(url);
        let found = std::sync::Arc::new(GenericExceptions {
            url: url.to_string(),
            generichide: resources.generichide,
            exceptions: resources.exceptions,
        });
        *last = Some(found.clone());
        found
    }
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
fn generic_hiding_selectors<'a>(lines: impl Iterator<Item = &'a str>) -> Vec<String> {
    let mut selectors = Vec::new();

    for line in lines {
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

/// What the generic cosmetic rules have to say about some classes and ids on a page.
#[repr(u8)]
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum FfiGenericCosmeticSelectors {
    /// No rule names any of them, on whatever page.
    NamedByNoRule,
    /// Rules name some of them, all of which the page excepts.
    ExceptedByPage,
    HiddenOnPage,
}

fn generic_cosmetic_selectors_for_url(
    engine: &ContentBlockerEngine,
    url: &str,
    classes: &[&str],
    ids: &[&str],
) -> FfiGenericCosmeticSelectors {
    let has_selectors_with_exceptions = |exceptions: &HashSet<String>| {
        !engine
            .engine
            .hidden_class_id_selectors(classes.iter().copied(), ids.iter().copied(), exceptions)
            .is_empty()
            || engine.generic_selector_list_rules.has_hidden_selectors_for_class_or_id(
                classes.iter().copied(),
                ids.iter().copied(),
                exceptions,
            )
    };

    // OPTIMIZATION: No rule names most classes and ids, whatever the page excepts.
    if !has_selectors_with_exceptions(&HashSet::new()) {
        return FfiGenericCosmeticSelectors::NamedByNoRule;
    }
    let page = engine.generic_exceptions.of(&engine.engine, url);
    if !page.generichide && has_selectors_with_exceptions(&page.exceptions) {
        FfiGenericCosmeticSelectors::HiddenOnPage
    } else {
        FfiGenericCosmeticSelectors::ExceptedByPage
    }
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

/// The resources in `scriptlets.js`, each of which starts with a line `//! name [trusted] [aliases: ...] [deps: ...]`,
/// and the resources that `$redirect` rules put in place of what they block.
fn scriptlet_resources() -> Vec<adblock::resources::Resource> {
    use adblock::resources::{MimeType, PermissionMask, Resource, ResourceType};

    struct Header {
        name: String,
        trusted: bool,
        aliases: Vec<String>,
        dependencies: Vec<String>,
        content: String,
    }

    let mut resources = Vec::new();
    let mut current: Option<Header> = None;

    let mut finish = |current: Option<Header>| {
        let Some(header) = current else {
            return;
        };
        // NB: A scriptlet is called by the name of its function, so its content must start with the function.
        let content: String = header
            .content
            .lines()
            .skip_while(|line| line.trim().is_empty() || line.trim_start().starts_with("//"))
            .collect::<Vec<_>>()
            .join("\n");
        let mime = if header.name.ends_with(".fn") {
            MimeType::FnJavascript
        } else {
            MimeType::ApplicationJavascript
        };
        resources.push(Resource {
            name: header.name,
            aliases: header.aliases,
            kind: ResourceType::Mime(mime),
            content: base64_encode(content.as_bytes()),
            dependencies: header.dependencies,
            permission: if header.trusted {
                TRUSTED_PERMISSION
            } else {
                PermissionMask::default()
            },
        });
    };

    for line in SCRIPTLETS_SOURCE.lines() {
        if let Some(text) = line.strip_prefix("//! ") {
            finish(current.take());
            let mut words = text.split_whitespace();
            let Some(name) = words.next() else {
                continue;
            };
            let mut header = Header {
                name: name.to_string(),
                trusted: false,
                aliases: Vec::new(),
                dependencies: Vec::new(),
                content: String::new(),
            };
            let mut in_aliases = None;
            for word in words {
                match word {
                    "trusted" if in_aliases.is_none() => header.trusted = true,
                    "aliases:" => in_aliases = Some(true),
                    "deps:" => in_aliases = Some(false),
                    _ => match in_aliases {
                        Some(true) => header.aliases.push(word.to_string()),
                        Some(false) => header.dependencies.push(word.to_string()),
                        None => {}
                    },
                }
            }
            current = Some(header);
            continue;
        }
        if let Some(header) = current.as_mut() {
            header.content.push_str(line);
            header.content.push('\n');
        }
    }
    finish(current.take());
    resources.extend(redirect_resources());
    resources
}

const REDIRECTS_SOURCE: &str = include_str!("redirects.js");

/// The resources that `$redirect` rules load in place of what they block.
fn redirect_resources() -> Vec<adblock::resources::Resource> {
    use adblock::resources::{MimeType, PermissionMask, Resource, ResourceType};

    let resource = |name: &str, aliases: &[&str], content: &[u8]| Resource {
        name: name.to_string(),
        aliases: aliases.iter().map(|alias| alias.to_string()).collect(),
        kind: ResourceType::Mime(MimeType::from_extension(name)),
        content: base64_encode(content),
        dependencies: Vec::new(),
        permission: PermissionMask::default(),
    };

    let mut resources = vec![
        resource("1x1.gif", &["1x1-transparent.gif", "abp-resource:1x1-transparent-gif"], include_bytes!("redirects/1x1.gif")),
        resource("2x2.png", &["2x2-transparent.png", "abp-resource:2x2-transparent-png"], include_bytes!("redirects/2x2.png")),
        resource("3x2.png", &["3x2-transparent.png", "abp-resource:3x2-transparent-png"], include_bytes!("redirects/3x2.png")),
        resource("32x32.png", &["32x32-transparent.png", "abp-resource:32x32-transparent-png"], include_bytes!("redirects/32x32.png")),
        resource("noop-0.1s.mp3", &["noopmp3-0.1s", "abp-resource:blank-mp3"], include_bytes!("redirects/noop-0.1s.mp3")),
        resource("noop-0.5s.mp3", &[], include_bytes!("redirects/noop-0.5s.mp3")),
        resource("noop-1s.mp4", &["noopmp4-1s", "abp-resource:blank-mp4"], include_bytes!("redirects/noop-1s.mp4")),
    ];

    let mut current: Option<(String, Vec<String>, String)> = None;
    let finish = |current: Option<(String, Vec<String>, String)>, resources: &mut Vec<Resource>| {
        let Some((name, aliases, content)) = current else {
            return;
        };
        let content: String = content
            .lines()
            .skip_while(|line| line.trim_start().starts_with("//"))
            .collect::<Vec<_>>()
            .join("\n");
        let content = content.trim();
        let aliases: Vec<&str> = aliases.iter().map(String::as_str).collect();
        resources.push(resource(&name, &aliases, content.as_bytes()));
    };
    for line in REDIRECTS_SOURCE.lines() {
        if let Some(text) = line.strip_prefix("//! ") {
            finish(current.take(), &mut resources);
            let mut words = text.split_whitespace();
            let Some(name) = words.next() else {
                continue;
            };
            let aliases = words.filter(|word| *word != "aliases:").map(str::to_string).collect();
            current = Some((name.to_string(), aliases, String::new()));
            continue;
        }
        if let Some((_, _, content)) = current.as_mut() {
            content.push_str(line);
            content.push('\n');
        }
    }
    finish(current.take(), &mut resources);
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

// The browser puts the lists it trusts as much as itself, those of uBlock Origin, between these lines, and turns lines
// like them in every other list into comments. Only rules between them may inject the scriptlets marked `trusted`,
// which can write any value, as uBlock Origin allows only for its own lists.
const TRUSTED_BEGIN: &str = "!#dumango-trusted-begin";
const TRUSTED_END: &str = "!#dumango-trusted-end";
const TRUSTED_PERMISSION: adblock::resources::PermissionMask = adblock::resources::PermissionMask::from_bits(0b0000_0001);

/// The rules that the browser adds to any lists it is given.
const BROWSER_RULES: &str = include_str!("dumango-filters.txt");

/// The rules of all lists, apart by whether their lists are trusted, each without what `!#if` blocks leave out.
struct PreparedRules {
    untrusted: String,
    trusted: String,
}

impl PreparedRules {
    fn new(rules: &str) -> Self {
        let mut untrusted = String::new();
        let mut trusted = String::new();
        let mut in_trusted = false;
        let mut segment_start = 0;
        let mut flush = |segment: &str, is_trusted: bool| {
            let target = if is_trusted { &mut trusted } else { &mut untrusted };
            target.push_str(&preprocess_rules(segment));
            if !target.is_empty() && !target.ends_with('\n') {
                target.push('\n');
            }
        };
        // NB: Each list is preprocessed on its own, so that a `!#if` that one leaves open cannot hide the next.
        let mut offset = 0;
        for line in rules.split_inclusive('\n') {
            // NB: Only whole lines count, as the browser turns only lines that start with a marker into comments.
            let trimmed = line.trim_end_matches(['\n', '\r']);
            let marker = if trimmed == TRUSTED_BEGIN {
                Some(true)
            } else if trimmed == TRUSTED_END {
                Some(false)
            } else {
                None
            };
            if let Some(begins) = marker {
                flush(&rules[segment_start..offset], in_trusted);
                in_trusted = begins;
                segment_start = offset + line.len();
            }
            offset += line.len();
        }
        flush(&rules[segment_start..], in_trusted);
        Self { untrusted, trusted }
    }

    fn lines(&self) -> impl Iterator<Item = &str> {
        self.untrusted.lines().chain(self.trusted.lines())
    }
}

fn engine_for_rules(rules: &PreparedRules) -> adblock::engine::Engine {
    let mut filter_set = adblock::lists::FilterSet::new(false);
    filter_set.add_filter_list(rules.untrusted.clone(), adblock::lists::ParseOptions::default());
    // NB: These count as rules only beside those of the lists, which decide whether a page needs cosmetic rules at all.
    filter_set.add_filter_list(BROWSER_RULES.to_string(), adblock::lists::ParseOptions::default());
    if !rules.trusted.is_empty() {
        filter_set.add_filter_list(
            rules.trusted.clone(),
            adblock::lists::ParseOptions {
                permissions: TRUSTED_PERMISSION,
                ..Default::default()
            },
        );
    }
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
        let rules = PreparedRules::new(rules);

        let selectors = generic_hiding_selectors(rules.lines());
        let engine = ContentBlockerEngine {
            engine: engine_for_rules(&rules),
            generic_selector_list_rules: GenericSelectorListRules::from_selectors(selectors.iter().map(String::as_str)),
            generic_exceptions: LastGenericExceptions::default(),
        };
        Box::into_raw(Box::new(engine))
    })
}

// The index of a list state holds what building an engine works out, so that each renderer loads it instead of
// parsing the rules again:
//   the magic, the fingerprint of what the browser adds itself, a byte that says whether there are cosmetic rules,
//   the selector lists as a count and lengths, and the engine as adblock serializes it, whose own checksum rejects a
//   truncated or damaged index.
const INDEX_MAGIC: &[u8; 8] = b"DGCBIDX4";

/// What the browser itself puts into every engine, so that an index from a browser that came with other rules of its
/// own, or other scriptlets, is not taken for the current one: the rules are the same, but what they lead to is not.
fn browser_fingerprint() -> [u8; 8] {
    let mut hash: u64 = 0xcbf2_9ce4_8422_2325;
    for part in [BROWSER_RULES, SCRIPTLETS_SOURCE, REDIRECTS_SOURCE, PROCEDURAL_SOURCE, env!("CARGO_PKG_VERSION")] {
        for byte in part.bytes().chain(std::iter::once(0)) {
            hash ^= u64::from(byte);
            hash = hash.wrapping_mul(0x0100_0000_01b3);
        }
    }
    hash.to_le_bytes()
}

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
        let rules = PreparedRules::new(rules);

        let has_cosmetic_rules = rules.lines().any(line_looks_like_supported_cosmetic_rule);
        let selectors: Vec<String> = generic_hiding_selectors(rules.lines())
            .into_iter()
            .filter(|selector| is_selector_list(selector))
            .collect();
        let engine = engine_for_rules(&rules).serialize();

        let mut index = Vec::with_capacity(
            INDEX_MAGIC.len() + 8 + 1 + 4 + engine.len() + selectors.iter().map(|s| s.len() + 4).sum::<usize>(),
        );
        index.extend_from_slice(INDEX_MAGIC);
        index.extend_from_slice(&browser_fingerprint());
        index.push(u8::from(has_cosmetic_rules));
        index.extend_from_slice(&(selectors.len() as u32).to_le_bytes());
        for selector in &selectors {
            index.extend_from_slice(&(selector.len() as u32).to_le_bytes());
            index.extend_from_slice(selector.as_bytes());
        }
        index.resize(aligned_engine_offset(index.len()), 0);
        index.extend_from_slice(&engine);

        let bytes = Box::leak(index.into_boxed_slice());
        ContentBlockerString {
            data: bytes.as_mut_ptr(),
            length: bytes.len(),
        }
    })
}

/// Where the engine starts in an index whose other parts end at `offset`, so that a renderer can use its data in place.
fn aligned_engine_offset(offset: usize) -> usize {
    let data_offset = adblock::engine::Engine::SERIALIZED_DATA_OFFSET;
    (offset + data_offset).next_multiple_of(8) - data_offset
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

fn engine_from_index(index: &'static [u8]) -> Option<(ContentBlockerEngine, bool)> {
    let mut reader = IndexReader { bytes: index };
    if reader.take(INDEX_MAGIC.len())? != INDEX_MAGIC || reader.take(8)? != browser_fingerprint() {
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
    let engine_offset = aligned_engine_offset(index.len() - reader.bytes.len());
    engine.deserialize_static(index.get(engine_offset..)?).ok()?;
    engine.use_resources(scriptlet_resources());
    let engine = ContentBlockerEngine {
        engine,
        generic_selector_list_rules: GenericSelectorListRules::from_selectors(selectors),
        generic_exceptions: LastGenericExceptions::default(),
    };
    Some((engine, has_cosmetic_rules))
}

/// The engine an index holds, which C++ frees with `rust_content_blocker_free`, or null where the index is not one or is
/// damaged. The engine reads the filter lists from the index itself, so that processes can share them.
///
/// # Safety
/// - `index` must stay valid and unchanged until the engine is freed
#[unsafe(no_mangle)]
pub unsafe extern "C" fn rust_content_blocker_create_from_index(
    index: ak::Span<'_, u8>,
    has_cosmetic_rules: &mut bool,
) -> *mut ContentBlockerEngine {
    abort_on_panic(|| {
        let index = index.as_slice();
        let index: &'static [u8] = unsafe { std::slice::from_raw_parts(index.as_ptr(), index.len()) };
        let Some((engine, has_cosmetic)) = engine_from_index(index) else {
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

fn base64_decode(text: &str) -> Option<Vec<u8>> {
    let value = |byte: u8| -> Option<u32> {
        Some(match byte {
            b'A'..=b'Z' => byte - b'A',
            b'a'..=b'z' => byte - b'a' + 26,
            b'0'..=b'9' => byte - b'0' + 52,
            b'+' => 62,
            b'/' => 63,
            _ => return None,
        } as u32)
    };
    let bytes = text.trim_end_matches('=').as_bytes();
    let mut output = Vec::with_capacity(bytes.len() * 3 / 4);
    for chunk in bytes.chunks(4) {
        if chunk.len() == 1 {
            return None;
        }
        let mut triple = 0u32;
        for (index, byte) in chunk.iter().enumerate() {
            triple |= value(*byte)? << (18 - 6 * index);
        }
        output.push((triple >> 16) as u8);
        if chunk.len() > 2 {
            output.push((triple >> 8) as u8);
        }
        if chunk.len() > 3 {
            output.push(triple as u8);
        }
    }
    Some(output)
}

/// Whether to block a request. Where a `$redirect` rule names what to load instead, its type and body are returned too,
/// and where `$removeparam` rules take tracking parameters out of a request that is not blocked, the URL without them.
/// C++ frees each with `rust_content_blocker_free_string`.
#[unsafe(no_mangle)]
pub extern "C" fn rust_content_blocker_check(
    engine: Option<&ContentBlockerEngine>,
    url: ak::Span<'_, u8>,
    source_url: ak::Span<'_, u8>,
    request_type: ak::Span<'_, u8>,
    redirect_type: &mut ContentBlockerString,
    redirect_body: &mut ContentBlockerString,
    rewritten_url: &mut ContentBlockerString,
) -> bool {
    abort_on_panic(|| {
        *redirect_type = string_to_ffi(String::new());
        *redirect_body = string_to_ffi(String::new());
        *rewritten_url = string_to_ffi(String::new());
        let Some(engine) = engine else {
            return false;
        };
        let (Some(url), Some(source_url), Some(request_type)) = (as_str(url), as_str(source_url), as_str(request_type))
        else {
            return false;
        };
        let Ok(request) = adblock::request::Request::new(url, source_url, request_type, "") else {
            return false;
        };

        let result = engine.engine.check_network_request(&request);
        if !result.should_block() {
            if let Some(url) = result.rewritten_url {
                *rewritten_url = string_to_ffi(url);
            }
            return false;
        }
        // NB: The engine gives the resource as `data:<type>;base64,<body>`.
        if let Some(redirect) = result.redirect.as_deref()
            && let Some(rest) = redirect.strip_prefix("data:")
            && let Some((mime, body)) = rest.split_once(";base64,")
            && let Some(body) = base64_decode(body)
        {
            *redirect_type = string_to_ffi(mime.to_string());
            let body = Box::leak(body.into_boxed_slice());
            *redirect_body = ContentBlockerString {
                data: if body.is_empty() { std::ptr::null_mut() } else { body.as_mut_ptr() },
                length: body.len(),
            };
        }
        true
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
pub extern "C" fn rust_content_blocker_generic_cosmetic_selectors(
    engine: Option<&ContentBlockerEngine>,
    url: ak::Span<'_, u8>,
    classes: ak::Span<'_, u8>,
    ids: ak::Span<'_, u8>,
) -> FfiGenericCosmeticSelectors {
    abort_on_panic(|| {
        let Some(engine) = engine else {
            return FfiGenericCosmeticSelectors::NamedByNoRule;
        };
        // NB: What cannot be read was not looked up, so nobody may remember that no rule names it.
        let Some(url) = as_str(url) else {
            return FfiGenericCosmeticSelectors::ExceptedByPage;
        };
        let Some(classes) = as_str(classes) else {
            return FfiGenericCosmeticSelectors::ExceptedByPage;
        };
        let Some(ids) = as_str(ids) else {
            return FfiGenericCosmeticSelectors::ExceptedByPage;
        };

        let classes: Vec<_> = classes.lines().collect();
        let ids: Vec<_> = ids.lines().collect();
        generic_cosmetic_selectors_for_url(engine, url, &classes, &ids)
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

#[cfg(test)]
mod tests {
    use super::*;

    fn engine(rules: &str) -> ContentBlockerEngine {
        let rules = PreparedRules::new(rules);
        ContentBlockerEngine {
            engine: engine_for_rules(&rules),
            generic_selector_list_rules: GenericSelectorListRules::default(),
            generic_exceptions: LastGenericExceptions::default(),
        }
    }

    #[test]
    fn generic_selectors_are_needed_only_where_the_page_does_not_except_them() {
        let engine = engine("##.werbung\nausnahme.example#@#.werbung\n@@||ohne.example^$generichide\n");
        let needs = |url: &str, class: &str| {
            generic_cosmetic_selectors_for_url(&engine, url, &[class], &[]) == FfiGenericCosmeticSelectors::HiddenOnPage
        };
        assert!(needs("https://normal.example/", "werbung"));
        assert!(!needs("https://normal.example/", "inhalt"));
        assert!(!needs("https://ausnahme.example/", "werbung"));
        assert!(!needs("https://ohne.example/", "werbung"));
        assert!(needs("https://normal.example/seite", "werbung"));
    }

    #[test]
    fn trusted_scriptlets_only_run_from_trusted_lists() {
        let rule = "example.com##+js(trusted-set-constant, foo, bar)\n";
        let untrusted = engine(rule);
        assert!(!page_script_for_url(&untrusted, "https://example.com/").contains("trustedSetConstant"));

        let trusted = engine(&format!("{TRUSTED_BEGIN}\n{rule}{TRUSTED_END}\n"));
        assert!(page_script_for_url(&trusted, "https://example.com/").contains("trustedSetConstant"));

        // A marker that is not a whole line does not count.
        let indented = engine(&format!(" {TRUSTED_BEGIN}\n{rule}"));
        assert!(!page_script_for_url(&indented, "https://example.com/").contains("trustedSetConstant"));
    }

    #[test]
    fn untrusted_scriptlets_run_from_any_list() {
        let plain = engine("example.com##+js(set, foo, false)\n");
        assert!(page_script_for_url(&plain, "https://example.com/").contains("setConstant"));
    }

    #[test]
    fn if_blocks_do_not_reach_past_a_list() {
        let rules = format!("!#if false\n{TRUSTED_BEGIN}\nexample.com##+js(trusted-set, a, b)\n{TRUSTED_END}\n");
        let engine = engine(&rules);
        assert!(page_script_for_url(&engine, "https://example.com/").contains("trustedSetConstant"));
    }

    #[test]
    fn redirects_load_a_resource() {
        let engine = engine("||ads.example^$script,redirect=noopjs\n||img.example^$image,redirect=1x1.gif\n");
        let request = adblock::request::Request::new("https://ads.example/a.js", "https://site.example/", "script", "").unwrap();
        let result = engine.engine.check_network_request(&request);
        assert!(result.should_block());
        let redirect = result.redirect.unwrap();
        assert!(redirect.starts_with("data:application/javascript;base64,"));
        let body = base64_decode(redirect.split_once(";base64,").unwrap().1).unwrap();
        assert_eq!(body, b"(function() {})();");

        let request = adblock::request::Request::new("https://img.example/p.gif", "https://site.example/", "image", "").unwrap();
        let result = engine.engine.check_network_request(&request);
        let body = base64_decode(result.redirect.unwrap().split_once(";base64,").unwrap().1).unwrap();
        assert!(body.starts_with(b"GIF89a"));
    }

    #[test]
    fn removeparam_takes_tracking_parameters_out() {
        let engine = engine("$removeparam=utm_source\n||shop.example^$removeparam=fbclid\n@@||keep.example^$removeparam\n");
        let check = |url: &str, kind: &str| {
            let request = adblock::request::Request::new(url, "https://site.example/", kind, "").unwrap();
            engine.engine.check_network_request(&request)
        };
        let result = check("https://news.example/a?id=4&utm_source=x#top", "document");
        assert!(!result.should_block());
        assert_eq!(result.rewritten_url.as_deref(), Some("https://news.example/a?id=4#top"));
        assert_eq!(check("https://shop.example/p?fbclid=1", "document").rewritten_url.as_deref(), Some("https://shop.example/p"));
        assert_eq!(check("https://other.example/p?fbclid=1", "document").rewritten_url, None);
        assert_eq!(check("https://news.example/a?id=4", "document").rewritten_url, None);
    }

    #[test]
    fn adshield_loaders_are_blocked_where_they_show_ads_again() {
        let engine = engine("! nothing\n");
        let blocked = |url: &str, source: &str| {
            let request = adblock::request::Request::new(url, source, "script", "").unwrap();
            engine.engine.check_network_request(&request).should_block()
        };
        assert!(blocked("https://cash.fabulouskoala.com/mz2qg/kk7pw/wr7/E7-0X-b024fb56.js", "https://www.welt.de/"));
        assert!(blocked("https://seal.snowflakemoss.org/hn5/tx3/zr49/u_MPIi-c1f78843.js", "https://www.bild.de/"));
        assert!(blocked("https://0.stg.cash.fabulouskoala.com/x/y.js", "https://www.welt.de/"));
        assert!(!blocked("https://cash.fabulouskoala.com/mz2qg/kk7pw/wr7/E7-0X-b024fb56.js", "https://www.example.com/"));
        assert!(!blocked("https://www.welt.de/assets/bff-section/scripts/chunks/react.BA5QM5Sm.js", "https://www.welt.de/"));
    }

    #[test]
    fn browser_rules_are_always_there() {
        let engine = engine("! nothing\n");
        let resources = engine.engine.url_cosmetic_resources("https://www.welt.de/");
        assert!(resources.hide_selectors.contains(".c-ad-teaser"));
    }

    #[test]
    fn an_index_only_loads_in_the_browser_that_built_it() {
        let rules = ak::Span::new(&b"||ads.example^\n"[..]);
        let index = rust_content_blocker_build_index(rules);
        let bytes = unsafe { std::slice::from_raw_parts(index.data, index.length) }.to_vec();
        unsafe { rust_content_blocker_free_string(index.data, index.length) };
        let mut other = bytes.clone();
        assert!(engine_from_index(bytes.leak()).is_some());
        other[INDEX_MAGIC.len()] ^= 1;
        assert!(engine_from_index(other.leak()).is_none());
    }

    #[test]
    fn base64_round_trip() {
        for text in [&b""[..], b"a", b"ab", b"abc", b"abcd", b"\x00\xff\x10"] {
            assert_eq!(base64_decode(&base64_encode(text)).unwrap(), text);
        }
    }
}
