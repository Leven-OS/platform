// SPDX-FileCopyrightText: 2026 Leven OS contributors
// SPDX-License-Identifier: GPL-3.0-or-later
use crate::outgoing::Outgoing;
use serde::{Deserialize, Serialize};
use std::io::Write;
use std::path::{Path, PathBuf};

/// Max pending items; older ones leave the list, files stay
const MAX_KEPT: usize = 50;
pub const BATCH_WINDOW: u64 = 4;

#[derive(Clone, Serialize, Deserialize, PartialEq, Debug)]
pub struct FileEntry {
    pub path: String,
    pub extent: u64,
    pub program: bool,
}

#[derive(Clone, Serialize, Deserialize, PartialEq, Debug)]
pub struct Thing1 {
    pub id: u64,
    /// files | text | link
    pub kind: String,
    pub od: String,
    pub name: String,
    pub when: u64,
    #[serde(default, skip_serializing_if = "Vec::is_empty")]
    pub files: Vec<FileEntry>,
    #[serde(default, skip_serializing_if = "String::is_empty")]
    pub text: String,
}

#[derive(Serialize, Deserialize)]
pub struct Data {
    #[serde(default = "yes")]
    pub is_on: bool,
    #[serde(default)]
    following: u64,
    #[serde(default)]
    pub things: Vec<Thing1>,
    #[serde(default)]
    pub outgoing: Vec<Outgoing>,
}
fn yes() -> bool {
    true
}
impl Default for Data {
    fn default() -> Self {
        Data { is_on: true, following: 0, things: vec![], outgoing: vec![] }
    }
}

pub struct Status {
    path: PathBuf,
    pub data: Data,
}

impl Status {
    pub fn load(path: &Path) -> Status {
        let data = match std::fs::read(path) {
            Ok(b) => serde_json::from_slice(&b).unwrap_or_else(|e| {
                eprintln!("Saved state is damaged, putting it aside: {e}");
                let _ = std::fs::rename(path, path.with_extension("damaged"));
                Data::default()
            }),
            Err(_) => Data::default(),
        };
        Status { path: path.into(), data }
    }

    /// Written atomically, user-readable only, may contain a password from the clipboard
    pub fn save(&self) -> std::io::Result<()> {
        use std::os::unix::fs::OpenOptionsExt;
        let beside = self.path.with_extension("fresh");
        let _ = std::fs::remove_file(&beside);
        let mut f = std::fs::OpenOptions::new().write(true).create_new(true).mode(0o600).open(&beside)?;
        f.write_all(&serde_json::to_vec(&self.data)?)?;
        f.sync_all()?;
        std::fs::rename(&beside, &self.path)
    }

    fn add(&mut self, mut v: Thing1) -> u64 {
        self.data.following += 1;
        v.id = self.data.following;
        let id = v.id;
        self.data.things.push(v);
        let extra = self.data.things.len().saturating_sub(MAX_KEPT);
        self.data.things.drain(..extra);
        id
    }

    pub fn file(&mut self, od: &str, name: &str, s: FileEntry, ted: u64) -> u64 {
        if let Some(v) = self.data.things.iter_mut().rev().find(|v| v.od == od) {
            if v.kind == "files" && ted.saturating_sub(v.when) <= BATCH_WINDOW {
                v.files.push(s);
                v.when = ted;
                return v.id;
            }
        }
        self.add(Thing1 { id: 0, kind: "files".into(), od: od.into(), name: name.into(), when: ted, files: vec![s], text: String::new() })
    }

    pub fn text(&mut self, kind: &str, od: &str, name: &str, text: String, ted: u64) -> u64 {
        self.add(Thing1 { id: 0, kind: kind.into(), od: od.into(), name: name.into(), when: ted, files: vec![], text })
    }

    pub fn send(&mut self, receiver: &str, name: &str, files: Vec<String>, text: String, ted: u64) -> u64 {
        self.data.following += 1;
        self.data.outgoing.push(Outgoing { id: self.data.following, receiver: receiver.into(), name: name.into(), when: ted, files, text, done: 0, status: "is_sending".into(), reason: String::new() });
        self.data.following
    }

    /// Nothing waits for a stranger's device: what was going there when we stopped has failed
    pub fn abandon_nearby(&mut self) {
        for o in self.data.outgoing.iter_mut().filter(|o| crate::strangers::is_nearby(&o.receiver) && o.status != "error") {
            (o.status, o.reason) = ("error".into(), "interrupted".into());
        }
    }

    pub fn is_handled(&mut self, id: u64) {
        self.data.outgoing.retain(|v| v.id != id);
        self.data.things.retain(|v| v.id != id);
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    fn s(c: &str) -> FileEntry {
        FileEntry { path: c.into(), extent: 1, program: false }
    }
    fn fresh(name: &str) -> Status {
        let c = std::env::temp_dir().join(format!("zarizeni-stav-{}-{name}.json", std::process::id()));
        let _ = std::fs::remove_file(&c);
        Status::load(&c)
    }

    #[test]
    fn photo_batch_is_one() {
        let mut t = fresh("spolu");
        let a = t.file("tel", "Telefon", s("1"), 100);
        assert_eq!(t.file("tel", "Telefon", s("2"), 103), a);
        assert_eq!(t.file("tel", "Telefon", s("3"), 107), a, "counts from the last one");
        assert_ne!(t.file("differs", "Jiný", s("4"), 107), a);
        assert_ne!(t.file("tel", "Telefon", s("5"), 120), a);
        assert_eq!(t.data.things.len(), 3);
    }

    #[test]
    fn survives_crash_and_damage() {
        let mut t = fresh("pad");
        let id = t.text("text", "tel", "Telefon", "ahoj".into(), 5);
        t.save().unwrap();
        use std::os::unix::fs::PermissionsExt;
        assert_eq!(std::fs::metadata(&t.path).unwrap().permissions().mode() & 0o777, 0o600);
        let mut z = Status::load(&t.path);
        assert_eq!(z.data.things, t.data.things);
        z.is_handled(id);
        assert!(z.data.things.is_empty());
        assert_ne!(z.text("text", "tel", "Telefon", "2".into(), 6), id, "number does not repeat");
        std::fs::write(&t.path, "{nesmysl").unwrap();
        assert!(Status::load(&t.path).data.is_on);
        assert!(t.path.with_extension("damaged").exists());
        let _ = std::fs::remove_file(t.path.with_extension("damaged"));
    }

    #[test]
    fn list_stays_bounded() {
        let mut t = fresh("strop");
        for n in 0..80 {
            t.text("text", "tel", "T", n.to_string(), n);
        }
        assert_eq!(t.data.things.len(), MAX_KEPT);
        assert_eq!(t.data.things.last().unwrap().text, "79");
    }
}
