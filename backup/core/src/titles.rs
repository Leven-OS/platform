// SPDX-FileCopyrightText: 2026 Leven OS contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//! Reversible encoding of names exFAT and NTFS reject
use std::fmt::Write;

/// Longest exFAT/NTFS name in UTF-16 units, leaving room for our suffixes
const MAX_LENGTH: usize = 255 - 6;
/// Hash length for names that would collide
const FINGERPRINT: usize = 8;
const FORBIDDEN: &str = "\"*:<>?\\|%";
const RESERVED: [&str; 4] = ["CON", "PRN", "AUX", "NUL"];

fn code(v: &mut String, bytes: &[u8]) {
    for b in bytes {
        let _ = write!(v, "%{b:02X}");
    }
}

pub fn write(name: &[u8]) -> String {
    let mut v = String::new();
    for piece in name.utf8_chunks() {
        for z in piece.valid().chars() {
            if (z as u32) < 0x20 || z == '\u{7f}' || FORBIDDEN.contains(z) { code(&mut v, z.to_string().as_bytes()) } else { v.push(z) }
        }
        code(&mut v, piece.invalid());
    }
    if let Some(z) = v.chars().last().filter(|z| matches!(z, '.' | ' ')) {
        v.pop();
        code(&mut v, z.to_string().as_bytes());
    }
    let base = v.split('.').next().unwrap_or("").trim_end().to_ascii_uppercase();
    let port = |p: &str| base.strip_prefix(p).is_some_and(|c| c.len() == 1 && c != "0" && c.as_bytes()[0].is_ascii_digit());
    if RESERVED.contains(&base.as_str()) || port("COM") || port("LPT") {
        let first = v.remove(0);
        let mut n = String::new();
        code(&mut n, first.to_string().as_bytes());
        v.insert_str(0, &n);
    }
    v
}

pub fn read(written: &str) -> Vec<u8> {
    let b = written.as_bytes();
    let (mut v, mut i) = (vec![], 0);
    while i < b.len() {
        if b[i] == b'%' {
            if b.get(i + 1) == Some(&b'~') {
                i += 2 + FINGERPRINT;
                continue;
            }
            if let Some(n) = b.get(i + 1..i + 3).and_then(|h| std::str::from_utf8(h).ok()).and_then(|h| u8::from_str_radix(h, 16).ok()) {
                v.push(n);
                i += 3;
                continue;
            }
        }
        v.push(b[i]);
        i += 1;
    }
    v
}

/// Form by which the disk treats names as equal
pub fn composed(written: &str) -> String {
    written.chars().map(|z| { let mut u = z.to_uppercase(); if u.len() == 1 { u.next().unwrap() } else { z } }).collect()
}

/// Encodes one folder's names; colliding ones all get a stable suffix, None = too long
pub fn folder_encoding(names: &[Vec<u8>]) -> Vec<Option<String>> {
    let v: Vec<_> = names.iter().map(|j| write(j)).collect();
    let mut times = std::collections::HashMap::<String, u32>::new();
    for z in &v {
        *times.entry(composed(z)).or_default() += 1;
    }
    v.into_iter().zip(names).map(|(z, j)| {
        let z = if times[&composed(&z)] > 1 {
            let t = z.rfind('.').filter(|t| *t > 0).unwrap_or(z.len());
            format!("{}%~{}{}", &z[..t], &format!("{:x}", md5::compute(j))[..FINGERPRINT], &z[t..])
        } else { z };
        (z.encode_utf16().count() <= MAX_LENGTH).then_some(z)
    }).collect()
}
