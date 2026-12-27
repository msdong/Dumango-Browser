/*
 * Copyright (c) 2026-present, the Dumango developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

//! The bytes Mozilla's Remote Settings sign for a collection: the records sorted by id, with the collection's timestamp,
//! as canonical JSON (sorted keys, no spaces, non-ASCII characters escaped), after the "Content-Signature:" prefix.

use serde_json::Value;
use std::fmt::Write;

fn write_string(out: &mut String, text: &str) {
    out.push('"');
    for character in text.chars() {
        match character {
            '"' => out.push_str("\\\""),
            '\\' => out.push_str("\\\\"),
            '\n' => out.push_str("\\n"),
            '\r' => out.push_str("\\r"),
            '\t' => out.push_str("\\t"),
            '\u{08}' => out.push_str("\\b"),
            '\u{0c}' => out.push_str("\\f"),
            ' '..='~' => out.push(character),
            _ => {
                let mut units = [0u16; 2];
                for unit in character.encode_utf16(&mut units) {
                    let _ = write!(out, "\\u{unit:04x}");
                }
            }
        }
    }
    out.push('"');
}

fn write_value(out: &mut String, value: &Value) {
    match value {
        Value::Null => out.push_str("null"),
        Value::Bool(flag) => out.push_str(if *flag { "true" } else { "false" }),
        Value::Number(number) => {
            let _ = write!(out, "{number}");
        }
        Value::String(text) => write_string(out, text),
        Value::Array(items) => {
            out.push('[');
            for (i, item) in items.iter().enumerate() {
                if i > 0 {
                    out.push(',');
                }
                write_value(out, item);
            }
            out.push(']');
        }
        Value::Object(map) => {
            // NB: serde_json keeps the order of the server where another crate of the build turns on its "preserve_order"
            //     feature. The order of UTF-8 bytes is the order of code points.
            let mut entries: Vec<_> = map.iter().collect();
            entries.sort_unstable_by_key(|&(key, _)| key);
            out.push('{');
            for (i, (key, item)) in entries.into_iter().enumerate() {
                if i > 0 {
                    out.push(',');
                }
                write_string(out, key);
                out.push(':');
                write_value(out, item);
            }
            out.push('}');
        }
    }
}

/// The signed bytes of a changeset as the server sends it (`{"changes": [...], "timestamp": N, ...}`).
pub fn signed_payload(changeset: &[u8]) -> Option<Vec<u8>> {
    let changeset: Value = serde_json::from_slice(changeset).ok()?;
    let timestamp = changeset.get("timestamp")?.as_u64()?;
    let mut records: Vec<&Value> = changeset
        .get("changes")?
        .as_array()?
        .iter()
        .filter(|record| record.get("deleted").and_then(Value::as_bool) != Some(true))
        .collect();
    if records.iter().any(|record| record.get("id").and_then(Value::as_str).is_none()) {
        return None;
    }
    records.sort_by(|a, b| a["id"].as_str().cmp(&b["id"].as_str()));

    let mut out = String::from("Content-Signature:\0{\"data\":[");
    for (i, record) in records.iter().enumerate() {
        if i > 0 {
            out.push(',');
        }
        write_value(&mut out, record);
    }
    let _ = write!(out, "],\"last_modified\":\"{timestamp}\"}}");
    Some(out.into_bytes())
}
