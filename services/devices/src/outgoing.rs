// SPDX-FileCopyrightText: 2026 Leven OS contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//! Outgoing queue kept on disk: nothing is lost on a crash or an offline phone
use serde::{Deserialize, Serialize};
use std::io;
use std::path::{Path, PathBuf};
use zima_connect_net::{Code, Refused};

/// How long to wait for an unreachable device
pub const APPLIES: u64 = 7 * 24 * 3600;

#[derive(Clone, Serialize, Deserialize, PartialEq, Debug)]
pub struct Outgoing {
    pub id: u64,
    pub receiver: String,
    pub name: String,
    pub when: u64,
    #[serde(default)]
    pub files: Vec<String>,
    #[serde(default)]
    pub text: String,
    #[serde(default)]
    pub done: usize,
    pub status: String,
    /// Failure reason: disappeared | drive_full | rejected | read_aloud
    #[serde(default)]
    pub reason: String,
}

pub enum End {
    /// Device unreachable, retried later
    Later,
    Never(&'static str),
}

pub fn parse(e: &anyhow::Error) -> End {
    if let Some(r) = e.downcast_ref::<Refused>() {
        return match r.code {
            Code::Full => End::Never("drive_full"),
            Code::NoAnswer => End::Later,
            _ => End::Never("rejected"),
        };
    }
    match e.chain().find_map(|p| p.downcast_ref::<io::Error>()).map(io::Error::kind) {
        Some(io::ErrorKind::NotFound) => End::Never("disappeared"),
        Some(io::ErrorKind::PermissionDenied) => End::Never("read_aloud"),
        _ => End::Later,
    }
}

pub fn pause(attempt: u32) -> std::time::Duration {
    std::time::Duration::from_secs([5, 15, 30, 60].get(attempt as usize).copied().unwrap_or(120))
}

/// Zips a folder into a temp file, caller deletes it; links are skipped
pub fn pack(folder: &Path, temporary_dir: &Path) -> io::Result<PathBuf> {
    let name = folder.file_name().map(|j| j.to_string_lossy().into_owned()).unwrap_or_else(|| "folder".into());
    std::fs::create_dir_all(temporary_dir)?;
    let goal = temporary_dir.join(format!("{name}.zip"));
    let mut z = zip::ZipWriter::new(io::BufWriter::new(std::fs::File::create(&goal)?));
    let options = zip::write::SimpleFileOptions::default().compression_method(zip::CompressionMethod::Deflated).large_file(true);
    let mut waiting = vec![folder.to_path_buf()];
    while let Some(s) = waiting.pop() {
        for p in std::fs::read_dir(&s)? {
            let p = p?;
            let kind = p.file_type()?;
            let inside = Path::new(&name).join(p.path().strip_prefix(folder).unwrap_or(&p.path())).to_string_lossy().into_owned();
            if kind.is_dir() {
                z.add_directory(inside, options)?;
                waiting.push(p.path());
            } else if kind.is_file() {
                z.start_file(inside, options)?;
                io::copy(&mut std::fs::File::open(p.path())?, &mut z)?;
            }
        }
    }
    io::Write::flush(&mut z.finish()?)?;
    Ok(goal)
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn folder_packs_without_links() {
        let d = std::env::temp_dir().join(format!("zarizeni-zip-{}", std::process::id()));
        std::fs::create_dir_all(d.join("Dovolená/moře")).unwrap();
        std::fs::write(d.join("Dovolená/a.txt"), "ahoj").unwrap();
        std::fs::write(d.join("Dovolená/moře/b.txt"), "voda").unwrap();
        std::os::unix::fs::symlink("/etc/passwd", d.join("Dovolená/tajne")).unwrap();
        let c = pack(&d.join("Dovolená"), &d.join("tmp")).unwrap();
        assert_eq!(c.file_name().unwrap(), "Dovolená.zip");
        let mut a = zip::ZipArchive::new(std::fs::File::open(&c).unwrap()).unwrap();
        assert_eq!(io::read_to_string(a.by_name("Dovolená/moře/b.txt").unwrap()).unwrap(), "voda");
        assert!(a.by_name("Dovolená/a.txt").is_ok());
        assert!(!a.file_names().any(|j| j.contains("tajne")));
        std::fs::remove_dir_all(&d).unwrap();
    }

    #[test]
    fn vanished_file_not_retried() {
        let e = anyhow::Error::from(io::Error::from(io::ErrorKind::NotFound)).context("reading file");
        assert!(matches!(parse(&e), End::Never("disappeared")));
        assert!(matches!(parse(&anyhow::anyhow!("device unreachable: timeout")), End::Later));
    }
}
