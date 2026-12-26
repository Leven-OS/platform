// SPDX-FileCopyrightText: 2026 Leven OS contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//! One backup run; the step order keeps data safe, change only with the kill-after-step test
use crate::list::{self, List, Sum, Record};
use crate::{titles, Reason, End, Spot, Progress, Fault, CURRENT, PART, NEWER, INTERNAL, VERSION};
use rustix::fs::{self as rfs, OFlags};
use rustix::io::Errno;
use std::collections::{BTreeMap, BTreeSet, HashMap};
use std::fs::{self, File, Metadata, OpenOptions};
use std::io::{self, ErrorKind, Read, Write};
use std::os::unix::ffi::{OsStrExt, OsStringExt};
use std::os::unix::fs::{MetadataExt, OpenOptionsExt};
use std::path::{Path, PathBuf};
use std::sync::atomic::Ordering::Relaxed;
use std::time::{Duration, Instant};

const BATCH_FILES: usize = 64;
const BATCH_BYTES: u64 = 512 << 20;
const MAX_FAULTS: usize = 500;
const WITHOUT_ASKING: u64 = 20;

pub struct Assignment {
    pub spot: Spot,
    pub status: PathBuf,
    pub roots: Vec<(String, PathBuf)>,
    pub erased_on_purpose: bool,
    pub time: String,
    /// Which part out of how many to reread from disk and verify
    pub checksum: Option<(u32, u32)>,
}

#[derive(Debug, Default)]
pub struct Outcome {
    pub end: Option<End>,
    pub faults: Vec<Fault>,
    pub fault_count: u64,
    pub hidden_count: u64,
    pub copied: u64,
    pub relocated: u64,
    pub stashed: u64,
    /// Root folders with too much missing, and how much
    pub waiting: Vec<(String, u64)>,
    pub total: u64,
    pub is_full: bool,
}

struct FoundFile {
    origin: PathBuf,
    z: Record,
}
fn record(m: &Metadata) -> Record {
    Record { sum: None, extent: m.len(), mtime: (m.mtime(), m.mtime_nsec()), ctime: (m.ctime(), m.ctime_nsec()), ino: m.ino() }
}

/// Write error on the backup: ends the run or fails one file
fn goal(e: &io::Error) -> Result<Reason, End> {
    match e.raw_os_error().map(Errno::from_raw_os_error) {
        Some(Errno::NOSPC | Errno::DQUOT) => Err(End::Spot),
        Some(Errno::ROFS) => Err(End::ReadOnly),
        Some(Errno::FBIG) => Ok(Reason::Big),
        Some(Errno::NAMETOOLONG | Errno::INVAL) => Ok(Reason::LongTitle),
        _ => Err(End::Disk),
    }
}
fn end(e: io::Error) -> End {
    goal(&e).err().unwrap_or(End::Disk)
}

/// File checksum; from_drive = drop cache and read from disk
pub(crate) fn sum_up(c: &Path, from_drive: bool, p: &Progress) -> Result<io::Result<Sum>, End> {
    let mut f = match open_up(c) {
        Ok(f) => f,
        Err(e) => return Ok(Err(e)),
    };
    if from_drive {
        let _ = rfs::fadvise(&f, 0, None, rfs::Advice::DontNeed);
    }
    let (mut h, mut b) = (md5::Context::new(), vec![0; 1 << 20]);
    loop {
        p.further()?;
        match f.read(&mut b) {
            Ok(0) => return Ok(Ok(h.finalize().0)),
            Ok(n) => h.consume(&b[..n]),
            Err(e) if e.kind() == ErrorKind::Interrupted => {}
            Err(e) => return Ok(Err(e)),
        }
    }
}
/// No link following, no blocking on a pipe if the file was swapped
pub(crate) fn open_up(c: &Path) -> io::Result<File> {
    let f = OpenOptions::new().read(true).custom_flags((OFlags::NOFOLLOW | OFlags::NONBLOCK).bits() as i32).open(c)?;
    if f.metadata()?.is_file() { Ok(f) } else { Err(ErrorKind::InvalidInput.into()) }
}

pub fn launch(z: &Assignment, p: &Progress) -> Outcome {
    let mut b = Beh { z, p, v: Outcome::default(), s: List::new(), version: None, dev: 0, saved: Instant::now(), unavailable: vec![] };
    let r = b.everything();
    if let Err(k) = r {
        // A vanished disk reports all kinds of errors
        b.v.end = Some(if k == End::Disk && !b.is_present() { End::DiskGone } else { k });
    }
    b.v.is_full = b.v.end.is_none() && b.v.waiting.is_empty() && !b.v.faults.iter().any(|z| !matches!(z.reason, Reason::LinkItem | Reason::Special));
    b.v
}

struct Beh<'a> {
    z: &'a Assignment,
    p: &'a Progress,
    v: Outcome,
    s: List,
    version: Option<PathBuf>,
    dev: u64,
    saved: Instant,
    /// Paths not fully known; nothing under them counts as deleted
    unavailable: Vec<String>,
}

impl Beh<'_> {
    fn act(&self, c: &str) -> PathBuf {
        self.z.spot.path.join(CURRENT).join(c)
    }
    fn internal_path(&self, c: &str) -> PathBuf {
        self.z.spot.path.join(INTERNAL).join(c)
    }
    fn fault(&mut self, path: &Path, reason: Reason) {
        self.v.fault_count += 1;
        // All affect completeness but only some are listed, serious ones first
        if self.v.faults.len() < MAX_FAULTS || !matches!(reason, Reason::LinkItem | Reason::Special) && self.v.faults.len() < 2 * MAX_FAULTS {
            self.v.faults.push(Fault { path: path.to_owned(), reason });
        }
    }
    fn is_present(&self) -> bool {
        self.z.spot.path.metadata().is_ok_and(|m| self.dev == 0 || m.dev() == self.dev) && fs::read_to_string(self.internal_path("number")).is_ok_and(|c| c.trim() == self.z.spot.number)
    }
    fn write_to_disk(&self) -> Result<(), End> {
        let d = File::open(&self.z.spot.path).map_err(end)?;
        rfs::syncfs(&d).map_err(|e| end(e.into()))?;
        if self.is_present() { Ok(()) } else { Err(End::DiskGone) }
    }
    fn unavailable(&self, c: &str) -> bool {
        self.unavailable.iter().any(|n| c.strip_prefix(n.as_str()).is_some_and(|z| z.is_empty() || z.starts_with('/') || n.is_empty()))
    }
    fn local_list(&self) -> PathBuf {
        self.z.status.join(format!("{}.list", self.z.spot.number))
    }

    fn everything(&mut self) -> Result<(), End> {
        fs::create_dir_all(&self.z.status).map_err(|_| End::Disk)?;
        let lockscreen = File::create(self.z.status.join("lockscreen")).map_err(|_| End::Disk)?;
        rfs::flock(&lockscreen, rfs::FlockOperation::NonBlockingLockExclusive).map_err(|_| End::IsRunning)?;
        match fs::read_to_string(self.internal_path("number")) {
            Ok(c) if c.trim() == self.z.spot.number => {}
            Ok(_) => return Err(End::ForeignBackup),
            Err(_) => return Err(End::DiskGone),
        }
        self.dev = self.z.spot.path.metadata().map_err(|_| End::DiskGone)?.dev();
        self.s = [self.local_list(), self.internal_path("list"), self.internal_path("list.2")].iter().find_map(|c| list::cti(c)).map_or_else(|| self.build(), Ok)?;
        if self.internal_path("is_running").exists() {
            self.complete_previous()?;
        }
        self.align()?;
        self.p.step()?;
        list::write_whole(&self.internal_path("is_running"), b"1").map_err(end)?;

        let v = self.work();
        let _ = list::save(&self.local_list(), &self.s);
        v?;
        self.v.total = self.s.len() as u64;
        for c in ["list.2", "list"] {
            self.p.step()?;
            list::save(&self.internal_path(c), &self.s).map_err(end)?;
        }
        self.write_to_disk()?;
        self.p.step()?;
        fs::remove_file(self.internal_path("is_running")).map_err(end)
    }

    fn build(&mut self) -> Result<List, End> {
        let mut v = List::new();
        self.walk_backup(&mut |c, m| { if !c.ends_with(PART) && !c.ends_with(NEWER) { v.insert(c, Record { extent: m.len(), ..Default::default() }); } })?;
        Ok(v)
    }
    /// Files removed or overwritten in the backup are no longer reported as saved
    fn align(&mut self) -> Result<(), End> {
        let mut there = HashMap::new();
        self.walk_backup(&mut |c, m| { there.insert(c, m.len()); })?;
        self.s.retain(|c, z| match there.get(c) {
            None => false,
            Some(v) => { if *v != z.extent { z.sum = None } true }
        });
        Ok(())
    }
    fn walk_backup(&self, co: &mut dyn FnMut(String, &Metadata)) -> Result<(), End> {
        let mut pending_stack = vec![String::new()];
        while let Some(s) = pending_stack.pop() {
            self.p.further()?;
            for d in fs::read_dir(self.act(&s)).map_err(end)? {
                let d = d.map_err(end)?;
                let Ok(j) = d.file_name().into_string() else { continue };
                let c = if s.is_empty() { j } else { format!("{s}/{j}") };
                let m = d.metadata().map_err(end)?;
                if m.is_dir() { pending_stack.push(c) } else if m.is_file() { co(c, &m) }
            }
        }
        Ok(())
    }

    /// Previous run did not finish: drop partial files, move finished ones into place
    fn complete_previous(&mut self) -> Result<(), End> {
        let mut everything = vec![];
        self.walk_backup(&mut |c, _| if c.ends_with(PART) || c.ends_with(NEWER) { everything.push(c) })?;
        for c in everything {
            if let Some(destination) = c.strip_suffix(NEWER) {
                self.to_spot(&c, destination)?;
                self.s.insert(destination.to_owned(), Record { extent: self.act(destination).metadata().map_or(0, |m| m.len()), ..Default::default() });
            } else {
                self.p.step()?;
                fs::remove_file(self.act(&c)).map_err(end)?;
            }
        }
        self.write_to_disk()
    }

    // --- What is on the computer

    fn walk(&mut self) -> Result<(BTreeMap<String, FoundFile>, BTreeSet<String>), End> {
        let (mut files, mut folders) = (BTreeMap::new(), BTreeSet::new());
        for (name, kde) in &self.z.roots {
            let v = kde.metadata().ok().filter(|m| m.is_dir()).map(|m| m.dev());
            let blank = fs::read_dir(kde).map_or(true, |mut d| d.next().is_none());
            let Some(dev) = v.filter(|_| !blank) else {
                self.unavailable.push(name.clone());
                // Matters only for a folder with something already backed up
                if self.s.range(format!("{name}/")..).next().is_some_and(|(c, _)| c.starts_with(&format!("{name}/"))) {
                    self.fault(kde, Reason::RootMissing);
                }
                continue;
            };
            folders.insert(name.clone());
            let mut pending_stack = vec![(kde.clone(), name.clone())];
            while let Some((origin, destination)) = pending_stack.pop() {
                self.p.further()?;
                let everything: io::Result<Vec<_>> = fs::read_dir(&origin).and_then(|d| d.collect());
                let Ok(everything) = everything else {
                    self.unavailable.push(destination);
                    self.fault(&origin, Reason::Access);
                    continue;
                };
                let names: Vec<_> = everything.into_iter().map(|d| d.file_name().into_vec()).filter(|j| { let s = j.starts_with(b"."); self.v.hidden_count += s as u64; !s }).collect();
                for (z, j) in titles::folder_encoding(&names).into_iter().zip(&names) {
                    let c = origin.join(std::ffi::OsStr::from_bytes(j));
                    let Some(z) = z else { self.fault(&c, Reason::LongTitle); continue };
                    let zc = format!("{destination}/{z}");
                    let Ok(m) = c.symlink_metadata() else {
                        self.unavailable.push(zc);
                        self.fault(&c, Reason::Access);
                        continue;
                    };
                    if m.is_symlink() {
                        self.fault(&c, Reason::LinkItem);
                    } else if m.is_dir() && m.dev() != dev {
                        self.unavailable.push(zc);
                        self.fault(&c, Reason::OtherDisk);
                    } else if m.is_dir() {
                        folders.insert(zc.clone());
                        pending_stack.push((c, zc));
                    } else if m.is_file() {
                        files.insert(zc, FoundFile { origin: c, z: record(&m) });
                    } else {
                        self.fault(&c, Reason::Special);
                    }
                }
            }
        }
        Ok((files, folders))
    }

    fn work(&mut self) -> Result<(), End> {
        let (mut files, folders) = self.walk()?;
        let root = |c: &str| c.split('/').next().unwrap_or("").to_owned();
        let mut had_draft = HashMap::<String, u64>::new();
        for c in self.s.keys() {
            *had_draft.entry(root(c)).or_default() += 1;
        }
        self.inspect_part(&files)?;

        let mut is_missing: BTreeSet<String> = self.s.keys().filter(|c| !files.contains_key(*c) && !self.unavailable(c)).cloned().collect();
        self.relocations(&files, &mut is_missing)?;
        for s in &folders {
            self.folder(s)?;
        }
        let to_copy: Vec<String> = files.iter().filter(|(c, n)| !self.s.get(*c).is_some_and(|z| z.matches(&n.z))).map(|(c, _)| c.clone()).collect();
        self.p.total_files.store(to_copy.len() as u64, Relaxed);
        self.p.total_bytes.store(to_copy.iter().map(|c| files[c].z.extent).sum(), Relaxed);
        let mut batch = vec![];
        let mut byte_count = 0;
        for c in to_copy {
            let n = files.remove(&c).unwrap();
            byte_count += n.z.extent;
            batch.push((c, n));
            if batch.len() >= BATCH_FILES || byte_count >= BATCH_BYTES {
                self.batch(std::mem::take(&mut batch))?;
                byte_count = 0;
            }
        }
        self.batch(batch)?;
        self.erased(is_missing, &had_draft, &folders)
    }

    fn inspect_part(&mut self, files: &BTreeMap<String, FoundFile>) -> Result<(), End> {
        let Some((which_one, of_how_many)) = self.z.checksum else { return Ok(()) };
        let chosen: Vec<_> = self.s.iter().filter(|(c, z)| z.sum.is_some() && u32::from_le_bytes(md5::compute(c).0[..4].try_into().unwrap()) % of_how_many == which_one % of_how_many).map(|(c, z)| (c.clone(), z.sum)).collect();
        for (c, s) in chosen {
            if sum_up(&self.act(&c), true, self.p)?.ok() == s {
                continue;
            }
            if !self.is_present() {
                return Err(End::DiskGone);
            }
            if files.contains_key(&c) {
                self.s.remove(&c);
            } else {
                self.fault(&self.act(&c), Reason::BrokenOne);
            }
        }
        Ok(())
    }

    // --- Changes on disk

    fn folder(&mut self, c: &str) -> Result<(), End> {
        let whole_word = self.act(c);
        if whole_word.is_dir() {
            return Ok(());
        }
        let mut cast = String::new();
        for d in c.split('/') {
            if !cast.is_empty() { cast.push('/') }
            cast.push_str(d);
            if self.act(&cast).symlink_metadata().is_ok_and(|m| !m.is_dir()) {
                self.to_versions(&cast.clone())?;
            }
        }
        self.p.step()?;
        fs::create_dir_all(&whole_word).map_err(end)
    }
    fn owner(&mut self, c: &str) -> Result<(), End> {
        c.rsplit_once('/').map_or(Ok(()), |(r, _)| self.folder(r))
    }

    /// Moves what is in the current folder to old versions, nothing is deleted
    fn to_versions(&mut self, c: &str) -> Result<(), End> {
        let version = match &self.version {
            Some(v) => v.clone(),
            None => {
                let base = self.z.spot.path.join(VERSION);
                let v = (1..).map(|n| base.join(if n == 1 { self.z.time.clone() } else { format!("{} ({n})", self.z.time) })).find(|v| v.symlink_metadata().is_err()).unwrap();
                self.p.step()?;
                fs::create_dir_all(&v).map_err(end)?;
                self.version.insert(v).clone()
            }
        };
        let destination = version.join(c);
        fs::create_dir_all(destination.parent().unwrap()).map_err(end)?;
        let destination = if destination.symlink_metadata().is_err() { destination } else {
            let j = destination.file_name().unwrap().to_string_lossy().into_owned();
            (2..).map(|n| destination.with_file_name(format!("{j} ({n})"))).find(|k| k.symlink_metadata().is_err()).unwrap()
        };
        self.p.step()?;
        fs::rename(self.act(c), destination).map_err(end)?;
        self.v.stashed += 1;
        Ok(())
    }

    /// Renames within the current folder; the target goes to versions first
    fn to_spot(&mut self, origin: &str, destination: &str) -> Result<(), End> {
        self.owner(destination)?;
        if let Ok(m) = self.act(destination).symlink_metadata() {
            // Case-only change: the same file on exFAT
            let identical = self.act(origin).symlink_metadata().is_ok_and(|o| o.ino() == m.ino() && o.dev() == m.dev());
            if !identical {
                self.to_versions(destination)?;
            }
        }
        self.p.step()?;
        fs::rename(self.act(origin), self.act(destination)).map_err(end)
    }

    fn relocations(&mut self, files: &BTreeMap<String, FoundFile>, is_missing: &mut BTreeSet<String>) -> Result<(), End> {
        let mut based_on: HashMap<_, String> = is_missing.iter().filter_map(|c| self.s.get(c).filter(|z| z.ino != 0 && z.extent > 0 && z.sum.is_some()).map(|z| (z.identical(), c.clone()))).collect();
        for (c, n) in files {
            if based_on.is_empty() {
                break;
            }
            if self.s.contains_key(c) {
                continue;
            }
            let Some(old) = based_on.remove(&n.z.identical()) else { continue };
            self.p.further()?;
            if self.act(&old).symlink_metadata().is_err() {
                continue;
            }
            self.to_spot(&old, c)?;
            is_missing.remove(&old);
            let sum = self.s.remove(&old).and_then(|z| z.sum);
            self.s.insert(c.clone(), Record { sum, ..n.z.clone() });
            self.cleanup_blank(&old, &BTreeSet::new());
            self.v.relocated += 1;
        }
        Ok(())
    }

    /// Content already on disk, only metadata changed
    fn same_contents(&mut self, c: &str, n: &FoundFile) -> Result<Option<Sum>, End> {
        let on_disk = self.act(c);
        if !on_disk.symlink_metadata().is_ok_and(|m| m.is_file() && m.len() == n.z.extent) {
            return Ok(None);
        }
        let Ok(here) = sum_up(&n.origin, false, self.p)? else { return Ok(None) };
        // Do not trust the list, after a crash it can be older than the disk
        let Ok(there) = sum_up(&on_disk, true, self.p)? else { return Ok(None) };
        Ok((here == there).then_some(here))
    }

    fn batch(&mut self, co: Vec<(String, FoundFile)>) -> Result<(), End> {
        let mut done_images: Vec<(String, Record)> = vec![];
        let mut stop = Ok(());
        for (c, n) in co {
            if let Err(k) = self.p.further() { stop = Err(k); break }
            match self.prepare(&c, &n) {
                Ok(Some(z)) => done_images.push((c, z)),
                Ok(None) => {}
                Err(k @ (End::Spot | End::Cancelled)) => { stop = Err(k); break }
                Err(k) => return Err(k),
            }
            self.p.file_count.fetch_add(1, Relaxed);
        }
        if !done_images.is_empty() {
            self.place(done_images)?;
        }
        if self.saved.elapsed() > Duration::from_secs(20) {
            let _ = list::save(&self.local_list(), &self.s);
            self.saved = Instant::now();
        }
        stop
    }

    /// Writes beside as .%cast; None = nothing to copy or failed, reason in faults
    fn prepare(&mut self, c: &str, n: &FoundFile) -> Result<Option<Record>, End> {
        if let Some(s) = self.same_contents(c, n)? {
            self.s.insert(c.to_owned(), Record { sum: Some(s), ..n.z.clone() });
            self.p.byte_count.fetch_add(n.z.extent, Relaxed);
            return Ok(None);
        }
        self.owner(c)?;
        let cast = self.act(&format!("{c}{PART}"));
        self.p.step()?;
        let v = self.copy(&n.origin, &cast);
        match v {
            Ok(Ok(z)) => Ok(Some(z)),
            Ok(Err(d)) => {
                let _ = fs::remove_file(&cast);
                if !(d == Reason::Access && n.origin.symlink_metadata().is_err_and(|e| e.kind() == ErrorKind::NotFound)) {
                    self.fault(&n.origin, d);
                }
                Ok(None)
            }
            Err(k) => {
                if matches!(k, End::Spot | End::Cancelled) { let _ = fs::remove_file(&cast); }
                Err(k)
            }
        }
    }
    fn copy(&self, z: &Path, destination: &Path) -> Result<Result<Record, Reason>, End> {
        let Ok(mut fz) = open_up(z) else { return Ok(Err(Reason::Access)) };
        let Ok(pred) = fz.metadata() else { return Ok(Err(Reason::Access)) };
        let mut fk = match OpenOptions::new().write(true).create(true).truncate(true).open(destination) {
            Ok(f) => f,
            Err(e) => return goal(&e).map(Err),
        };
        let (mut h, mut b, mut len) = (md5::Context::new(), vec![0; 1 << 20], 0);
        loop {
            self.p.further()?;
            let n = match fz.read(&mut b) {
                Ok(0) => break,
                Ok(n) => n,
                Err(e) if e.kind() == ErrorKind::Interrupted => continue,
                Err(_) => return Ok(Err(Reason::Access)),
            };
            h.consume(&b[..n]);
            if let Err(e) = fk.write_all(&b[..n]) {
                return goal(&e).map(Err);
            }
            len += n as u64;
            self.p.byte_count.fetch_add(n as u64, Relaxed);
        }
        let zp = record(&pred);
        // Written during reading: the copy would be mixed
        if len != zp.extent || !fz.metadata().is_ok_and(|m| record(&m) == zp) {
            return Ok(Err(Reason::ChangedDuring));
        }
        if let Ok(t) = pred.modified() {
            let _ = fk.set_modified(t);
        }
        Ok(Ok(Record { sum: Some(h.finalize().0), ..zp }))
    }

    /// Verifies from disk and swaps, syncing between steps so unplugging leaves no half
    fn place(&mut self, done_images: Vec<(String, Record)>) -> Result<(), End> {
        self.p.step()?;
        self.write_to_disk()?;
        let mut success = vec![];
        for (c, z) in done_images {
            let cast = self.act(&format!("{c}{PART}"));
            let v = sum_up(&cast, true, &Progress::default())?;
            self.p.step()?;
            if v.ok() != z.sum {
                let _ = fs::remove_file(&cast);
                self.fault(&cast, Reason::BrokenOne);
                continue;
            }
            fs::rename(&cast, self.act(&format!("{c}{NEWER}"))).map_err(end)?;
            success.push((c, z));
        }
        self.write_to_disk()?;
        for (c, _) in &success {
            if self.act(c).symlink_metadata().is_ok() {
                self.to_versions(c)?;
            }
        }
        self.write_to_disk()?;
        for (c, z) in success {
            self.to_spot(&format!("{c}{NEWER}"), &c)?;
            self.s.insert(c, z);
            self.v.copied += 1;
        }
        self.write_to_disk()
    }

    fn erased(&mut self, is_missing: BTreeSet<String>, had_draft: &HashMap<String, u64>, folders: &BTreeSet<String>) -> Result<(), End> {
        let mut based_on = BTreeMap::<String, Vec<String>>::new();
        for c in is_missing {
            based_on.entry(c.split('/').next().unwrap_or("").to_owned()).or_default().push(c);
        }
        // On case-insensitive disks a new file may already lie under the old name
        let is_live: std::collections::HashSet<String> = self.s.keys().filter(|c| !based_on.values().any(|v| v.binary_search(c).is_ok())).map(|c| titles::composed(c)).collect();
        for (root, co) in based_on {
            let n = co.len() as u64;
            // A folder the user excluded from backup stays on disk
            if !self.z.roots.iter().any(|(j, _)| *j == root) {
                continue;
            }
            if n >= WITHOUT_ASKING && n > had_draft.get(&root).copied().unwrap_or(0) / 4 && !self.z.erased_on_purpose {
                self.v.waiting.push((root, n));
                continue;
            }
            for c in co {
                self.p.further()?;
                // Files only: a folder of the same name may have appeared
                if !is_live.contains(&titles::composed(&c)) && self.act(&c).symlink_metadata().is_ok_and(|m| m.is_file()) {
                    self.to_versions(&c)?;
                }
                self.s.remove(&c);
                self.cleanup_blank(&c, folders);
            }
        }
        Ok(())
    }
    /// Removes empty parent folders gone from the computer; remove_dir refuses non-empty
    fn cleanup_blank(&self, c: &str, folders: &BTreeSet<String>) {
        let mut c = c;
        while let Some((r, _)) = c.rsplit_once('/') {
            if !r.contains('/') || folders.contains(r) || self.unavailable(r) || fs::remove_dir(self.act(r)).is_err() {
                break;
            }
            c = r;
        }
    }
}
