// SPDX-FileCopyrightText: 2026 Leven OS contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//! Unit conversions with exact ratios by definition, divide last

use crate::number::Number;
use crate::most::Failure;

/// base = (value + offset) × multiplier ÷ divisor
struct Unit(&'static str, &'static str, &'static str, &'static str);
const fn j(code: &'static str, multiple: &'static str) -> Unit {
    Unit(code, "0", multiple, "1")
}

const CATEGORY: &[(&str, &[Unit])] = &[
    ("len", &[j("mm", "0.001"), j("cm", "0.01"), j("dm", "0.1"), j("m", "1"), j("km", "1000"), j("in", "0.0254"), j("ft", "0.3048"), j("yd", "0.9144"), j("mi", "1609.344"), j("nmi", "1852")]),
    ("mass", &[j("mg", "0.000001"), j("g", "0.001"), j("dkg", "0.01"), j("kg", "1"), j("q", "100"), j("t", "1000"), j("oz", "0.028349523125"), j("lb", "0.45359237"), j("st", "6.35029318"), j("ct", "0.0002")]),
    ("temperature", &[Unit("C", "273.15", "1", "1"), Unit("F", "459.67", "5", "9"), Unit("K", "0", "1", "1")]),
    ("volume", &[j("ml", "0.001"), j("cl", "0.01"), j("dl", "0.1"), j("l", "1"), j("hl", "100"), j("m3", "1000"), j("floz", "0.0295735295625"), j("cup", "0.2365882365"), j("pt", "0.473176473"), j("gal", "3.785411784")]),
    ("area", &[j("mm2", "0.000001"), j("cm2", "0.0001"), j("m2", "1"), j("ar", "100"), j("ha", "10000"), j("km2", "1000000"), j("in2", "0.00064516"), j("ft2", "0.09290304"), j("ac", "4046.8564224"), j("mi2", "2589988.110336")]),
    ("speed", &[j("ms", "1"), Unit("kmh", "0", "1", "3.6"), j("mph", "0.44704"), Unit("kn", "0", "1852", "3600"), j("fts", "0.3048")]),
    ("time", &[j("us", "0.000001"), j("mss", "0.001"), j("s", "1"), j("min", "60"), j("h", "3600"), j("d", "86400"), j("week", "604800"), j("year", "31536000")]),
    ("data", &[j("bit", "0.125"), j("B", "1"), j("kB", "1000"), j("MB", "1000000"), j("GB", "1000000000"), j("TB", "1000000000000"), j("KiB", "1024"), j("MiB", "1048576"), j("GiB", "1073741824"), j("TiB", "1099511627776")]),
];

pub fn category() -> Vec<String> {
    CATEGORY.iter().map(|k| k.0.to_string()).collect()
}
pub fn units(category: &str) -> Vec<String> {
    CATEGORY.iter().filter(|k| k.0 == category).flat_map(|k| k.1.iter().map(|j| j.0.to_string())).collect()
}

pub fn convert(v: &Number, category: &str, z: &str, na: &str) -> Result<Number, Failure> {
    let units = CATEGORY.iter().find(|k| k.0 == category).map_or(&[][..], |k| k.1);
    let find = |code: &str| units.iter().find(|j| j.0 == code).ok_or(Failure::UnknownOnes);
    let (a, b, c) = (find(z)?, find(na)?, Number::from_text);
    let with_offset = v.plus(&c(a.1)?);
    if category == "temperature" && with_offset.negative() {
        return Err(Failure::AbsoluteZero);
    }
    let numerator = with_offset.times(&c(a.2)?).times(&c(b.3)?);
    numerator.divided_by(&c(a.3)?.times(&c(b.2)?))?.minus(&c(b.1)?).check_now()
}
