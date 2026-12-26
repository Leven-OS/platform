// SPDX-FileCopyrightText: 2026 Leven OS contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//! What happens to a received file before the user sees it: safe name, mode, detection
use std::io::Read;
use std::path::{Path, PathBuf};

/// Bidi control characters could disguise a program as an image, a leading dot hides
pub fn clean_name(name: &str) -> String {
    let without: String = name
        .chars()
        .filter(|c| !c.is_control() && !matches!(*c, '\u{200b}'..='\u{200f}' | '\u{202a}'..='\u{202e}' | '\u{2066}'..='\u{2069}' | '\u{feff}' | '\u{061c}'))
        .collect();
    let without = without.trim().trim_start_matches('.').trim();
    if without.is_empty() { "file".into() } else { without.into() }
}

/// Program, script or shortcut, detected by name and content
pub fn is_program(path: &Path) -> bool {
    const SUFFIXES: [&str; 31] = [
        "exe", "msi", "msix", "appx", "bat", "cmd", "com", "scr", "ps1", "vbs", "js", "jse", "wsf", "hta", "lnk", "reg", "jar", "apk", "appimage", "deb", "rpm", "run", "sh", "bash", "py", "pl",
        "desktop", "flatpakref", "flatpakrepo", "snap", "service",
    ];
    let suffix = path.extension().map(|p| p.to_string_lossy().to_lowercase());
    if suffix.is_some_and(|p| SUFFIXES.contains(&p.as_str())) {
        return true;
    }
    let mut beginning = [0u8; 4];
    let how_many = std::fs::File::open(path).and_then(|mut f| f.read(&mut beginning)).unwrap_or(0);
    let z = &beginning[..how_many];
    z.starts_with(b"\x7fELF") || z.starts_with(b"MZ") || z.starts_with(b"#!")
}

/// Cleans the name, removes execute permission, records the origin; returns the new path
pub fn modify(path: &Path, od: &str) -> PathBuf {
    use std::os::unix::fs::PermissionsExt;
    let name = path.file_name().map(|j| j.to_string_lossy().into_owned()).unwrap_or_default();
    let clean = clean_name(&name);
    let mut kde = path.to_path_buf();
    if clean != name {
        let fresh_one = vacant(&path.with_file_name(&clean));
        // No overwrite: if the name was taken meanwhile, keep the original
        if rustix::fs::renameat_with(rustix::fs::CWD, path, rustix::fs::CWD, &fresh_one, rustix::fs::RenameFlags::NOREPLACE).is_ok() {
            kde = fresh_one;
        }
    }
    if let Ok(u) = std::fs::metadata(&kde) {
        let _ = std::fs::set_permissions(&kde, std::fs::Permissions::from_mode(u.permissions().mode() & 0o666));
    }
    let _ = rustix::fs::setxattr(&kde, "user.xdg.origin.url", format!("device:{od}").as_bytes(), rustix::fs::XattrFlags::empty());
    kde
}

fn vacant(path: &Path) -> PathBuf {
    let stem = path.file_stem().map(|j| j.to_string_lossy().into_owned()).unwrap_or_default();
    let suffix = path.extension().map(|p| format!(".{}", p.to_string_lossy())).unwrap_or_default();
    std::iter::once(path.to_path_buf()).chain((1..).map(|n| path.with_file_name(format!("{stem} ({n}){suffix}")))).find(|c| c.symlink_metadata().is_err()).unwrap()
}

pub fn downloads() -> PathBuf {
    let home_place = PathBuf::from(std::env::var_os("HOME").unwrap_or_default());
    let settings = std::env::var_os("XDG_CONFIG_HOME").map(PathBuf::from).unwrap_or_else(|| home_place.join(".config"));
    let text = std::fs::read_to_string(settings.join("user-dirs.dirs")).unwrap_or_default();
    text.lines()
        .find_map(|r| r.trim().strip_prefix("XDG_DOWNLOAD_DIR=\"")?.strip_suffix('"').map(str::to_owned))
        .map(|c| match c.strip_prefix("$HOME") {
            Some(remainder) => home_place.join(remainder.trim_start_matches('/')),
            None => PathBuf::from(c),
        })
        .filter(|c| c.is_absolute() && *c != home_place)
        .unwrap_or_else(|| home_place.join("Downloads"))
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn name_stays_visible() {
        assert_eq!(clean_name("faktura\u{202e}gpj.exe"), "fakturagpj.exe");
        assert_eq!(clean_name(".bashrc"), "bashrc");
        assert_eq!(clean_name(" \u{200f}. "), "file");
        assert_eq!(clean_name("Dovolená 2026.jpg"), "Dovolená 2026.jpg");
    }

    #[test]
    fn program_detected() {
        let d = std::env::temp_dir().join(format!("zarizeni-{}", std::process::id()));
        std::fs::create_dir_all(&d).unwrap();
        for (name, contents, program) in [("a.EXE", "x", true), ("fotka.jpg", "MZ..", true), ("script", "#!/bin/sh", true), ("fotka2.jpg", "\u{fffd}JFIF", false), ("prazdny.txt", "", false)] {
            std::fs::write(d.join(name), contents).unwrap();
            assert_eq!(is_program(&d.join(name)), program, "{name}");
        }
        std::fs::remove_dir_all(&d).unwrap();
    }

    #[test]
    fn edit_keeps_foreign_file() {
        use std::os::unix::fs::PermissionsExt;
        let d = std::env::temp_dir().join(format!("zarizeni-u-{}", std::process::id()));
        std::fs::create_dir_all(&d).unwrap();
        std::fs::write(d.join("skryty"), "original").unwrap();
        std::fs::write(d.join(".skryty"), "fresh").unwrap();
        std::fs::set_permissions(d.join(".skryty"), std::fs::Permissions::from_mode(0o755)).unwrap();
        let kde = modify(&d.join(".skryty"), "Telefon");
        assert_eq!(kde, d.join("skryty (1)"));
        assert_eq!(std::fs::read_to_string(d.join("skryty")).unwrap(), "original");
        assert_eq!(std::fs::metadata(&kde).unwrap().permissions().mode() & 0o111, 0);
        std::fs::remove_dir_all(&d).unwrap();
    }
}
