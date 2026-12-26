// SPDX-FileCopyrightText: 2026 Leven OS contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//! History, newest last; written atomically and reread before each change

use crate::number::Number;
use std::fs::{self, DirBuilder, File, OpenOptions};
use std::io::{self, Read, Write};
use std::os::unix::fs::{DirBuilderExt, OpenOptionsExt};
use std::path::{Path, PathBuf};

const HEADER: &str = "calculator 1";
pub const MOST: usize = 200;

#[derive(Clone, PartialEq, Debug)]
pub struct Record {
    /// The decimal separator is always a dot, independent of language
    pub expression: String,
    pub result: Number,
    pub degree: bool,
}

pub struct History {
    folder: PathBuf,
    pub records: Vec<Record>,
    erased: Vec<Record>,
    pub saved: bool,
}

impl History {
    pub fn fresh_one(folder: &str) -> Self {
        let folder = PathBuf::from(folder);
        History { records: load(&folder), folder, erased: Vec::new(), saved: true }
    }
    fn alter(&mut self, change: impl FnOnce(&mut Vec<Record>)) {
        let result = (|| {
            DirBuilder::new().recursive(true).mode(0o700).create(&self.folder)?;
            let lockscreen = open_up(&self.folder.join("history.lockscreen"))?;
            lockscreen.lock()?;
            // If the last write failed, memory wins
            if self.saved {
                self.records = load(&self.folder);
            }
            Ok::<_, io::Error>(lockscreen)
        })();
        change(&mut self.records);
        let extra = self.records.len().saturating_sub(MOST);
        self.records.drain(..extra);
        self.saved = result.and_then(|held_lock| save(&self.folder, &self.records)).is_ok();
    }
    pub fn add(&mut self, z: Record) {
        if self.records.last() != Some(&z) {
            self.erased.clear();
            self.alter(|v| v.push(z));
        }
    }
    pub fn erase(&mut self, z: &Record) {
        self.alter(|v| if let Some(i) = v.iter().rposition(|x| x == z) { v.remove(i); });
    }
    pub fn erase_everything(&mut self) {
        let mut erased = Vec::new();
        self.alter(|v| erased = std::mem::take(v));
        self.erased = erased;
    }
    pub fn can_restore(&self) -> bool {
        !self.erased.is_empty()
    }
    pub fn undo(&mut self) {
        let mut erased = std::mem::take(&mut self.erased);
        self.alter(|v| { erased.append(v); *v = erased; });
    }
}

fn open_up(path: &Path) -> io::Result<File> {
    OpenOptions::new().write(true).create(true).truncate(false).mode(0o600).open(path)
}

fn load(folder: &Path) -> Vec<Record> {
    let mut data = Vec::new();
    let path = folder.join("history");
    match File::open(&path).and_then(|f| f.take(1 << 20).read_to_end(&mut data)) {
        Ok(_) => {}
        Err(_) => return Vec::new(),
    }
    let text = String::from_utf8_lossy(&data);
    let mut lines = text.lines();
    if lines.next() != Some(HEADER) {
        // Move a damaged or newer file aside, do not overwrite it
        let _ = fs::rename(&path, folder.join("history.poskozeno"));
        return Vec::new();
    }
    lines.filter_map(|r| {
        let mut d = r.split('\t');
        let (degree, result, expression) = (d.next()? == "S", Number::from_save(d.next()?)?, d.next()?);
        (expression.chars().count() <= crate::expression::MAX_LENGTH).then(|| Record { expression: expression.to_string(), result, degree })
    }).collect()
}

fn save(folder: &Path, records: &[Record]) -> io::Result<()> {
    let fresh_one = folder.join("history.fresh_one");
    let mut f = open_up(&fresh_one)?;
    f.set_len(0)?;
    let mut t = format!("{HEADER}\n");
    for z in records {
        t += &format!("{}\t{}\t{}\n", if z.degree { "S" } else { "R" }, z.result.to_save(), z.expression);
    }
    f.write_all(t.as_bytes())?;
    drop(f);
    fs::rename(fresh_one, folder.join("history"))
}
