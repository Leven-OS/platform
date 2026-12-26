// SPDX-FileCopyrightText: 2026 Leven OS contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//! Backup to external disk without Qt; no stored content is ever deleted, see docs

pub mod run;
pub mod titles;
pub mod recovery;
pub mod conversion;
pub mod list;
#[cfg(test)]
mod tests;

use std::path::{Path, PathBuf};
use std::sync::atomic::{AtomicBool, AtomicU64, Ordering::Relaxed};

pub const CURRENT: &str = "Aktuální";
pub const VERSION: &str = "Starší verze";
pub const INTERNAL: &str = ".backup";
/// Partial file; real names are written with %25, so never end like this
pub const PART: &str = ".%cast";
/// Complete verified file waiting for the swap
pub const NEWER: &str = ".%newer";

#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum Reason {
    Access,
    ChangedDuring,
    LinkItem,
    OtherDisk,
    LongTitle,
    Special,
    RootMissing,
    Big,
    /// The disk copy is damaged and the computer no longer has the file
    BrokenOne,
    /// All zeros, the content probably stayed in the cloud
    Zeros,
    Others,
}
#[derive(Debug, Clone, PartialEq, Eq)]
pub struct Fault {
    pub path: PathBuf,
    pub reason: Reason,
}
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum End {
    Cancelled,
    Spot,
    ReadOnly,
    DiskGone,
    IsRunning,
    ForeignBackup,
    Disk,
}

#[derive(Default)]
pub struct Progress {
    pub cancel_button: AtomicBool,
    pub byte_count: AtomicU64,
    pub total_bytes: AtomicU64,
    pub file_count: AtomicU64,
    pub total_files: AtomicU64,
    #[cfg(test)]
    pub death: AtomicU64,
}
impl Progress {
    pub(crate) fn further(&self) -> Result<(), End> {
        if self.cancel_button.load(Relaxed) { Err(End::Cancelled) } else { Ok(()) }
    }
    pub(crate) fn step(&self) -> Result<(), End> {
        #[cfg(test)]
        if self.death.load(Relaxed) > 0 && self.death.fetch_sub(1, Relaxed) == 1 {
            return Err(End::Disk);
        }
        Ok(())
    }
}

#[derive(Debug, Clone, PartialEq, Eq)]
pub struct Spot {
    pub path: PathBuf,
    pub number: String,
}
impl Spot {
    fn cti(path: &Path) -> Option<Self> {
        let c = std::fs::read_to_string(path.join(INTERNAL).join("number")).ok()?;
        let number = c.trim().to_owned();
        (!number.is_empty()).then(|| Spot { path: path.to_owned(), number })
    }
    pub fn all_items(disk: &Path) -> Vec<Self> {
        let mut v: Vec<_> = std::fs::read_dir(disk.join("Zálohy")).into_iter().flatten().flatten().filter_map(|d| Self::cti(&d.path())).collect();
        v.sort_by(|a, b| a.path.cmp(&b.path));
        v
    }
    pub fn find(disk: &Path, number: &str) -> Option<Self> {
        Self::all_items(disk).into_iter().find(|m| m.number == number)
    }
    /// Creates a new one, taking the next number if another computer uses the name
    pub fn establish(disk: &Path, name: &str, number: &str) -> std::io::Result<Self> {
        if let Some(m) = Self::find(disk, number) {
            return Ok(m);
        }
        let base = titles::write(name.as_bytes());
        let kde = disk.join("Zálohy");
        std::fs::create_dir_all(&kde)?;
        let path = (1..).map(|n| kde.join(if n == 1 { base.clone() } else { format!("{base} ({n})") })).find(|c| c.symlink_metadata().is_err()).unwrap();
        std::fs::create_dir_all(path.join(CURRENT))?;
        std::fs::create_dir_all(path.join(INTERNAL))?;
        std::fs::write(path.join("Přečti mě.txt"), READ)?;
        // Number last: without it the folder is not a backup
        list::write_whole(&path.join(INTERNAL).join("number"), number.as_bytes())?;
        Ok(Spot { path, number: number.to_owned() })
    }
}

const READ: &str = "Tohle je záloha vašich souborů.\r\n\r\nSložka „Aktuální“ je kopie souborů z počítače. Můžete ji otevřít a cokoli z ní zkopírovat, i ve Windows.\r\nVe „Starší verze“ jsou soubory, které jste od té doby změnili nebo smazali, podle dne.\r\n\r\nZnaky, které disk v názvech neumí, jsou zapsané kódem, třeba %3A je dvojtečka.\r\nSoubor s koncovkou .%nove je novější podoba, kterou počítač nestihl dokončit. Je celý, koncovku smažte.\r\n";
