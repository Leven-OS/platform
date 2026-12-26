// SPDX-FileCopyrightText: 2026 Leven OS contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//! Name, vendor, version, icon and installer of .exe/.msi, or .lnk target; read-only, in bwrap
use pelite::{FileMap, PeFile};
use serde_json::{json, Map, Value};
use std::io::Cursor;

const RT_MANIFEST: u32 = 24;
const LNK: [u8; 20] = [0x4c, 0, 0, 0, 1, 0x14, 2, 0, 0, 0, 0, 0, 0xc0, 0, 0, 0, 0, 0, 0, 0x46];

fn main() {
    let v = std::env::args_os().nth(1).and_then(|c| {
        let map = FileMap::open(&c).ok()?;
        let b = map.as_ref();
        if b.starts_with(b"\xd0\xcf\x11\xe0\xa1\xb1\x1a\xe1") { msi(&c) } else if b.starts_with(b"MZ") { exe(b) } else if b.starts_with(&LNK) { lnk(b) } else { None }
    });
    println!("{}", v.unwrap_or_else(|| json!({ "error": "unreadable" })));
}

fn modify(s: &str) -> String {
    let s: String = s.chars().map(|z| if z.is_control() { ' ' } else { z }).collect();
    s.split_whitespace().collect::<Vec<_>>().join(" ").chars().take(80).collect()
}

fn find(kde: &[u8], co: &[u8]) -> bool { kde.windows(co.len()).any(|o| o == co) }

fn msi(path: &std::ffi::OsStr) -> Option<Value> {
    let mut b = msi::open(path).ok()?;
    let mut v = Map::new();
    v.insert("kind".into(), "msi".into());
    v.insert("installer".into(), "msi".into());
    let lines = b.select_rows(msi::Select::table("Property")).ok()?;
    for r in lines {
        if r.len() < 2 { continue; }
        let (Some(k), Some(h)) = (r[0].as_str(), r[1].as_str()) else { continue };
        let key = match k { "ProductName" => "label", "Manufacturer" => "vendor", "ProductVersion" => "version", _ => continue };
        v.insert(key.into(), modify(h).into());
    }
    Some(v.into())
}

fn exe(b: &[u8]) -> Option<Value> {
    let pe = PeFile::from_bytes(b).ok()?;
    let mut v = Map::new();
    let mut manifest = String::new();
    let mut texts = String::new();
    v.insert("kind".into(), "exe".into());
    v.insert("processor".into(), pe.file_header().Machine.into());
    if let Ok(sources) = pe.resources() {
        if let Ok(info) = sources.version_info() {
            let mut languages = info.translation().to_vec();
            languages.sort_by_key(|j| j.lang_id != 0x409 && j.lang_id != 0);
            for (ours, key) in [("label", "ProductName"), ("vendor", "CompanyName"), ("version", "ProductVersion"), ("description", "FileDescription"), ("original", "OriginalFilename"), ("", "Comments"), ("", "InternalName")] {
                let h = languages.iter().filter_map(|j| info.value(*j, key)).map(|h| modify(&h)).find(|h| !h.is_empty()).unwrap_or_default();
                texts += &h;
                texts.push('\n');
                if !ours.is_empty() && !h.is_empty() { v.insert(ours.into(), h.into()); }
            }
        }
        if let Ok(m) = sources.find_resource(&[pelite::resources::Name::Id(RT_MANIFEST), pelite::resources::Name::Id(1)]) {
            manifest = String::from_utf8_lossy(&m[..m.len().min(64 << 10)]).into_owned();
        }
        if let Some(p) = sources.icons().filter_map(|i| i.ok()).next().and_then(|(_, group)| {
            let mut d = Vec::new();
            group.write(&mut d).ok()?;
            png(&d)
        }) {
            v.insert("icon".into(), p.iter().map(|x| format!("{x:02x}")).collect::<String>().into());
        }
    }
    let administrator = manifest.contains("requireAdministrator");
    // Installer data follows the program
    let end = pe.section_headers().iter().map(|s| s.PointerToRawData as usize + s.SizeOfRawData as usize).max().unwrap_or(0).min(b.len());
    let za = &b[end..b.len().min(end + (64 << 10))];
    let male = texts.to_lowercase();
    let kind = if manifest.contains("JR.Inno.Setup") || male.contains("inno setup") { "inno" }
        else if manifest.contains("Nullsoft.NSIS") || find(za, b"NullsoftInst") { "nsis" }
        else if pe.section_headers().iter().any(|s| s.Name.starts_with(b".wixburn"[..8].as_ref())) { "burn" }
        else if administrator || ["setup", "install", "update"].iter().any(|s| male.contains(s)) { "differs" }
        else { "" };
    v.insert("installer".into(), kind.into());
    v.insert("administrator".into(), administrator.into());
    // A driver or console program shows no window
    v.insert("window".into(), (pe.optional_header_subsystem() == 2).into());
    Some(v.into())
}

fn png(d: &[u8]) -> Option<Vec<u8>> {
    let s = ico::IconDir::read(Cursor::new(d)).ok()?;
    let o = s.entries().iter().filter(|o| o.width() <= 256).max_by_key(|o| (o.width(), o.bits_per_pixel()))?;
    let mut v = Vec::new();
    o.decode().ok()?.write_png(&mut v).ok()?;
    Some(v)
}

/// Start menu shortcut target, format MS-SHLLINK
fn lnk(b: &[u8]) -> Option<Value> {
    let u16_ = |i: usize| Some(u16::from_le_bytes(b.get(i..i + 2)?.try_into().ok()?) as usize);
    let u32_ = |i: usize| Some(u32::from_le_bytes(b.get(i..i.checked_add(4)?)?.try_into().ok()?) as usize);
    let is_wide = |i: usize, most: usize| -> Option<String> {
        let z: Vec<u16> = b.get(i..)?.chunks_exact(2).take(most).map(|c| u16::from_le_bytes([c[0], c[1]])).take_while(|z| *z != 0).collect();
        Some(String::from_utf16_lossy(&z))
    };
    let narrow = |i: usize| Some(String::from_utf8_lossy(&b.get(i..)?.iter().copied().take(1024).take_while(|z| *z != 0).collect::<Vec<_>>()).into_owned());
    let flags = u32_(0x14)?;
    let mut i = 0x4c;
    if flags & 1 != 0 { i += 2 + u16_(i)?; }
    let mut goal = String::new();
    if flags & 2 != 0 {
        let head = u32_(i + 4)?;
        if u32_(i + 8)? & 1 != 0 {
            goal = if head >= 0x24 { is_wide(i + u32_(i + 28)?, 1024)? } else { narrow(i + u32_(i + 16)?)? };
        }
        i += u32_(i)?;
    }
    let mut arguments = String::new();
    for bit in [2, 3, 4, 5, 6] {
        if flags & (1 << bit) == 0 { continue; }
        let n = u16_(i)?;
        if bit == 5 { arguments = if flags & 0x80 != 0 { is_wide(i + 2, n)? } else { narrow(i + 2)?.chars().take(n).collect() }; }
        i += 2 + n * if flags & 0x80 != 0 { 2 } else { 1 };
    }
    // A path with an environment variable is in the extra data
    while goal.is_empty() {
        let Some(n) = u32_(i).filter(|n| *n >= 8) else { break };
        if u32_(i + 4)? == 0xa000_0001 { goal = is_wide(i + 268, 260)?; }
        i += n;
    }
    Some(json!({ "kind": "lnk", "goal": goal, "arguments": arguments }))
}

trait SubsystemKind { fn optional_header_subsystem(&self) -> u16; }
impl SubsystemKind for PeFile<'_> {
    fn optional_header_subsystem(&self) -> u16 {
        match self.optional_header() { pelite::Wrap::T32(h) => h.Subsystem, pelite::Wrap::T64(h) => h.Subsystem }
    }
}
