// SPDX-FileCopyrightText: 2026 Leven OS contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//! Backed-up file list with checksums; main one local, two copies on disk
use std::collections::BTreeMap;
use std::fmt::Write as _;
use std::fs::{self, File};
use std::io::{self, Write};
use std::path::Path;

pub type Sum = [u8; 16];

#[derive(Debug, Clone, PartialEq, Eq, Default)]
pub struct Record {
    /// None = on disk, content not compared yet
    pub sum: Option<Sum>,
    pub extent: u64,
    pub mtime: (i64, i64),
    pub ctime: (i64, i64),
    pub ino: u64,
}
impl Record {
    pub fn matches(&self, m: &Record) -> bool {
        self.sum.is_some() && self.ino == m.ino && self.extent == m.extent && self.mtime == m.mtime && self.ctime == m.ctime
    }
    pub fn identical(&self) -> (u64, u64, i64, i64) {
        (self.ino, self.extent, self.mtime.0, self.mtime.1)
    }
}
/// Key is the encoded path inside the current folder
pub type List = BTreeMap<String, Record>;

pub fn hex(s: &Sum) -> String {
    s.iter().fold(String::new(), |mut v, b| { let _ = write!(v, "{b:02x}"); v })
}
fn from_hex(t: &str) -> Option<Sum> {
    let mut v = [0; 16];
    if t.len() != 32 || !t.is_ascii() {
        return None;
    }
    for (i, b) in v.iter_mut().enumerate() {
        *b = u8::from_str_radix(&t[2 * i..2 * i + 2], 16).ok()?;
    }
    Some(v)
}

/// Write beside, sync, rename, sync the folder
pub fn write_whole(destination: &Path, co: &[u8]) -> io::Result<()> {
    let beside = destination.with_extension("write");
    let mut f = File::create(&beside)?;
    f.write_all(co)?;
    f.sync_all()?;
    drop(f);
    fs::rename(&beside, destination)?;
    let _ = File::open(destination.parent().unwrap_or(Path::new("/"))).and_then(|d| d.sync_all());
    Ok(())
}

pub fn save(destination: &Path, s: &List) -> io::Result<()> {
    let mut t = String::from("backup 1\n");
    for (c, z) in s {
        let _ = writeln!(t, "{}\t{}\t{}\t{}\t{}\t{}\t{}\t{c}", z.sum.map_or("-".into(), |s| hex(&s)), z.extent, z.mtime.0, z.mtime.1, z.ctime.0, z.ctime.1, z.ino);
    }
    let _ = writeln!(t, "end {:x}", md5::compute(t.as_bytes()));
    write_whole(destination, t.as_bytes())
}
/// None = missing, truncated or damaged
pub fn cti(origin: &Path) -> Option<List> {
    let t = fs::read_to_string(origin).ok()?;
    let end = t.trim_end().rfind('\n')? + 1;
    if t[end..].trim_end() != format!("end {:x}", md5::compute(&t.as_bytes()[..end])) || !t.starts_with("backup 1\n") {
        return None;
    }
    t[9..end].lines().map(|r| {
        let mut d = r.splitn(8, '\t');
        let s = d.next()?;
        let mut c = || d.next()?.parse::<i64>().ok();
        let (extent, ms, mn, cs, cn) = (c()? as u64, c()?, c()?, c()?, c()?);
        let ino = d.next()?.parse().ok()?;
        Some((d.next()?.to_owned(), Record { sum: if s == "-" { None } else { Some(from_hex(s)?) }, extent, mtime: (ms, mn), ctime: (cs, cn), ino }))
    }).collect()
}
