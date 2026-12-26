// SPDX-FileCopyrightText: 2026 Leven OS contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//! Restore from backup, writes nothing to the backup disk
use crate::run::{open_up, sum_up};
use crate::list::{self, List};
use crate::{titles, Reason, End, Progress, Fault, CURRENT, PART, NEWER, INTERNAL};
use rustix::fs::{self as rfs, RenameFlags, CWD};
use std::collections::BTreeMap;
use std::ffi::OsStr;
use std::fs::{self, OpenOptions};
use std::io::{ErrorKind, Read, Write};
use std::os::unix::ffi::OsStrExt;
use std::os::unix::fs::MetadataExt;
use std::path::{Path, PathBuf};
use std::sync::atomic::Ordering::Relaxed;
use std::time::{Duration, UNIX_EPOCH};

#[derive(Debug, Default)]
pub struct Outcome {
    pub end: Option<End>,
    pub restored: u64,
    pub already_there: u64,
    /// A different file of the same name existed, restored one is beside it
    pub beside: Vec<PathBuf>,
    pub faults: Vec<Fault>,
    pub total: u64,
}

pub fn roots(spot: &Path) -> Vec<(String, String)> {
    let mut v: Vec<_> = fs::read_dir(spot.join(CURRENT)).into_iter().flatten().flatten().filter(|d| d.path().is_dir()).filter_map(|d| d.file_name().into_string().ok())
        
        // A foreign disk must not choose a folder outside home or a hidden one
        .filter(|j| { let p = titles::read(j); safely(&p) && !p.starts_with(b".") })
        .map(|j| { let s = String::from_utf8_lossy(&titles::read(&j)).into_owned(); (j, s) }).collect();
    v.sort();
    v
}

fn safely(j: &[u8]) -> bool {
    !(j.is_empty() || j == b"." || j == b".." || j.contains(&b'/') || j.contains(&0))
}

/// destination = root folder name in the backup and target folder on the computer
pub fn restore(spot: &Path, destination: &[(String, PathBuf)], p: &Progress) -> Outcome {
    let mut v = Outcome::default();
    let s = ["list", "list.2"].iter().find_map(|c| list::cti(&spot.join(INTERNAL).join(c))).unwrap_or_default();
    v.end = everything(spot, destination, p, &s, &mut v).err();
    v
}

struct FileEntry { origin: PathBuf, destination: PathBuf, key: Option<String>, extent: u64 }

fn everything(spot: &Path, destination: &[(String, PathBuf)], p: &Progress, s: &List, v: &mut Outcome) -> Result<(), End> {
    let interrupted = spot.join(INTERNAL).join("is_running").exists();
    let mut files = vec![];
    for (root, goal) in destination {
        let mut pending_stack = vec![(root.clone(), goal.clone())];
        while let Some((c, goal)) = pending_stack.pop() {
            p.further()?;
            let here = spot.join(CURRENT).join(&c);
            let Ok(d) = fs::read_dir(&here) else {
                if !spot.join(CURRENT).is_dir() { return Err(End::DiskGone) }
                v.faults.push(Fault { path: here, reason: Reason::Access });
                continue;
            };
            if fs::create_dir_all(&goal).is_err() {
                v.faults.push(Fault { path: goal, reason: Reason::Access });
                continue;
            }
            // A finished newer version wins over what is in place
            let mut contents = BTreeMap::<String, String>::new();
            for d in d {
                let Ok(d) = d else { v.faults.push(Fault { path: here.clone(), reason: Reason::Access }); break };
                let Ok(j) = d.file_name().into_string() else { v.faults.push(Fault { path: d.path(), reason: Reason::Special }); continue };
                if let Some(z) = j.strip_suffix(NEWER) {
                    contents.insert(z.to_owned(), j);
                } else if !j.ends_with(PART) {
                    contents.entry(j.clone()).or_insert(j);
                }
            }
            for (j, file) in contents {
                let origin = here.join(&file);
                let right_click = titles::read(&j);
                let Ok(m) = origin.symlink_metadata() else { v.faults.push(Fault { path: origin, reason: Reason::Access }); continue };
                if !safely(&right_click) || !(m.is_dir() || m.is_file()) {
                    v.faults.push(Fault { path: origin, reason: Reason::Special });
                    continue;
                }
                let destination = goal.join(OsStr::from_bytes(&right_click));
                if m.is_dir() {
                    pending_stack.push((format!("{c}/{j}"), destination));
                } else {
                    files.push(FileEntry { origin, destination, key: (file == j).then(|| format!("{c}/{j}")), extent: m.len() });
                }
            }
        }
    }
    v.total = files.len() as u64;
    p.total_files.store(v.total, Relaxed);
    p.total_bytes.store(files.iter().map(|f| f.extent).sum(), Relaxed);
    for f in &files {
        p.further()?;
        file(f, s, interrupted, p, v)?;
        p.file_count.fetch_add(1, Relaxed);
    }
    Ok(())
}

pub(crate) fn all_same(a: &Path, b: &Path, p: &Progress) -> Result<bool, End> {
    let len = |c: &Path| c.symlink_metadata().ok().filter(|m| m.is_file()).map(|m| m.len());
    if len(a).is_none() || len(a) != len(b) {
        return Ok(false);
    }
    Ok(match (sum_up(a, false, p)?, sum_up(b, false, p)?) { (Ok(a), Ok(b)) => a == b, _ => false })
}

/// After an interrupted backup the list is older than the files: differing size or time is newer
fn newer(f: &FileEntry, z: &list::Record, interrupted: bool) -> bool {
    interrupted && f.origin.metadata().is_ok_and(|m| m.len() != z.extent || (m.mtime() - z.mtime.0).abs() > 2)
}

fn file(f: &FileEntry, s: &List, interrupted: bool, p: &Progress, v: &mut Outcome) -> Result<(), End> {
    let record = f.key.as_ref().and_then(|k| s.get(k));
    let mut destination = f.destination.clone();
    let mut n = 1;
    // Never overwrite; an identical file was restored by an interrupted earlier run
    while destination.symlink_metadata().is_ok() {
        if all_same(&f.origin, &destination, p)? {
            v.already_there += 1;
            p.byte_count.fetch_add(f.extent, Relaxed);
            return Ok(());
        }
        let (base, suffix) = (f.destination.file_stem().unwrap_or_default().to_owned(), f.destination.extension());
        let mut j = base;
        j.push(if n == 1 { " (ze zálohy)".into() } else { format!(" (ze zálohy {n})") });
        if let Some(t) = suffix { j.push("."); j.push(t) }
        destination = f.destination.with_file_name(j);
        n += 1;
    }
    let beside = f.destination.with_file_name(format!(".recovery-{}.part", std::process::id()));
    let r = copy(&f.origin, &beside, p);
    let sum = match r {
        Ok(Ok(s)) => s,
        r => {
            let _ = fs::remove_file(&beside);
            return r.map(|d| if let Err(reason) = d { v.faults.push(Fault { path: f.origin.clone(), reason }) });
        }
    };
    if let Some(z) = record {
        // A damaged copy is better than none, but report it
        if z.sum.is_some_and(|s| s != sum) && !newer(f, z, interrupted) {
            v.faults.push(Fault { path: f.destination.clone(), reason: Reason::BrokenOne });
        }
    }
    let time = record.filter(|z| z.sum == Some(sum)).and_then(|z| u64::try_from(z.mtime.0).ok().map(|s| UNIX_EPOCH + Duration::new(s, z.mtime.1 as u32))).or_else(|| f.origin.metadata().and_then(|m| m.modified()).ok());
    if let (Some(t), Ok(h)) = (time, OpenOptions::new().write(true).open(&beside)) {
        let _ = h.set_modified(t);
    }
    if rfs::renameat_with(CWD, &beside, CWD, &destination, RenameFlags::NOREPLACE).is_err() {
        let _ = fs::remove_file(&beside);
        v.faults.push(Fault { path: f.destination.clone(), reason: Reason::Others });
        return Ok(());
    }
    v.restored += 1;
    if destination != f.destination {
        v.beside.push(destination);
    }
    Ok(())
}

pub(crate) fn copy(origin: &Path, destination: &Path, p: &Progress) -> Result<Result<list::Sum, Reason>, End> {
    let Ok(mut z) = open_up(origin) else { return Ok(Err(Reason::Access)) };
    let Ok(mut k) = OpenOptions::new().write(true).create(true).truncate(true).open(destination) else { return Ok(Err(Reason::Access)) };
    let (mut h, mut b) = (md5::Context::new(), vec![0; 1 << 20]);
    loop {
        p.further()?;
        let n = match z.read(&mut b) {
            Ok(0) => break,
            Ok(n) => n,
            Err(e) if e.kind() == ErrorKind::Interrupted => continue,
            Err(_) => return Ok(Err(Reason::BrokenOne)),
        };
        h.consume(&b[..n]);
        match k.write_all(&b[..n]) {
            Ok(()) => {}
            Err(e) if e.kind() == ErrorKind::StorageFull => return Err(End::Spot),
            Err(_) => return Ok(Err(Reason::Others)),
        }
        p.byte_count.fetch_add(n as u64, Relaxed);
    }
    if k.sync_all().is_err() { return Ok(Err(Reason::Others)) }
    Ok(Ok(h.finalize().0))
}
