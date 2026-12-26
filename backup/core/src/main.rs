// SPDX-FileCopyrightText: 2026 Leven OS contributors
// SPDX-License-Identifier: GPL-3.0-or-later
use std::ffi::OsString;
use std::fmt::Write as _;
use std::io::Read;
use std::path::{Path, PathBuf};
use std::sync::atomic::Ordering::Relaxed;
use std::sync::Arc;
use std::time::{Duration, UNIX_EPOCH};
use leven_backup_core::*;

/// Old files are checked in this many parts, one per run
const PARTS: u32 = 30;

fn t(s: &str) -> String {
    let mut v = String::from("\"");
    for z in s.chars() {
        match z {
            '"' | '\\' => { v.push('\\'); v.push(z) }
            z if (z as u32) < 0x20 => { let _ = write!(v, "\\u{:04x}", z as u32); }
            z => v.push(z),
        }
    }
    v.push('"');
    v
}
fn c(p: &Path) -> String {
    t(&p.to_string_lossy())
}
fn list<T>(v: &[T], f: impl Fn(&T) -> String) -> String {
    format!("[{}]", v.iter().map(f).collect::<Vec<_>>().join(","))
}
fn end(k: Option<End>) -> String {
    k.map_or("\"\"".into(), |k| format!("\"{k:?}\""))
}
fn faults(v: &[Fault], most: usize) -> String {
    let mut v: Vec<_> = v.iter().collect();
    v.sort_by_key(|z| matches!(z.reason, Reason::LinkItem | Reason::Special));
    list(&v[..v.len().min(most)], |z| format!("{{\"path\":{},\"reason\":\"{:?}\"}}", c(&z.path), z.reason))
}

fn main() {
    let a: Vec<OsString> = std::env::args_os().skip(1).collect();
    let s = |i: usize| a.get(i).map(|v| v.to_string_lossy().into_owned()).unwrap_or_default();
    let path = |i: usize| a.get(i).map(PathBuf::from).unwrap_or_default();
    let pairs = |od: usize| a.get(od..).unwrap_or_default().chunks_exact(2).map(|d| (d[0].to_string_lossy().into_owned(), PathBuf::from(&d[1]))).collect::<Vec<_>>();
    let p = Arc::new(Progress::default());
    let input = p.clone();
    std::thread::spawn(move || {
        let _ = std::io::stdin().read_to_end(&mut vec![]);
        input.cancel_button.store(true, Relaxed);
    });
    let announce = p.clone();
    std::thread::spawn(move || loop {
        std::thread::sleep(Duration::from_millis(400));
        println!("{{\"progress\":[{},{},{},{}]}}", announce.file_count.load(Relaxed), announce.total_files.load(Relaxed), announce.byte_count.load(Relaxed), announce.total_bytes.load(Relaxed));
    });
    let v = match s(0).as_str() {
        "establish" => match Spot::establish(&path(1), &s(2), &s(3)) {
            Ok(m) => format!("\"end\":\"\",\"path\":{}", c(&m.path)),
            Err(e) => format!("\"end\":\"{}\"", match e.kind() { std::io::ErrorKind::ReadOnlyFilesystem => "ReadOnly", std::io::ErrorKind::StorageFull => "Spot", std::io::ErrorKind::PermissionDenied => "Access", _ => "Disk" }),
        },
        "listing" => format!("\"end\":\"\",\"backup\":{}", list(&Spot::all_items(&path(1)), |m| {
            let when = m.path.join(INTERNAL).join("list").metadata().and_then(|m| m.modified()).ok().and_then(|t| t.duration_since(UNIX_EPOCH).ok()).map_or(0, |d| d.as_secs());
            let name = String::from_utf8_lossy(&titles::read(&m.path.file_name().unwrap_or_default().to_string_lossy())).into_owned();
            format!("{{\"path\":{},\"number\":{},\"name\":{},\"when\":{when},\"folders\":{}}}", c(&m.path), t(&m.number), t(&name), list(&recovery::roots(&m.path), |(z, j)| format!("[{},{}]", t(z), t(j))))
        })),
        "run" => match Spot::find(&path(1), &s(2)) {
            None => "\"end\":\"IsMissing\",\"isFull\":false".into(),
            Some(spot) => {
                let kde = c(&spot.path);
                let roots = pairs(7).into_iter().map(|(j, k)| (titles::write(j.as_bytes()), k)).collect();
                let round_number: u32 = s(6).parse().unwrap_or(0);
                let v = run::launch(&run::Assignment { spot, status: path(3), roots, erased_on_purpose: s(5) == "1", time: s(4), checksum: Some((round_number % PARTS, PARTS)) }, &p);
                let remaining = p.total_bytes.load(Relaxed).saturating_sub(p.byte_count.load(Relaxed));
                format!("\"path\":{kde},\"end\":{},\"isFull\":{},\"total\":{},\"copied\":{},\"stashed\":{},\"hiddenCount\":{},\"faultCount\":{},\"remaining\":{remaining},\"waiting\":{},\"faults\":{}", end(v.end), v.is_full, v.total, v.copied, v.stashed, v.hidden_count, v.fault_count,
                    list(&v.waiting, |(j, n)| format!("[{},{n}]", t(&String::from_utf8_lossy(&titles::read(j))))), faults(&v.faults, 50))
            }
        },
        "restore" => {
            let v = recovery::restore(&path(1), &pairs(2), &p);
            format!("\"end\":{},\"restored\":{},\"previousOnes\":{},\"beside\":{},\"total\":{},\"faultCount\":{},\"faults\":{}", end(v.end), v.restored, v.already_there, v.beside.len(), v.total, v.faults.len(), faults(&v.faults, 50))
        }
        "browse" => match conversion::browse(&path(1), &(2..8).map(path).collect::<Vec<_>>(), &path(8), &p) {
            Ok(v) => format!("\"end\":\"\",\"appdata\":{},\"skipped\":{},\"faultCount\":{},\"pieces\":{}", v.appdata, v.skipped, v.faults.len(),
                list(&v.pieces, |k| format!("{{\"label\":{},\"origin\":{},\"destination\":{},\"fileCount\":{},\"byteCount\":{}}}", t(&k.label), c(&k.origin), c(&k.destination), k.file_count, k.byte_count))),
            Err(k) => format!("\"end\":{}", end(Some(k))),
        },
        "take_over" => {
            let pieces: Vec<_> = a.get(2..).unwrap_or_default().chunks_exact(2).map(|d| (PathBuf::from(&d[0]), PathBuf::from(&d[1]))).collect();
            let v = conversion::take_over(&pieces, &path(1), &p, conversion::usual_reserve);
            format!("\"end\":{},\"takenOver\":{},\"previousOnes\":{},\"beside\":{},\"total\":{},\"skipped\":{},\"isMissing\":{},\"faultCount\":{},\"faults\":{}", end(v.end), v.taken_over, v.already_there, v.beside, v.total, v.skipped, v.is_missing, v.faults.len(), faults(&v.faults, usize::MAX))
        }
        _ => {
            eprintln!("The desktop starts it, no need to run it manually.");
            std::process::exit(2);
        }
    };
    println!("{{\"result\":{{{v}}}}}");
}
