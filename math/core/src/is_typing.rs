// SPDX-FileCopyrightText: 2026 Leven OS contributors
// SPDX-License-Identifier: GPL-3.0-or-later

use crate::most::Adjustment;
use crate::expression::{number_end, known_word};

fn is_operator(c: char) -> bool {
    matches!(c, '+' | '−' | '×' | '÷' | '^')
}
fn in_number(c: char) -> bool {
    c.is_ascii_digit() || c == ',' || c == '.'
}
/// An operator or % may follow; the letter i ends a typed "pi"
fn ends_with_value(c: Option<&char>) -> bool {
    c.is_some_and(|c| in_number(*c) || matches!(c, ')' | 'π' | 'e' | 'i' | '%' | '!' | '²' | '³'))
}
fn operator_begin(z: &[char]) -> usize {
    let mut i = z.len();
    loop {
        if i > 0 && is_operator(z[i - 1]) {
            i -= 1;
        } else if z[..i].ends_with(&['m', 'o', 'd']) {
            i -= 3;
        } else {
            return i;
        }
    }
}
fn open_brackets(z: &[char]) -> i32 {
    z.iter().fold(0, |n, c| match c { '(' => n + 1, ')' => (n - 1).max(0), _ => n })
}

/// Key or button: the selection od–po is replaced by the returned text
pub fn keystroke(text: &str, od: usize, po: usize, key_cap: &str, decimal_mark: char) -> Adjustment {
    let z: Vec<char> = text.chars().collect();
    let po = po.min(z.len());
    let od = od.min(po);
    let pred = &z[..od];
    let latest = pred.last();
    let insert = |od: usize, s: &str| Adjustment { od, po, to_insert: s.to_string() };
    let nothing = || Adjustment { od: po, po, to_insert: String::new() };
    match key_cap {
        "erase" if od < po => insert(od, ""),
        "erase" => {
            let word = |end: usize| end - pred[..end].iter().rev().take_while(|c| c.is_ascii_alphabetic()).count();
            let beginning = if latest == Some(&'(') { word(od - 1) } else if pred.ends_with(&['m', 'o', 'd']) { od - 3 } else { od.saturating_sub(1) };
            insert(beginning, "")
        }
        k if k.len() == 1 && k.as_bytes()[0].is_ascii_digit() => {
            let lone_zero = latest == Some(&'0') && !pred[..od - 1].last().is_some_and(|c| in_number(*c) || *c == 'E');
            if lone_zero && !z.get(po).is_some_and(|c| in_number(*c)) { insert(od - 1, k) } else { insert(od, k) }
        }
        "," | "." => {
            let to_left = pred.iter().rev().take_while(|c| in_number(**c)).count();
            let number = pred[od - to_left..].iter().chain(z[po..].iter().take_while(|c| in_number(**c)));
            if number.clone().any(|c| !c.is_ascii_digit()) || pred[..od - to_left].last() == Some(&'E') {
                nothing()
            } else {
                insert(od, &if to_left == 0 { format!("0{decimal_mark}") } else { decimal_mark.to_string() })
            }
        }
        "−" | "-" | "–" => match latest {
            Some('+') => insert(od - 1, "−"),
            Some('−') => nothing(),
            _ => insert(od, "−"),
        },
        "+" | "×" | "*" | "·" | "÷" | "/" | ":" | "^" | "mod" => {
            let k = match key_cap { "*" | "·" => "×", "/" | ":" => "÷", k => k };
            let i = operator_begin(pred);
            // At the start or after a parenthesis an operator has nothing to join
            if ends_with_value(pred[..i].last()) { insert(i, k) } else { nothing() }
        }
        "%" | "!" | "²" | "³" | "^(−1)" => if ends_with_value(latest) { insert(od, key_cap) } else { nothing() },
        "()" => insert(od, if ends_with_value(latest) && open_brackets(pred) > 0 { ")" } else { "(" }),
        ")" => if open_brackets(pred) > 0 { insert(od, ")") } else { nothing() },
        "E" => {
            let beginning = od - pred.iter().rev().take_while(|c| in_number(**c)).count();
            let is_possible = beginning < od && pred[..beginning].last() != Some(&'E') && !z.get(po).is_some_and(|c| in_number(*c));
            if is_possible { insert(od, "E") } else { nothing() }
        }
        "(" | "π" | "√" | "∛" => insert(od, key_cap),
        k if k.strip_suffix('(').is_some_and(known_word) => insert(od, k),
        k if k.len() == 1 && k.as_bytes()[0].is_ascii_alphabetic() => insert(od, &k.to_ascii_lowercase()),
        _ => nothing(),
    }
}

/// Clipboard text as an expression, e.g. "1 234,50" or "1,234.5"; empty = nothing to compute
pub fn pasted(text: &str, decimal_mark: char) -> String {
    let z: Vec<char> = text.chars().take(2000).map(|c| match c {
        c if c.is_whitespace() || c == '\u{202f}' => ' ',
        '*' | '·' => '×',
        '/' | ':' => '÷',
        '-' | '–' => '−',
        '’' => '\'',
        c => c,
    }).collect();
    let (mut v, mut i, mut trailing_junk, mut is_counting) = (String::new(), 0, false, false);
    while i < z.len() {
        let c = z[i];
        let number_begin = c.is_ascii_digit() || (in_number(c) && z.get(i + 1).is_some_and(char::is_ascii_digit));
        let end = if number_begin {
            inserted_end(&z, i)
        } else if c.is_alphabetic() && c != 'π' {
            i + z[i..].iter().take_while(|c| c.is_alphabetic()).count()
        } else {
            i + 1
        };
        let word: String = z[i..end].iter().collect::<String>().to_lowercase();
        let band = match c {
            ' ' => None,
            _ if number_begin => Some(cleanup_number(&z[i..end], decimal_mark)),
            _ if end - i > 1 || c.is_alphabetic() => (c == 'π' || known_word(&word)).then_some(word),
            '(' | ')' | '√' | '∛' | '!' | '%' | '²' | '³' | '−' => Some(c.to_string()),
            '+' | '×' | '÷' | '^' => if v.is_empty() { None } else { Some(c.to_string()) },
            _ => None,
        };
        match band {
            Some(_) if trailing_junk && !number_begin && !matches!(c, '(' | '√' | '+' | '×' | '÷') => {}
            // Dropping a currency word as in "5 CZK + 3" would change the meaning
            Some(_) if trailing_junk => return String::new(),
            Some(s) => {
                is_counting |= number_begin || matches!(s.as_str(), "π" | "pi" | "e");
                v += &s;
            }
            None if c != ' ' && !v.is_empty() => trailing_junk = true,
            None => {}
        }
        i = end;
    }
    if is_counting { v } else { String::new() }
}

fn inserted_end(z: &[char], od: usize) -> usize {
    let mut i = od;
    let is_digit = |i: usize| z.get(i).is_some_and(char::is_ascii_digit);
    while i < z.len() {
        let group = is_digit(i + 1) && is_digit(i + 2) && is_digit(i + 3) && !is_digit(i + 4);
        if !(is_digit(i) || (matches!(z[i], '.' | ',') && is_digit(i + 1)) || (matches!(z[i], ' ' | '\'') && group)) {
            break;
        }
        i += 1;
    }
    if matches!(z.get(i), Some('e' | 'E')) {
        let j = i + 1 + usize::from(matches!(z.get(i + 1), Some('−' | '+')));
        if is_digit(j) {
            return j + z[j..].iter().take_while(|c| c.is_ascii_digit()).count();
        }
    }
    i
}

fn cleanup_number(z: &[char], decimal_mark: char) -> String {
    let s: String = z.iter().filter(|c| !matches!(c, ' ' | '\'')).collect();
    let (s, moc) = s.split_once(['e', 'E']).map_or((s.as_str(), ""), |(a, b)| (a, b));
    let (dot_count, comma_count) = (s.matches('.').count(), s.matches(',').count());
    let separator = if dot_count > 0 && comma_count > 0 {
        // The last one is the decimal separator
        s.rfind(['.', ',']).map(|i| s.as_bytes()[i] as char)
    } else if dot_count + comma_count == 1 {
        let c = if dot_count == 1 { '.' } else { ',' };
        // In English 1,234 is one thousand two hundred thirty-four
        let is_thousands = c == ',' && decimal_mark == '.' && s.find(',').is_some_and(|i| i > 0 && i < 4 && s.len() - i == 4);
        (!is_thousands).then_some(c)
    } else {
        None
    };
    let mut v: String = s.chars().filter_map(|c| if Some(c) == separator { Some(decimal_mark) } else { c.is_ascii_digit().then_some(c) }).collect();
    if !moc.is_empty() {
        v.push('E');
        v += moc;
    }
    v
}

/// Per char: 0 number, 1 operator, 2 name; +4 thousands gap, +8 operator gap
pub fn design(text: &str) -> Vec<u8> {
    let z: Vec<char> = text.chars().collect();
    let mut v = vec![0u8; z.len()];
    let mut i = 0;
    while i < z.len() {
        if in_number(z[i]) {
            let end = number_end(&z, i);
            let whole_word = z[i..end].iter().take_while(|c| c.is_ascii_digit()).count();
            for j in 1..whole_word {
                if (whole_word - j) % 3 == 0 {
                    v[i + j - 1] |= 4;
                }
            }
            i = end.max(i + 1);
            continue;
        }
        if z[i].is_ascii_alphabetic() {
            let od = i;
            while i < z.len() && z[i].is_ascii_alphabetic() {
                v[i] = 2;
                i += 1;
            }
            if z[od..i] == ['m', 'o', 'd'] {
                v[od..i].fill(1);
                v[i - 1] |= 8;
                if od > 0 {
                    v[od - 1] = v[od - 1] & 3 | 8;
                }
            }
            continue;
        }
        v[i] = if matches!(z[i], 'π' | '²' | '³') { 0 } else { 1 };
        // No space after a sign: 5 × −3
        let joins = matches!(z[i], '+' | '−' | '×' | '÷') && i > 0 && ends_with_value(z.get(i - 1));
        if joins {
            v[i] |= 8;
        }
        if (joins || z[i] == '%') && i > 0 {
            v[i - 1] = v[i - 1] & 3 | if joins { 8 } else { 4 };
        }
        i += 1;
    }
    v
}

/// For the list: real spaces are inserted
pub fn pretty(text: &str) -> String {
    let mut v = String::new();
    for (c, kind) in text.chars().zip(design(text)) {
        v.push(c);
        if kind & 12 != 0 {
            v.push('\u{a0}');
        }
    }
    v
}
