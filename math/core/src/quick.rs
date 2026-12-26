// SPDX-FileCopyrightText: 2026 Leven OS contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//! A calculation or conversion typed into search; rather nothing than a wrong answer

use crate::most::Quick;
use crate::{conversions, is_typing, expression, write, SIGNIFICANT_DIGITS, CONVERSION_DIGITS};

/// Category, code in conversions.rs, symbol, default target, spellings (lowercase, no diacritics)
struct Words(&'static str, &'static str, &'static str, &'static str, &'static str);
const UNITS: &[Words] = &[
    Words("len", "mm", "mm", "", "mm milimetr milimetry milimetru milimetrech millimeter millimeters millimetre millimetres"),
    Words("len", "cm", "cm", "", "cm centimetr centimetry centimetru centimetrech centimeter centimeters centimetre centimetres"),
    Words("len", "dm", "dm", "", "dm decimetr decimetry decimetru"),
    Words("len", "m", "m", "", "m metr metry metru metrech meter meters metre metres"),
    Words("len", "km", "km", "", "km kilometr kilometry kilometru kilometrech kilometer kilometers kilometre kilometres"),
    Words("len", "in", "in", "cm", "in \" palec palce palcu palcich inch inches"),
    Words("len", "ft", "ft", "m", "ft stopa stopy stop stopu stopach foot feet"),
    Words("len", "yd", "yd", "m", "yd yard yardy yardu yards"),
    Words("len", "mi", "mi", "km", "mi mile mil mili milich miles"),
    Words("len", "nmi", "nmi", "km", "nmi"),
    Words("mass", "mg", "mg", "", "mg miligram miligramy miligramu milligram milligrams"),
    Words("mass", "g", "g", "", "g gram gramy gramu gramech grams"),
    Words("mass", "dkg", "dkg", "", "dkg dag deka dek dekagram dekagramu"),
    Words("mass", "kg", "kg", "", "kg kilo kila kil kilogram kilogramy kilogramu kilogramech kilograms"),
    Words("mass", "q", "q", "", "q metrak metraky metraku"),
    Words("mass", "t", "t", "", "t tuna tuny tun tunu tunach tonne tonnes"),
    Words("mass", "oz", "oz", "g", "oz unce unci uncich ounce ounces"),
    Words("mass", "lb", "lb", "kg", "lb lbs libra libry liber libru librach pound pounds"),
    Words("mass", "ct", "ct", "", "ct karat karaty karatu carat carats"),
    Words("temperature", "C", "°C", "", "c °c celsius celsia celsiu stupnu celsia|stupne celsia|stupen celsia"),
    Words("temperature", "F", "°F", "C", "f °f fahrenheit fahrenheita fahrenheitu fahrenheity stupnu fahrenheita|stupne fahrenheita"),
    Words("temperature", "K", "K", "", "k kelvin kelviny kelvinu"),
    Words("volume", "ml", "ml", "", "ml mililitr mililitry mililitru milliliter milliliters"),
    Words("volume", "cl", "cl", "", "cl centilitr centilitry centilitru"),
    Words("volume", "dl", "dl", "", "dl deci decilitr decilitry decilitru"),
    Words("volume", "l", "l", "", "l litr litry litru litrech liter liters litre litres"),
    Words("volume", "hl", "hl", "", "hl hektolitr hektolitry hektolitru"),
    Words("volume", "m3", "m³", "", "m3 kubik kubiky kubiku metr krychlovy|metry krychlove|metru krychlovych"),
    Words("volume", "floz", "fl oz", "ml", "floz fl oz"),
    Words("volume", "cup", "cup", "ml", "cup cups"),
    Words("volume", "pt", "pt", "l", "pt pinta pinty pint pintu pints"),
    Words("volume", "gal", "gal", "l", "gal galon galony galonu galonech gallon gallons"),
    Words("area", "mm2", "mm²", "", "mm2"),
    Words("area", "cm2", "cm²", "", "cm2"),
    Words("area", "m2", "m²", "", "m2 metr ctverecni|metry ctverecni|metru ctverecnich"),
    Words("area", "ar", "a", "", "ar ary aru arech"),
    Words("area", "ha", "ha", "", "ha hektar hektary hektaru hektarech hectare hectares"),
    Words("area", "km2", "km²", "", "km2"),
    Words("area", "ft2", "ft²", "m2", "ft2 sqft"),
    Words("area", "ac", "ac", "ha", "ac akr akry akru acre acres"),
    Words("speed", "ms", "m/s", "", "m/s"),
    Words("speed", "kmh", "km/h", "", "km/h kmh km/hod kph"),
    Words("speed", "mph", "mph", "kmh", "mph"),
    Words("speed", "kn", "kn", "kmh", "kn uzel uzly uzlu knot knots"),
    Words("time", "mss", "ms", "", "ms milisekunda milisekundy milisekund"),
    Words("time", "s", "s", "", "s sekunda sekundy sekund sekundach second seconds"),
    Words("time", "min", "min", "", "min minuta minuty minut minutach minute minutes"),
    Words("time", "h", "h", "", "h hod hodina hodiny hodin hodinach hour hours"),
    Words("time", "d", "d", "", "d den dny dni dnu dnech day days"),
    Words("time", "week", "týd.", "", "tyden tydny tydnu tydnech week weeks"),
    Words("data", "kB", "kB", "", "kb"),
    Words("data", "MB", "MB", "", "mb mega megabajt megabajtu megabyte megabytes"),
    Words("data", "GB", "GB", "", "gb giga gigabajt gigabajtu gigabyte gigabytes"),
    Words("data", "TB", "TB", "", "tb tera terabajt terabajtu terabyte terabytes"),
    Words("data", "KiB", "KiB", "", "kib"),
    Words("data", "MiB", "MiB", "", "mib"),
    Words("data", "GiB", "GiB", "", "gib"),
    Words("data", "TiB", "TiB", "", "tib"),
];

fn simplify(s: &str) -> String {
    s.trim().to_lowercase().chars().map(|c| match c {
        'á' => 'a', 'č' => 'c', 'ď' => 'd', 'é' | 'ě' => 'e', 'í' => 'i', 'ň' => 'n', 'ó' => 'o', 'ř' => 'r',
        'š' => 's', 'ť' => 't', 'ú' | 'ů' => 'u', 'ý' => 'y', 'ž' => 'z', '²' => '2', '³' => '3', c => c,
    }).collect()
}

fn unit(s: &str) -> Option<&'static Words> {
    let s = simplify(s);
    let s = s.strip_prefix("° ").map_or(s.clone(), |z| format!("°{z}"));
    if s.is_empty() {
        return None;
    }
    // Multi-word forms are separated by a pipe, the last word before it belongs to them
    UNITS.iter().find(|j| if s.contains(' ') { j.4.split('|').any(|v| v == s || v.ends_with(&format!(" {s}"))) } else { j.4.split([' ', '|']).any(|v| v == s) && !matches!(s.as_str(), "stupnu" | "degree" | "degree" | "fl" | "krychlovy" | "krychlove" | "krychlovych" | "ctverecni" | "ctverecnich") })
}

/// Drop thousands spaces, x and "% z" become times; None = two adjacent numbers
fn modify(s: &str) -> Option<String> {
    let z: Vec<char> = s.trim().trim_end_matches('=').trim_end().chars().map(|c| if c.is_whitespace() { ' ' } else { c }).collect();
    let (mut v, mut i) = (String::new(), 0);
    while i < z.len() {
        let c = z[i];
        let pred = v.chars().last();
        if c == ' ' {
            let further = z[i..].iter().position(|c| *c != ' ').map_or(z.len(), |n| i + n);
            let digit_count = z[further..].iter().take_while(|c| c.is_ascii_digit()).count();
            if pred.is_some_and(|c| c.is_ascii_digit()) && digit_count > 0 && digit_count != 3 {
                return None;
            }
            i = further;
            continue;
        }
        if pred == Some('%') && c.is_alphabetic() {
            let word: String = z[i..].iter().take_while(|c| c.is_alphabetic()).collect();
            if !matches!(word.to_lowercase().as_str(), "z" | "ze" | "of") {
                return None;
            }
            v.push('×');
            i += word.chars().count();
            continue;
        }
        if matches!(c, 'x' | 'X') && pred.is_some_and(|c| c.is_ascii_digit() || c == ')') && z[i + 1..].iter().find(|c| **c != ' ').is_some_and(|c| c.is_ascii_digit() || *c == '(') {
            v.push('×');
        } else {
            v.push(c);
        }
        i += 1;
    }
    Some(v)
}

/// 2026-12-25, 12/2026, 14:30, 608-123-456, 01-02
fn not_example(s: &str) -> bool {
    let s = s.trim();
    ['-', '/', ':'].iter().any(|o| {
        let parts: Vec<&str> = s.split(*o).collect();
        parts.len() > 1
            && parts.iter().all(|c| !c.is_empty() && c.chars().all(|c| c.is_ascii_digit()))
            && (*o == ':' || parts.len() > 2 || parts.iter().any(|c| c.len() > 1 && c.starts_with('0') || c.len() == 4 && (c.starts_with("19") || c.starts_with("20"))))
    })
}

fn compute(s: &str) -> Option<(String, crate::number::Number)> {
    let v = modify(s)?;
    if !v.chars().any(|c| c.is_ascii_digit()) {
        return None;
    }
    expression::compute(&v, true, &|_| None).ok().map(|c| (v, c))
}

fn ven(to_left: &str, c: &crate::number::Number, marker: &str, decimal_mark: char, significant_digits: i64) -> Quick {
    let z = write::write(c, decimal_mark, significant_digits);
    let moc: String = z.exponent.chars().map(|c| match c { '0' => '⁰', '1' => '¹', '2' => '²', '3' => '³', '4' => '⁴', '5' => '⁵', '6' => '⁶', '7' => '⁷', '8' => '⁸', '9' => '⁹', _ => '⁻' }).collect();
    let equals_sign = if z.approximate { '≈' } else { '=' };
    let space = if marker.is_empty() { "" } else { "\u{a0}" };
    Quick { je: true, text: format!("{to_left} {equals_sign} {}{moc}{space}{marker}", z.text), bare: z.canonical.replace('.', &decimal_mark.to_string()) }
}

fn local_time(expression: &str, decimal_mark: char) -> String {
    is_typing::pretty(&expression.replace(['.', ','], &decimal_mark.to_string()).replace('*', "×").replace('/', "÷").replace('-', "−"))
}

fn conversion(text: &str, decimal_mark: char) -> Option<Quick> {
    let words: Vec<&str> = text.split_whitespace().collect();
    let attempt = |to_left: &str, goal: Option<&'static Words>| -> Option<Quick> {
        // Longest unit at the end first, for m2 and degrees Celsius
        for (p, _) in to_left.char_indices().skip(1) {
            let Some(z) = unit(&to_left[p..]) else { continue };
            let na = match goal {
                Some(c) => c,
                None if z.3.is_empty() => return None,
                None => UNITS.iter().find(|j| j.1 == z.3)?,
            };
            if z.0 != na.0 || z.1 == na.1 {
                return None;
            }
            let (v, c) = compute(&to_left[..p])?;
            let c = conversions::convert(&c, z.0, z.1, na.1).ok()?;
            return Some(ven(&format!("{}\u{a0}{}", local_time(&v, decimal_mark), z.2), &c, na.2, decimal_mark, CONVERSION_DIGITS));
        }
        None
    };
    for i in (1..words.len()).rev() {
        if matches!(simplify(words[i]).as_str(), "na" | "do" | "v" | "ve" | "je" | "in" | "to" | "=" | "→") {
            if let Some(goal) = unit(&words[i + 1..].join(" ")) {
                if let Some(r) = attempt(&words[..i].join(" "), Some(goal)) {
                    return Some(r);
                }
            }
        }
    }
    attempt(&words.join(" "), None)
}

fn example(text: &str, decimal_mark: char) -> Option<Quick> {
    let t = text.trim();
    if not_example(t) || (t.starts_with(char::is_alphabetic) && !t.contains('(')) {
        return None;
    }
    let (v, c) = compute(t)?;
    if !v.chars().skip(1).any(|c| "+-−*×·/÷:^!²³√∛(".contains(c)) && !v.contains("mod") && !v.starts_with(['√', '∛']) {
        return None;
    }
    Some(ven(&local_time(&v, decimal_mark), &c, "", decimal_mark, SIGNIFICANT_DIGITS))
}

pub fn quick(text: &str, decimal_mark: u8) -> Quick {
    let d = if decimal_mark == b',' { ',' } else { '.' };
    let nothing = Quick { je: false, text: String::new(), bare: String::new() };
    if text.len() > 200 || !text.contains(|c: char| c.is_ascii_digit()) {
        return nothing;
    }
    conversion(text, d).or_else(|| example(text, d)).unwrap_or(nothing)
}
