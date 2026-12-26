// SPDX-FileCopyrightText: 2026 Leven OS contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//! Invariant: backed-up content stays on disk and restore into empty matches
use crate::run::{launch, Outcome, Assignment};
use crate::*;
use std::collections::{BTreeMap, BTreeSet};
use std::fs;
use std::os::unix::fs::{symlink, PermissionsExt};
use std::sync::atomic::AtomicU32;

struct Attempt { d: PathBuf, seen: BTreeSet<Vec<u8>>, run: u32 }
impl Drop for Attempt {
    fn drop(&mut self) {
        let _ = std::process::Command::new("chmod").args(["-R", "u+rwX"]).arg(&self.d).status();
        let _ = fs::remove_dir_all(&self.d);
    }
}
static N: AtomicU32 = AtomicU32::new(0);
fn attempt() -> Attempt {
    let d = std::env::current_exe().unwrap().parent().unwrap().join(format!("zaloha-zkouska-{}-{}", std::process::id(), N.fetch_add(1, Relaxed)));
    for s in ["disk", "domov/Dokumenty", "domov/Obrázky"] {
        fs::create_dir_all(d.join(s)).unwrap();
    }
    Attempt { d, seen: BTreeSet::new(), run: 0 }
}
fn files(kde: &Path) -> BTreeMap<PathBuf, Vec<u8>> {
    let (mut v, mut z) = (BTreeMap::new(), vec![kde.to_owned()]);
    while let Some(s) = z.pop() {
        for d in fs::read_dir(&s).into_iter().flatten().flatten() {
            let (c, m) = (d.path(), d.path().symlink_metadata().unwrap());
            if m.is_dir() { z.push(c) } else if m.is_file() { v.insert(c.strip_prefix(kde).unwrap().to_owned(), fs::read(&c).unwrap_or_default()); }
        }
    }
    v
}
impl Attempt {
    fn write_out(&self, c: &str, t: impl AsRef<[u8]>) {
        let c = self.d.join("domov").join(c);
        fs::create_dir_all(c.parent().unwrap()).unwrap();
        fs::write(c, t).unwrap();
    }
    fn dom(&self, c: &str) -> PathBuf {
        self.d.join("domov").join(c)
    }
    fn spot(&self) -> Spot {
        Spot::establish(&self.d.join("disk"), "máma: notebook", "cislo-1").unwrap()
    }
    fn act(&self) -> PathBuf {
        self.spot().path.join(CURRENT)
    }
    fn assignment(&mut self) -> Assignment {
        self.run += 1;
        let roots = ["Dokumenty", "Obrázky"].map(|k| (titles::write(k.as_bytes()), self.dom(k))).to_vec();
        Assignment { spot: self.spot(), status: self.d.join("status"), roots, erased_on_purpose: false, time: format!("2026-12-24 18.30.{:02}", self.run), checksum: None }
    }
    fn back_up(&mut self) -> Outcome {
        let z = self.assignment();
        self.back_up_with(z, &Progress::default())
    }
    fn back_up_with(&mut self, z: Assignment, p: &Progress) -> Outcome {
        let v = launch(&z, p);
        if v.is_full {
            self.seen.extend(self.on_screen().into_values());
        }
        self.law();
        v
    }
    fn on_screen(&self) -> BTreeMap<PathBuf, Vec<u8>> {
        files(&self.d.join("domov")).into_iter().filter(|(c, _)| !c.to_string_lossy().split('/').any(|d| d.starts_with('.'))).collect()
    }
    fn law(&self) {
        let there: BTreeSet<_> = files(&self.d.join("disk")).into_values().collect();
        for o in &self.seen {
            assert!(there.contains(o), "content „{}“ disappeared from backup after run {}", String::from_utf8_lossy(&o[..o.len().min(40)]), self.run);
        }
    }
    fn restore(&self, destination: &str) -> (recovery::Outcome, BTreeMap<PathBuf, Vec<u8>>) {
        let destination = self.d.join(destination);
        let k: Vec<_> = recovery::roots(&self.spot().path).into_iter().map(|(z, j)| (z, destination.join(j))).collect();
        let v = recovery::restore(&self.spot().path, &k, &Progress::default());
        (v, files(&destination))
    }
    fn matches(&self) {
        let _ = fs::remove_dir_all(self.d.join("recovery"));
        let (v, je) = self.restore("recovery");
        assert_eq!(v.faults, vec![]);
        assert_eq!(je, self.on_screen());
    }
}

#[test]
fn titles_round_trip() {
    let mut everything: Vec<Vec<u8>> = ["a:b", "100% sleva.txt", "%3A", "%~abcdefgh", "x.%nove", "CON.txt", "com1", "COM10", "konec.", "mezera ", "\u{1}", "žluťoučký kůň", "...", "a\\b?*"].iter().map(|s| s.as_bytes().to_vec()).collect();
    everything.push(vec![b'x', 0xff, 0xc3]);
    for j in &everything {
        let z = titles::write(j);
        assert_eq!(titles::read(&z), *j, "{z}");
        assert!(!z.contains(['"', '*', ':', '<', '>', '?', '\\', '|']) && !z.ends_with(['.', ' ']) && !z.ends_with(NEWER) && !z.ends_with(PART), "{z}");
    }
    assert_eq!(titles::write(b"zprava.pdf"), "zprava.pdf");
    assert_ne!(titles::write(b"con"), "con");
    assert_eq!(titles::write(b"COM10"), "COM10");
    let j = [b"Foto.jpg".to_vec(), b"foto.jpg".to_vec(), b"differs".to_vec()];
    let z: Vec<_> = titles::folder_encoding(&j).into_iter().flatten().collect();
    assert_ne!(titles::composed(&z[0]), titles::composed(&z[1]));
    assert!(z[0].ends_with(".jpg") && z[2] == "differs", "{z:?}");
    for (z, j) in z.iter().zip(&j) {
        assert_eq!(titles::read(z), *j);
    }
    assert_eq!(titles::folder_encoding(&["ž".repeat(120).into_bytes(), "a".repeat(255).into_bytes()])[1], None);
}

#[test]
fn everyday_life() {
    let mut p = attempt();
    p.write_out("Dokumenty/smlouva: nájem?.odt", "jedna");
    p.write_out("Obrázky/léto/kůň.jpg", "picture");
    p.write_out("Dokumenty/prazdny", "");
    p.write_out("Dokumenty/.skryty", "tajne");
    symlink("/etc/passwd", p.dom("Dokumenty/odkaz")).unwrap();
    let v = p.back_up();
    assert!(v.is_full && v.copied == 3 && v.hidden_count == 1 && v.stashed == 0, "{v:?}");
    assert_eq!(v.faults.len(), 1);
    p.matches();
    let v = p.back_up();
    assert!(v.is_full && v.copied == 0 && !p.spot().path.join(VERSION).exists(), "{v:?}");
    p.write_out("Dokumenty/smlouva: nájem?.odt", "dva");
    fs::remove_file(p.dom("Obrázky/léto/kůň.jpg")).unwrap();
    p.write_out("Obrázky/zima.jpg", "zima");
    let v = p.back_up();
    assert!(v.is_full && v.copied == 2 && v.stashed == 2, "{v:?}");
    p.matches();
    assert_eq!(fs::read(p.spot().path.join(VERSION).join("2026-12-24 18.30.03/Obrázky/léto/kůň.jpg")).unwrap(), b"picture");
}

#[test]
fn death_after_each_step() {
    let mut step = 1;
    loop {
        let mut p = attempt();
        p.write_out("Dokumenty/a", "a1");
        p.write_out("Dokumenty/b", "b1");
        p.write_out("Dokumenty/smazat", "s1");
        p.write_out("Obrázky/stara/f1", "foto1");
        p.write_out("Obrázky/stara/f2", "foto2");
        p.write_out("Dokumenty/soubor", "bude slozka");
        // Make old files really old so the times differ
        for c in ["a", "b"] {
            fs::File::options().write(true).open(p.dom("Dokumenty").join(c)).unwrap().set_modified(std::time::UNIX_EPOCH + std::time::Duration::from_secs(1_000_000_000)).unwrap();
        }
        assert!(p.back_up().is_full);
        p.write_out("Dokumenty/a", "a2 delsi");
        p.write_out("Dokumenty/b", "b2");
        p.write_out("Dokumenty/novy", "n");
        fs::remove_file(p.dom("Dokumenty/smazat")).unwrap();
        fs::remove_file(p.dom("Dokumenty/soubor")).unwrap();
        p.write_out("Dokumenty/soubor/uvnitr", "u");
        fs::rename(p.dom("Obrázky/stara"), p.dom("Obrázky/nova")).unwrap();
        let old = files(&p.d.join("status"));
        let z = p.assignment();
        let v = p.back_up_with(z, &Progress { death: step.into(), ..Default::default() });
        let (o, je) = p.restore("po-smrti");
        assert_eq!(o.faults, vec![], "step {step}");
        let all_contents: BTreeSet<_> = je.values().map(|v| String::from_utf8_lossy(v).into_owned()).collect();
        for pairs in [["a1", "a2 delsi"], ["b1", "b2"], ["foto1", "foto1"], ["foto2", "foto2"]] {
            assert!(pairs.iter().any(|o| all_contents.contains(*o)), "step {step}: missing {pairs:?}, got {all_contents:?}");
        }
        if v.end.is_none() {
            assert!(step > 20, "test died too few times: {step}");
            break;
        }
        // The local list was lost or not saved
        match step % 3 {
            0 => fs::remove_dir_all(p.d.join("status")).unwrap(),
            1 => for (c, o) in &old { fs::write(p.d.join("status").join(c), o).unwrap() },
            _ => {}
        }
        let v = p.back_up();
        assert!(v.is_full, "step {step}: {v:?}");
        println!("step {step}");
        p.matches();
        assert!(!files(&p.spot().path).keys().any(|c| c.to_string_lossy().contains(".%")), "step {step}");
        step += 1;
    }
}

#[test]
fn blank_home_erases_nothing() {
    let mut p = attempt();
    for i in 0..30 {
        p.write_out(&format!("Dokumenty/{i}"), format!("d{i}"));
    }
    p.write_out("Obrázky/x/tajne", "t");
    assert!(p.back_up().is_full);
    // Documents gone, Pictures empty
    fs::rename(p.dom("Dokumenty"), p.dom("jinam")).unwrap();
    fs::rename(p.dom("Obrázky/x"), p.d.join("schovane")).unwrap();
    let v = p.back_up();
    assert!(!v.is_full && v.stashed == 0 && v.faults.iter().all(|z| z.reason == Reason::RootMissing) && v.faults.len() == 2, "{v:?}");
    fs::rename(p.dom("jinam"), p.dom("Dokumenty")).unwrap();
    fs::rename(p.d.join("schovane"), p.dom("Obrázky/x")).unwrap();
    fs::set_permissions(p.dom("Obrázky/x"), fs::Permissions::from_mode(0)).unwrap();
    let v = p.back_up();
    assert!(!v.is_full && v.stashed == 0 && v.faults[0].reason == Reason::Access, "{v:?}");
    fs::set_permissions(p.dom("Obrázky/x"), fs::Permissions::from_mode(0o755)).unwrap();
    for i in 5..30 {
        fs::remove_file(p.dom(&format!("Dokumenty/{i}"))).unwrap();
    }
    p.write_out("Dokumenty/nove", "newer");
    let v = p.back_up();
    assert!(v.waiting == [("Dokumenty".to_owned(), 25)] && v.stashed == 0 && v.copied == 1 && !v.is_full, "{v:?}");
    let mut z = p.assignment();
    z.erased_on_purpose = true;
    let v = p.back_up_with(z, &Progress::default());
    assert!(v.is_full && v.stashed == 25, "{v:?}");
    p.matches();
}

#[test]
fn two_computers_same_name() {
    let mut p = attempt();
    p.write_out("Dokumenty/a", "prvni pocitac");
    assert!(p.back_up().is_full);
    let disk = p.d.join("disk");
    let second_one = Spot::establish(&disk, "máma: notebook", "cislo-2").unwrap();
    assert_ne!(second_one.path, p.spot().path);
    assert_eq!(Spot::all_items(&disk).len(), 2);
    let mut z = p.assignment();
    fs::create_dir_all(p.d.join("domov2")).unwrap();
    fs::write(p.d.join("domov2/b"), "druhy").unwrap();
    (z.spot, z.status, z.roots) = (second_one, p.d.join("stav2"), vec![("Dokumenty".into(), p.d.join("domov2"))]);
    assert!(launch(&z, &Progress::default()).is_full);
    p.law();
    p.matches();
    z.spot.number = "cislo-3".into();
    assert_eq!(launch(&z, &Progress::default()).end, Some(End::ForeignBackup));
    // Unplugged disk: no backup in the empty mount point
    z.spot.path = p.d.join("nothing");
    assert_eq!(launch(&z, &Progress::default()).end, Some(End::DiskGone));
    assert!(!p.d.join("nothing").exists());
}

#[test]
fn same_size_and_time() {
    let mut p = attempt();
    p.write_out("Dokumenty/a", "stary");
    assert!(p.back_up().is_full);
    let time = p.dom("Dokumenty/a").metadata().unwrap().modified().unwrap();
    p.write_out("Dokumenty/a", "novy!");
    fs::File::options().write(true).open(p.dom("Dokumenty/a")).unwrap().set_modified(time).unwrap();
    assert_eq!(p.back_up().copied, 1);
    p.matches();
    fs::File::options().write(true).open(p.dom("Dokumenty/a")).unwrap().set_modified(std::time::UNIX_EPOCH).unwrap();
    let v = p.back_up();
    assert!(v.is_full && v.copied == 0 && v.stashed == 0, "{v:?}");
}

#[test]
fn damaged_disk_detected() {
    let mut p = attempt();
    p.write_out("Dokumenty/a", "dulezite");
    p.write_out("Dokumenty/b", "bbb");
    assert!(p.back_up().is_full);
    fs::write(p.act().join("Dokumenty/a"), "dulezitX").unwrap();
    p.seen.clear();
    let (o, _) = p.restore("vadna");
    assert_eq!(o.faults.iter().map(|z| z.reason).collect::<Vec<_>>(), [Reason::BrokenOne]);
    let mut z = p.assignment();
    z.checksum = Some((0, 1));
    let v = p.back_up_with(z, &Progress::default());
    assert!(v.is_full && v.copied == 1, "{v:?}");
    p.matches();
}

#[test]
fn lost_and_truncated_list() {
    let mut p = attempt();
    p.write_out("Dokumenty/a:b", "1");
    p.write_out("Dokumenty/Foto", "velke");
    p.write_out("Dokumenty/foto", "male");
    assert!(p.back_up().is_full);
    fs::remove_dir_all(p.d.join("status")).unwrap();
    let s = p.spot().path.join(INTERNAL);
    let entire = fs::read(s.join("list")).unwrap();
    fs::write(s.join("list"), &entire[..entire.len() - 20]).unwrap();
    assert!(list::cti(&s.join("list")).is_none() && list::cti(&s.join("list.2")).is_some());
    fs::remove_file(s.join("list.2")).unwrap();
    p.matches();
    let v = p.back_up();
    assert!(v.is_full && v.copied == 0 && v.stashed == 0, "{v:?}");
    p.matches();
}

#[test]
fn renamed_folder_not_copied() {
    let mut p = attempt();
    for i in 0..40 {
        p.write_out(&format!("Obrázky/dovolena/{i}.jpg"), format!("foto {i}"));
    }
    assert!(p.back_up().is_full);
    fs::rename(p.dom("Obrázky/dovolena"), p.dom("Obrázky/Chorvatsko: 2026")).unwrap();
    let v = p.back_up();
    assert!(v.is_full && v.relocated == 40 && v.copied == 0 && v.stashed == 0, "{v:?}");
    assert!(!p.act().join("Obrázky/dovolena").exists());
    p.matches();
}

#[test]
fn file_and_folder_swap() {
    let mut p = attempt();
    p.write_out("Dokumenty/x", "file");
    p.write_out("Dokumenty/y/a", "ve slozce");
    p.write_out("Dokumenty/y/b/c", "hluboko");
    assert!(p.back_up().is_full);
    fs::remove_file(p.dom("Dokumenty/x")).unwrap();
    fs::remove_dir_all(p.dom("Dokumenty/y")).unwrap();
    p.write_out("Dokumenty/x/a", "nova slozka");
    p.write_out("Dokumenty/y", "novy soubor");
    assert!(p.back_up().is_full);
    p.matches();
    assert!(p.back_up().is_full);
    p.matches();
}

#[test]
fn erased_backup_gets_supplemented() {
    let mut p = attempt();
    p.write_out("Dokumenty/a", "a");
    p.write_out("Dokumenty/b", "b");
    assert!(p.back_up().is_full);
    fs::remove_file(p.act().join("Dokumenty/a")).unwrap();
    fs::write(p.act().join("Dokumenty/b"), "prepsano").unwrap();
    p.seen.clear();
    let v = p.back_up();
    assert!(v.is_full && v.copied == 2, "{v:?}");
    p.matches();
}

#[test]
fn old_list_loses() {
    let mut p = attempt();
    p.write_out("Dokumenty/a", "a1");
    assert!(p.back_up().is_full);
    let old = files(&p.d.join("status"));
    p.write_out("Dokumenty/a", "a2");
    assert!(p.back_up().is_full);
    for (c, o) in &old { fs::write(p.d.join("status").join(c), o).unwrap() }
    p.write_out("Dokumenty/a", "a1");
    assert!(p.back_up().is_full);
    p.matches();
}

#[test]
fn restore_overwrites_nothing() {
    let mut p = attempt();
    p.write_out("Dokumenty/a.txt", "ze zalohy");
    p.write_out("Dokumenty/b.txt", "stejny");
    assert!(p.back_up().is_full);
    for c in [p.act(), p.act().join("Dokumenty"), p.spot().path] {
        fs::set_permissions(c, fs::Permissions::from_mode(0o555)).unwrap();
    }
    fs::create_dir_all(p.d.join("o/Dokumenty")).unwrap();
    fs::write(p.d.join("o/Dokumenty/a.txt"), "rozepsane v pocitaci").unwrap();
    fs::write(p.d.join("o/Dokumenty/b.txt"), "stejny").unwrap();
    let (v, je) = p.restore("o");
    assert!(v.restored == 1 && v.already_there == 1 && v.beside.len() == 1, "{v:?}");
    assert_eq!(je[Path::new("Dokumenty/a.txt")], b"rozepsane v pocitaci");
    assert_eq!(je[Path::new("Dokumenty/a (ze zálohy).txt")], b"ze zalohy");
    for evil in ["%2E%2E", "..%2F..%2Fetc", ".ssh"] {
        fs::set_permissions(p.act(), fs::Permissions::from_mode(0o755)).unwrap();
        fs::create_dir_all(p.act().join(evil)).unwrap();
    }
    assert_eq!(recovery::roots(&p.spot().path), [("Dokumenty".to_owned(), "Dokumenty".to_owned())]);
    let (v, _) = p.restore("o");
    assert!(v.restored == 0 && v.already_there == 2, "{v:?}");
}

#[test]
fn cancel_and_concurrency() {
    let mut p = attempt();
    p.write_out("Dokumenty/a", "a");
    let z = p.assignment();
    let v = launch(&z, &Progress { cancel_button: true.into(), ..Default::default() });
    assert!(v.end == Some(End::Cancelled) && !v.is_full);
    fs::create_dir_all(&z.status).unwrap();
    let f = fs::File::create(z.status.join("lockscreen")).unwrap();
    rustix::fs::flock(&f, rustix::fs::FlockOperation::NonBlockingLockExclusive).unwrap();
    assert_eq!(launch(&z, &Progress::default()).end, Some(End::IsRunning));
    drop(f);
    assert!(p.back_up().is_full);
    p.matches();
}

// --- Takeover from an old computer

struct Old { p: Attempt, u: PathBuf }
fn old() -> Old {
    let p = attempt();
    let u = p.d.join("disk/Users/mama");
    let s = Old { p, u };
    s.write_out("Documents/smlouva.docx", "smlouva");
    s.write_out("Pictures/Sleva%20: 50 %~abcdefgh.jpg", "foto");
    s.write_out("OneDrive/Dokumenty/z cloudu.txt", "cloud");
    s.write_out("Fotky z dovolené/more.jpg", "more");
    s.write_out("AppData/Local/x", "vnitrnosti");
    s.write_out("ntuser.dat", "registr");
    s.write_out("Documents/desktop.ini", "smeti");
    s.write_out("volny.txt", "volny");
    s
}
impl Old {
    fn write_out(&self, c: &str, t: impl AsRef<[u8]>) {
        let c = self.u.join(c);
        fs::create_dir_all(c.parent().unwrap()).unwrap();
        fs::write(c, t).unwrap();
    }
    fn nas(&self, c: &str) -> PathBuf { self.p.d.join("nas").join(c) }
    fn overview(&self) -> conversion::Overview {
        let targets = ["Dokumenty", "Obrázky", "Hudba", "Videa", "Stažené", "Plocha"].map(|c| self.nas(c));
        conversion::browse(&self.u, &targets, &self.nas("Ze starého počítače"), &Progress::default()).unwrap()
    }
    fn take(&self, p: &Progress) -> conversion::Outcome {
        let pieces: Vec<_> = self.overview().pieces.into_iter().map(|k| (k.origin, k.destination)).collect();
        conversion::take_over(&pieces, &self.p.d.join("stav/prevzate"), p, |_| 0)
    }
}

#[test]
fn takeover_places_things() {
    let s = old();
    let pred = files(&s.u);
    let r = s.overview();
    assert!(r.appdata && r.skipped == 1 && r.faults.is_empty(), "{r:?}");
    let v = s.take(&Progress::default());
    assert!(v.end.is_none() && v.taken_over == 5 && v.total == 5 && v.faults.is_empty(), "{v:?}");
    let je: Vec<_> = files(&s.p.d.join("nas")).into_keys().map(|c| c.to_string_lossy().into_owned()).collect();
    assert_eq!(je, ["Dokumenty/smlouva.docx", "Dokumenty/z cloudu.txt", "Obrázky/Sleva%20: 50 %~abcdefgh.jpg", "Ze starého počítače/Fotky z dovolené/more.jpg", "Ze starého počítače/volny.txt"]);
    assert_eq!(files(&s.u), pred);
    fs::write(s.nas("Dokumenty/smlouva.docx"), "upraveno").unwrap();
    fs::rename(s.nas("Ze starého počítače/volny.txt"), s.nas("Dokumenty/jinde.txt")).unwrap();
    s.write_out("Documents/nove.txt", "newer");
    let v = s.take(&Progress::default());
    assert!(v.taken_over == 1 && v.already_there == 5 && v.beside == 0, "{v:?}");
    assert_eq!(fs::read(s.nas("Dokumenty/smlouva.docx")).unwrap(), b"upraveno");
    assert!(!s.nas("Ze starého počítače/volny.txt").exists());
}

#[test]
fn takeover_reports_missing() {
    let s = old();
    s.write_out("Pictures/jen v cloudu.jpg", vec![0u8; 200_000]);
    s.write_out("Pictures/zavrene/x", "x");
    s.write_out(&format!("Documents/{}.txt", "a".repeat(200)), "ok");
    fs::create_dir_all(s.nas("Dokumenty")).unwrap();
    fs::write(s.nas("Dokumenty/smlouva.docx"), "moje jina").unwrap();
    symlink("/etc", s.u.join("Documents/ven")).unwrap();
    symlink("../Music", s.u.join("Documents/My Music")).unwrap();
    symlink(&s.u, s.u.join("Pictures/dokola")).unwrap();
    fs::set_permissions(s.u.join("Pictures/zavrene"), fs::Permissions::from_mode(0)).unwrap();
    let v = s.take(&Progress::default());
    let mut d: Vec<_> = v.faults.iter().map(|z| (z.path.file_name().unwrap().to_string_lossy().into_owned(), z.reason)).collect();
    d.sort_by(|a, b| a.0.cmp(&b.0));
    assert_eq!(d, [("dokola".into(), Reason::LinkItem), ("jen v cloudu.jpg".into(), Reason::Zeros), ("ven".into(), Reason::LinkItem), ("zavrene".into(), Reason::Access)]);
    assert!(v.taken_over + v.already_there < v.total && v.beside == 1);
    assert_eq!(fs::read(s.nas("Dokumenty/smlouva.docx")).unwrap(), b"moje jina");
    assert_eq!(fs::read(s.nas("Dokumenty/smlouva (ze starého počítače).docx")).unwrap(), b"smlouva");
    assert!(!s.nas("Obrázky/jen v cloudu.jpg").exists());
    symlink("/etc", s.p.d.join("link")).unwrap();
    assert!(conversion::browse(&s.p.d.join("link"), &[], Path::new("/nic"), &Progress::default()).is_err());
}

#[test]
fn takeover_survives_kill() {
    for step in 1.. {
        let s = old();
        let v = s.take(&Progress { death: step.into(), ..Default::default() });
        let end = v.end.is_none();
        let v = s.take(&Progress::default());
        assert!(v.end.is_none() && v.beside == 0 && v.taken_over + v.already_there == 5, "step {step}: {v:?}");
        let je = files(&s.p.d.join("nas"));
        assert!(je.len() == 5 && !je.keys().any(|c| c.ends_with(".takeover.part")), "step {step}: {je:?}");
        if end { assert!(step > 10); break }
    }
    let s = old();
    let v = conversion::take_over(&[(s.u.join("Documents"), s.nas("Dokumenty"))], &s.p.d.join("stav/x"), &Progress::default(), |_| u64::MAX / 2);
    assert!(v.end == Some(End::Spot) && v.is_missing > 0 && !s.nas("Dokumenty").exists(), "{v:?}");
}

#[test]
fn takeover_long_title() {
    // Such a long name cannot be created here, only shortening is tested
    let j = "ж".repeat(240) + ".jpeg";
    let mut z = vec![];
    let k = conversion::short_name(std::ffi::OsStr::new(&j), Path::new("x"), &mut z);
    assert!(k.len() <= 255 && k.to_string_lossy().ends_with(".jpeg") && z[0].reason == Reason::LongTitle, "{k:?}");
    assert_ne!(k, conversion::short_name(std::ffi::OsStr::new(&(j.clone() + ".jpeg")), Path::new("x"), &mut z));
}

/// /dev/full cannot fake it, a full disk is tested on a small tmpfs if available
#[test]
fn disk_full() {
    let Ok(small_calendar) = std::env::var("MALY_DISK") else { eprintln!("without MALY_DISK a full disk is not tested"); return };
    let mut p = attempt();
    p.write_out("Dokumenty/a", "male");
    p.write_out("Dokumenty/velky", vec![5u8; 4 << 20]);
    let mut z = p.assignment();
    z.spot = Spot::establish(Path::new(&small_calendar), "x", "cislo-9").unwrap();
    let v = launch(&z, &Progress::default());
    assert!(v.end == Some(End::Spot) && v.copied == 1, "{v:?}");
    assert_eq!(fs::read(z.spot.path.join(CURRENT).join("Dokumenty/a")).unwrap(), b"male");
}
