// SPDX-FileCopyrightText: 2026 Leven OS contributors
// SPDX-License-Identifier: GPL-3.0-or-later

use crate::number::Number;

pub struct Write {
    pub text: String,
    pub exponent: String,
    /// Form the parser can read: 4.28E99, negative with "-"
    pub canonical: String,
    pub approximate: bool,
}

const MAX_DIGITS: i64 = 21;

pub fn write(c: &Number, decimal_mark: char, significant_digits: i64) -> Write {
    let z = c.cleaned();
    let fits = |c: &Number| c.rad() <= MAX_DIGITS && c.rad() >= -5;
    let whole = fits(&z) && z.digits().len() as i64 <= MAX_DIGITS;
    let d = if whole { z.clone() } else { z.round(if fits(&z) { z.rad().max(significant_digits) } else { significant_digits }) };
    let approximate = d.digits() != z.digits() || d.exponent() != z.exponent();
    let (digits, rad) = (d.digits(), d.rad());
    let (minus, canonical_minus) = if d.negative() { ("−", "-") } else { ("", "") };
    let (whole_word, fraction, exponent) = if d.zero() {
        ("0".into(), String::new(), String::new())
    } else if !fits(&d) {
        (digits[..1].to_string(), digits[1..].to_string(), (rad - 1).to_string())
    } else if rad <= 0 {
        ("0".into(), "0".repeat(-rad as usize) + &digits, String::new())
    } else {
        let padded = format!("{digits:0<breadth$}", breadth = rad as usize);
        (padded[..rad as usize].to_string(), padded[rad as usize..].to_string(), String::new())
    };
    let mut text = format!("{minus}{}", by_threes(&whole_word));
    let mut canonical = format!("{canonical_minus}{whole_word}");
    if !fraction.is_empty() {
        text.push(decimal_mark);
        text += &fraction;
        canonical.push('.');
        canonical += &fraction;
    }
    if !exponent.is_empty() {
        text += " × 10";
        canonical += "E";
        canonical += &exponent;
    }
    Write { text, exponent: exponent.replace('-', "−"), canonical, approximate }
}

fn by_threes(s: &str) -> String {
    let mut v = String::new();
    for (i, c) in s.chars().enumerate() {
        if i > 0 && (s.len() - i) % 3 == 0 {
            v.push('\u{a0}');
        }
        v.push(c);
    }
    v
}
