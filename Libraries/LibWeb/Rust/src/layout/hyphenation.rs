/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

//! Automatic hyphenation for `hyphens: auto`, with Frank Liang's pattern algorithm and the patterns of the hyph-utf8
//! package (German, reformed spelling, and American English; see hyphenation/LICENSE.txt).
//!
//! A language's patterns are parsed on first use only, into a sorted table of about a megabyte for German, and stay
//! for the life of the process.

use std::sync::OnceLock;

// https://drafts.csswg.org/css-text-4/#hyphenate-limit-chars
// "auto: [...] The UA chooses a value that adapts to the situation." As other browsers do, words of fewer than five
// letters are left whole, and at least two letters stay on each side of a hyphen (three at the end of English words,
// as the patterns were made for).
const MINIMUM_WORD_LENGTH: usize = 5;

#[derive(Clone, Copy, Debug, PartialEq, Eq, Hash)]
#[repr(u8)]
pub(crate) enum HyphenationLanguage {
    German = 1,
    English = 2,
}

impl HyphenationLanguage {
    /// The language whose patterns hyphenate text in the language a BCP 47 tag names, if there are any.
    pub(crate) fn for_language_tag(tag: &[u16]) -> Option<Self> {
        let primary: String = char::decode_utf16(tag.iter().copied())
            .map_while(|c| c.ok())
            .take_while(|c| *c != '-' && *c != '_')
            .collect::<String>()
            .to_ascii_lowercase();
        match primary.as_str() {
            "de" | "deu" | "ger" | "gsw" => Some(Self::German),
            "en" | "eng" => Some(Self::English),
            _ => None,
        }
    }

    pub(crate) fn from_u8(value: u8) -> Option<Self> {
        match value {
            1 => Some(Self::German),
            2 => Some(Self::English),
            _ => None,
        }
    }
}

struct Entry {
    key_offset: u32,
    key_length: u16,
    values_offset: u32,
}

struct Patterns {
    keys: Vec<u8>,
    values: Vec<u8>,
    entries: Vec<Entry>,
    longest_key_in_chars: usize,
    left_minimum: usize,
    right_minimum: usize,
    exceptions: Vec<(String, Vec<usize>)>,
}

impl Patterns {
    fn parse(patterns: &str, exceptions: &str, left_minimum: usize, right_minimum: usize) -> Self {
        let mut keys = Vec::new();
        let mut values = Vec::new();
        let mut entries = Vec::new();
        let mut longest_key_in_chars = 0;
        for pattern in patterns.split_whitespace() {
            let key_offset = keys.len() as u32;
            let values_offset = values.len() as u32;
            let mut pending_value = 0u8;
            let mut key_chars = 0;
            for c in pattern.chars() {
                if let Some(digit) = c.to_digit(10) {
                    pending_value = digit as u8;
                } else {
                    values.push(pending_value);
                    pending_value = 0;
                    let mut buffer = [0u8; 4];
                    keys.extend_from_slice(c.encode_utf8(&mut buffer).as_bytes());
                    key_chars += 1;
                }
            }
            values.push(pending_value);
            longest_key_in_chars = longest_key_in_chars.max(key_chars);
            entries.push(Entry {
                key_offset,
                key_length: (keys.len() as u32 - key_offset) as u16,
                values_offset,
            });
        }
        let mut patterns = Self {
            keys,
            values,
            entries,
            longest_key_in_chars,
            left_minimum,
            right_minimum,
            exceptions: Vec::new(),
        };
        patterns.entries.sort_unstable_by(|a, b| patterns_key(&patterns.keys, a).cmp(patterns_key(&patterns.keys, b)));
        for exception in exceptions.split_whitespace() {
            let mut word = String::new();
            let mut positions = Vec::new();
            let mut letters = 0;
            for c in exception.chars() {
                if c == '-' {
                    positions.push(letters);
                } else {
                    word.push(c);
                    letters += 1;
                }
            }
            patterns.exceptions.push((word, positions));
        }
        patterns
    }

    fn values_for(&self, key: &str) -> Option<&[u8]> {
        let index = self
            .entries
            .binary_search_by(|entry| patterns_key(&self.keys, entry).cmp(key.as_bytes()))
            .ok()?;
        let entry = &self.entries[index];
        let length = key.chars().count() + 1;
        let start = entry.values_offset as usize;
        Some(&self.values[start..start + length])
    }

    /// The positions within `word` (lowercase, in characters) before which it may be hyphenated.
    fn hyphenation_points(&self, word: &[char]) -> Vec<usize> {
        let length = word.len();
        if length < MINIMUM_WORD_LENGTH.max(self.left_minimum + self.right_minimum) {
            return Vec::new();
        }
        if !self.exceptions.is_empty() {
            let text: String = word.iter().collect();
            if let Some((_, positions)) = self.exceptions.iter().find(|(exception, _)| *exception == text) {
                return positions.clone();
            }
        }

        // The word with a dot at each end, as the patterns mark the beginning and the end of a word.
        let mut dotted = String::with_capacity(length + 2);
        dotted.push('.');
        dotted.extend(word.iter());
        dotted.push('.');
        let boundaries: Vec<usize> = dotted
            .char_indices()
            .map(|(index, _)| index)
            .chain(std::iter::once(dotted.len()))
            .collect();
        let characters = boundaries.len() - 1;

        let mut points = vec![0u8; characters + 1];
        for start in 0..characters {
            let end_limit = characters.min(start + self.longest_key_in_chars);
            for end in start + 1..=end_limit {
                if let Some(values) = self.values_for(&dotted[boundaries[start]..boundaries[end]]) {
                    for (offset, value) in values.iter().enumerate() {
                        let point = &mut points[start + offset];
                        *point = (*point).max(*value);
                    }
                }
            }
        }

        // NB: points[i] belongs between dotted[i - 1] and dotted[i], so before word[i - 1].
        (self.left_minimum..=length - self.right_minimum)
            .filter(|position| points[position + 1] % 2 == 1)
            .collect()
    }
}

fn patterns_key<'a>(keys: &'a [u8], entry: &Entry) -> &'a [u8] {
    let start = entry.key_offset as usize;
    &keys[start..start + entry.key_length as usize]
}

fn patterns_for(language: HyphenationLanguage) -> &'static Patterns {
    static GERMAN: OnceLock<Patterns> = OnceLock::new();
    static ENGLISH: OnceLock<Patterns> = OnceLock::new();
    match language {
        HyphenationLanguage::German => GERMAN.get_or_init(|| {
            Patterns::parse(include_str!("hyphenation/hyph-de-1996.pat.txt"), "", 2, 2)
        }),
        HyphenationLanguage::English => ENGLISH.get_or_init(|| {
            Patterns::parse(
                include_str!("hyphenation/hyph-en-us.pat.txt"),
                include_str!("hyphenation/hyph-en-us.hyp.txt"),
                2,
                3,
            )
        }),
    }
}

/// The offsets within `text` (UTF-16) before which a word of it may be hyphenated. Only words of letters are
/// hyphenated, so a word with digits, a hyphen, an apostrophe or a character outside the Basic Multilingual Plane in it
/// stays whole, as does a word with a soft hyphen of its own, whose author chose where it breaks.
pub(crate) fn hyphenation_opportunities(text: &[u16], language: HyphenationLanguage) -> Vec<usize> {
    let mut opportunities = Vec::new();
    let mut index = 0;
    let mut word = Vec::new();
    while index < text.len() {
        if !is_word_letter(text[index]) {
            index += 1;
            continue;
        }
        let start = index;
        while index < text.len() && (is_word_letter(text[index]) || is_combining_mark(text[index])) {
            index += 1;
        }
        let end = index;
        // A word that runs into a character this does not hyphenate, such as a digit, a soft hyphen or an apostrophe,
        // is left whole.
        if end < text.len() && !ends_word(text, end) {
            while index < text.len() && !ends_word(text, index) {
                index += 1;
            }
            continue;
        }
        if start > 0 && !ends_word(text, start - 1) {
            continue;
        }
        if text[start..end].iter().any(|unit| is_combining_mark(*unit)) {
            continue;
        }
        word.clear();
        for unit in &text[start..end] {
            let c = char::from_u32(u32::from(*unit)).unwrap_or('\u{fffd}');
            let mut lower = c.to_lowercase();
            match (lower.next(), lower.next()) {
                (Some(l), None) => word.push(l),
                _ => word.push(c),
            }
        }
        let patterns = patterns_for(language);
        for position in patterns.hyphenation_points(&word) {
            opportunities.push(start + position);
        }
    }
    opportunities
}

fn is_word_letter(unit: u16) -> bool {
    if (0xd800..=0xdfff).contains(&unit) {
        return false;
    }
    char::from_u32(u32::from(unit)).is_some_and(|c| c.is_alphabetic())
}

fn is_combining_mark(unit: u16) -> bool {
    (0x0300..=0x036f).contains(&unit)
}

/// Whether the character at `index` ends a word on either side, as whitespace and most punctuation do.
fn ends_word(text: &[u16], index: usize) -> bool {
    let unit = text[index];
    if (0xd800..=0xdfff).contains(&unit) || unit == 0xad {
        return false;
    }
    let Some(c) = char::from_u32(u32::from(unit)) else {
        return false;
    };
    if c.is_alphanumeric() {
        return false;
    }
    match c {
        // NB: A hyphen or an apostrophe within a word makes it a compound or a contraction, which stays whole, as do
        //     the parts of addresses.
        '-' | '\'' | '\u{2019}' | '\u{2010}' | '\u{2011}' | '_' | '/' | '@' | '\\' | '=' | '&' | '#' | '%' => false,
        // A period or a colon ends a sentence, but not the part of an address or an abbreviation that a letter follows.
        '.' | ':' => !text.get(index + 1).is_some_and(|next| is_word_letter(*next) || (*next as u32) < 0x80 && (*next as u8).is_ascii_digit()),
        _ => true,
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    fn hyphenate(text: &str, language: HyphenationLanguage) -> String {
        let units: Vec<u16> = text.encode_utf16().collect();
        let opportunities = hyphenation_opportunities(&units, language);
        let mut result = String::new();
        for (index, unit) in units.iter().enumerate() {
            if opportunities.contains(&index) {
                result.push('-');
            }
            result.push(char::from_u32(u32::from(*unit)).unwrap());
        }
        result
    }

    #[test]
    fn hyphenates_german_words() {
        assert_eq!(hyphenate("Silbentrennung", HyphenationLanguage::German), "Sil-ben-tren-nung");
        assert_eq!(hyphenate("Donaudampfschifffahrt", HyphenationLanguage::German), "Do-nau-dampf-schiff-fahrt");
        assert_eq!(hyphenate("Haus", HyphenationLanguage::German), "Haus");
    }

    #[test]
    fn hyphenates_english_words() {
        assert_eq!(hyphenate("hyphenation", HyphenationLanguage::English), "hy-phen-ation");
        assert_eq!(hyphenate("table", HyphenationLanguage::English), "ta-ble");
        assert_eq!(hyphenate("project", HyphenationLanguage::English), "project");
    }

    #[test]
    fn leaves_words_with_digits_hyphens_and_soft_hyphens_whole() {
        assert_eq!(hyphenate("Silbentrennung2026", HyphenationLanguage::German), "Silbentrennung2026");
        assert_eq!(hyphenate("Bahn-Silbentrennung", HyphenationLanguage::German), "Bahn-Silbentrennung");
        assert_eq!(hyphenate("Silben\u{ad}trennung", HyphenationLanguage::German), "Silben\u{ad}trennung");
    }

    #[test]
    fn hyphenates_each_word_of_a_text() {
        assert_eq!(
            hyphenate("Die Silbentrennung funktioniert.", HyphenationLanguage::German),
            "Die Sil-ben-tren-nung funk-tio-niert."
        );
    }

    #[test]
    fn reads_the_language_of_a_tag() {
        let tag = |s: &str| s.encode_utf16().collect::<Vec<u16>>();
        assert_eq!(HyphenationLanguage::for_language_tag(&tag("de-DE")), Some(HyphenationLanguage::German));
        assert_eq!(HyphenationLanguage::for_language_tag(&tag("en")), Some(HyphenationLanguage::English));
        assert_eq!(HyphenationLanguage::for_language_tag(&tag("fr")), None);
    }
}
