// SPDX-FileCopyrightText: 2026 Leven OS contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//! Takes over folders from an old computer, never writes the source or overwrites
use crate::run::sum_up;
use crate::recovery::{copy, all_same};
use crate::{Reason, End, Progress, Fault};
use rustix::fs::{self as rfs, RenameFlags, CWD};
use std::collections::HashSet;
use std::ffi::{OsStr, OsString};
use std::fs::{self, File, OpenOptions};
use std::io::Write;
use std::os::unix::ffi::{OsStrExt, OsStringExt};
use std::os::unix::fs::MetadataExt;
use std::path::{Path, PathBuf};
use std::sync::atomic::Ordering::Relaxed;

/// Windows folder names in target order: documents, pictures, music, videos, downloads, desktop
const ZNAME: [&[&str]; 6] = [&["documents", "my documents", "dokumenty"], &["pictures", "my pictures", "obrázky"], &["music", "my music", "hudba"], &["videos", "my videos", "videa"], &["downloads", "stažené", "stažené soubory"], &["desktop", "plocha"]];
const DRAFT_TEXT: &str = ".takeover.part";

#[derive(Debug, Clone, PartialEq, Eq)]
pub struct Piece {
    pub label: String,
    pub origin: PathBuf,
    pub destination: PathBuf,
    pub file_count: u64,
    pub byte_count: u64,
}
#[derive(Debug, Default)]
pub struct Overview {
    pub pieces: Vec<Piece>,
    pub appdata: bool,
    pub skipped: u64,
    pub faults: Vec<Fault>,
}
#[derive(Debug, Default)]
pub struct Outcome {
    pub end: Option<End>,
    pub taken_over: u64,
    pub already_there: u64,
    pub beside: u64,
    pub total: u64,
    pub skipped: u64,
    pub is_missing: u64,
    pub faults: Vec<Fault>,
}

fn junk(j: &[u8]) -> bool {
    let m = j.to_ascii_lowercase();
    m == b"desktop.ini" || m == b"thumbs.db" || m.starts_with(b"~$") || m.ends_with(b".lnk")
}
fn kind(j: &OsStr) -> Option<usize> {
    let m = j.to_string_lossy().to_lowercase();
    ZNAME.iter().position(|z| z.contains(&m.as_str()))
}

fn folder(c: &Path) -> bool {
    c.symlink_metadata().is_ok_and(|m| m.is_dir())
}

struct FileEntry { origin: PathBuf, destination: PathBuf, extent: u64, mtime: i64 }

fn walk(origin: &Path, destination: &Path, p: &Progress, faults: &mut Vec<Fault>, skipped: &mut u64, co: &mut dyn FnMut(FileEntry)) -> Result<(), End> {
    let mut pending_stack = vec![(origin.to_owned(), destination.to_owned())];
    while let Some((o, k)) = pending_stack.pop() {
        p.further()?;
        let contents = match fs::read_dir(&o) {
            Ok(d) => d,
            Err(_) => { faults.push(Fault { path: o, reason: Reason::Access }); continue }
        };
        for d in contents {
            let Ok(d) = d else { faults.push(Fault { path: o.clone(), reason: Reason::Access }); break };
            let (c, j) = (d.path(), d.file_name());
            let Ok(m) = c.symlink_metadata() else { faults.push(Fault { path: c, reason: Reason::Access }); continue };
            if m.is_symlink() {
                // "My Music" and similar are only Windows junctions to folders taken separately
                if kind(&j).is_none() { faults.push(Fault { path: c, reason: Reason::LinkItem }) }
            } else if m.is_dir() {
                let k = k.join(short_name(&j, &c, faults));
                pending_stack.push((c, k));
            } else if !m.is_file() {
                faults.push(Fault { path: c, reason: Reason::Special });
            } else if junk(j.as_bytes()) {
                *skipped += 1;
            } else {
                let destination = k.join(short_name(&j, &c, faults));
                co(FileEntry { origin: c, destination, extent: m.len(), mtime: m.mtime() });
            }
        }
    }
    Ok(())
}
/// Linux limits names to 255 bytes, with room for the copy marker
pub(crate) fn short_name(j: &OsStr, c: &Path, faults: &mut Vec<Fault>) -> OsString {
    const MOST: usize = 255;
    if j.len() <= MOST {
        return j.to_owned();
    }
    faults.push(Fault { path: c.to_owned(), reason: Reason::LongTitle });
    let s = j.to_string_lossy();
    let suffix = s.rfind('.').filter(|t| *t > 0 && s.len() - t <= 20).map_or("", |t| &s[t..]);
    let mut n = MOST - 45 - suffix.len();
    while !s.is_char_boundary(n) { n -= 1 }
    format!("{}~{}{suffix}", &s[..n], &format!("{:x}", md5::compute(j.as_bytes()))[..6]).into()
}

/// Sorts the chosen folder by kind: targets = our six folders, elsewhere = the rest
pub fn browse(chosen_item: &Path, targets: &[PathBuf], elsewhere: &Path, p: &Progress) -> Result<Overview, End> {
    let mut v = Overview::default();
    if !folder(chosen_item) {
        return Err(End::DiskGone);
    }
    let mut pieces = vec![];
    let name = chosen_item.file_name().unwrap_or(OsStr::new("disk"));
    if let Some(d) = kind(name) {
        pieces.push((name.to_string_lossy().into_owned(), chosen_item.to_owned(), targets[d].clone()));
    } else {
        // Windows user folder or plain folder, judged by known contents
        let mut remainder = vec![];
        let mut known_count = 0;
        let mut roots = vec![(chosen_item.to_owned(), String::new())];
        while let Some((k, pred)) = roots.pop() {
            let Ok(contents) = fs::read_dir(&k) else { v.faults.push(Fault { path: k, reason: Reason::Access }); continue };
            for d in contents {
                let Ok(d) = d else { v.faults.push(Fault { path: k.clone(), reason: Reason::Access }); break };
                let (c, j) = (d.path(), d.file_name());
                let label = format!("{pred}{}", j.to_string_lossy());
                let je = folder(&c);
                if je && kind(&j).is_some() {
                    known_count += 1;
                    pieces.push((label, c, targets[kind(&j).unwrap()].clone()));
                } else if je && j.eq_ignore_ascii_case("AppData") {
                    v.appdata = true;
                } else if je && pred.is_empty() && j.to_string_lossy().to_lowercase().starts_with("onedrive") {
                    roots.push((c, format!("{label}/")));
                } else {
                    remainder.push((label, c));
                }
            }
        }
        if known_count == 0 && !v.appdata {
            pieces = vec![(name.to_string_lossy().into_owned(), chosen_item.to_owned(), elsewhere.join(name))];
        } else {
            remainder.retain(|(n, _)| !n.to_lowercase().starts_with("ntuser."));
            pieces.extend(remainder.into_iter().map(|(n, c)| { let k = elsewhere.join(&n); (n, c, k) }));
        }
    }
    pieces.sort();
    for (label, origin, destination) in pieces {
        let (mut file_count, mut byte_count) = (0, 0);
        piece(&origin, &destination, p, &mut v.faults, &mut v.skipped, &mut |s| { file_count += 1; byte_count += s.extent })?;
        if file_count > 0 {
            v.pieces.push(Piece { label, origin, destination, file_count, byte_count });
        }
    }
    Ok(v)
}
fn piece(origin: &Path, destination: &Path, p: &Progress, faults: &mut Vec<Fault>, skipped: &mut u64, co: &mut dyn FnMut(FileEntry)) -> Result<(), End> {
    match origin.symlink_metadata() {
        Ok(m) if m.is_dir() => walk(origin, destination, p, faults, skipped, co),
        Ok(m) if m.is_file() => {
            let j = origin.file_name().unwrap_or_default();
            if junk(j.as_bytes()) { *skipped += 1 } else { co(FileEntry { origin: origin.to_owned(), destination: destination.with_file_name(short_name(j, origin, faults)), extent: m.len(), mtime: m.mtime() }) }
            Ok(())
        }
        Ok(m) if m.is_symlink() => { if kind(origin.file_name().unwrap_or_default()).is_none() { faults.push(Fault { path: origin.to_owned(), reason: Reason::LinkItem }) } Ok(()) }
        Ok(_) => { faults.push(Fault { path: origin.to_owned(), reason: Reason::Special }); Ok(()) }
        Err(_) => { faults.push(Fault { path: origin.to_owned(), reason: Reason::Access }); Ok(()) }
    }
}

/// Journal of taken files, so edited or moved ones do not return
fn key(s: &FileEntry) -> String {
    let mut o = md5::Context::new();
    o.consume(s.origin.as_os_str().as_bytes());
    format!("{:x} {} {}", o.finalize(), s.extent, s.mtime)
}

pub fn take_over(pieces: &[(PathBuf, PathBuf)], journal: &Path, p: &Progress, reserve: impl Fn(&rfs::StatVfs) -> u64) -> Outcome {
    let mut v = Outcome::default();
    v.end = everything(pieces, journal, p, reserve, &mut v).err();
    v
}
pub fn usual_reserve(s: &rfs::StatVfs) -> u64 {
    (s.f_blocks * s.f_frsize / 20).max(2 << 30)
}

fn everything(pieces: &[(PathBuf, PathBuf)], journal: &Path, p: &Progress, reserve: impl Fn(&rfs::StatVfs) -> u64, v: &mut Outcome) -> Result<(), End> {
    let installed_apps: HashSet<String> = fs::read_to_string(journal).unwrap_or_default().lines().map(str::to_owned).collect();
    let mut files = vec![];
    for (origin, destination) in pieces {
        piece(origin, destination, p, &mut v.faults, &mut v.skipped, &mut |s| files.push(s))?;
    }
    v.total = files.len() as u64;
    files.retain(|s| { let je = installed_apps.contains(&key(s)); v.already_there += je as u64; !je });
    let byte_count: u64 = files.iter().map(|s| s.extent).sum();
    p.total_files.store(files.len() as u64, Relaxed);
    p.total_bytes.store(byte_count, Relaxed);
    // Our folders are usually on one disk, the first decides
    if let Some(s) = pieces.first().and_then(|(_, k)| k.ancestors().find(|c| c.is_dir())).and_then(|c| rfs::statvfs(c).ok()) {
        let (is_vacant, required) = (s.f_bavail * s.f_frsize, byte_count + reserve(&s));
        if !files.is_empty() && is_vacant < required {
            v.is_missing = required - is_vacant;
            return Err(End::Spot);
        }
    }
    if let Some(d) = journal.parent() { let _ = fs::create_dir_all(d); }
    let mut write = OpenOptions::new().create(true).append(true).open(journal).map_err(|_| End::Disk)?;
    for s in &files {
        p.further()?;
        if file(s, p, v)? {
            let _ = writeln!(write, "{}", key(s));
        }
        p.file_count.fetch_add(1, Relaxed);
    }
    let _ = write.sync_all();
    Ok(())
}

fn file(s: &FileEntry, p: &Progress, v: &mut Outcome) -> Result<bool, End> {
    let fault = |v: &mut Outcome, reason| { v.faults.push(Fault { path: s.origin.clone(), reason }); Ok(false) };
    let folder = s.destination.parent().unwrap_or(Path::new("/"));
    if fs::create_dir_all(folder).is_err() {
        return fault(v, Reason::Others);
    }
    let mut destination = s.destination.clone();
    let mut n = 1;
    while destination.symlink_metadata().is_ok() {
        if all_same(&s.origin, &destination, p)? {
            v.already_there += 1;
            p.byte_count.fetch_add(s.extent, Relaxed);
            return Ok(true);
        }
        let mut j = s.destination.file_stem().unwrap_or_default().to_owned();
        j.push(if n == 1 { " (ze starého počítače)".into() } else { format!(" (ze starého počítače {n})") });
        if let Some(t) = s.destination.extension() { j.push("."); j.push(t) }
        if j.len() > 255 {
            let mut b = j.into_vec();
            b.drain(100..b.len() - 150);
            j = String::from_utf8_lossy(&b).into_owned().into();
        }
        destination = s.destination.with_file_name(j);
        n += 1;
    }
    let beside = folder.join(DRAFT_TEXT);
    p.step()?;
    let r = copy(&s.origin, &beside, p);
    let sum = match r {
        Ok(Ok(h)) => h,
        r => { let _ = fs::remove_file(&beside); return match r? { Err(d) => fault(v, d), Ok(_) => unreachable!() } }
    };
    p.step()?;
    let len = beside.metadata().map_or(0, |m| m.len());
    let reason = if len != s.extent { Some(Reason::ChangedDuring) } else if s.extent > 0 && zeros(&beside) { Some(Reason::Zeros) } else if sum_up(&beside, true, p)?.ok() != Some(sum) { Some(Reason::BrokenOne) } else { None };
    if let Some(d) = reason {
        let _ = fs::remove_file(&beside);
        return fault(v, d);
    }
    if let (Ok(t), Ok(f)) = (s.origin.metadata().and_then(|m| m.modified()), OpenOptions::new().write(true).open(&beside)) {
        let _ = f.set_modified(t);
    }
    p.step()?;
    if rfs::renameat_with(CWD, &beside, CWD, &destination, RenameFlags::NOREPLACE).is_err() {
        let _ = fs::remove_file(&beside);
        return fault(v, Reason::Others);
    }
    v.taken_over += 1;
    v.beside += (destination != s.destination) as u64;
    Ok(true)
}

/// All zeros = probably a cloud-only placeholder
fn zeros(c: &Path) -> bool {
    use std::io::Read;
    let Ok(mut f) = File::open(c) else { return false };
    let mut b = vec![0; 1 << 16];
    loop {
        match f.read(&mut b) {
            Ok(0) => return true,
            Ok(n) if b[..n].iter().all(|x| *x == 0) => {}
            _ => return false,
        }
    }
}
