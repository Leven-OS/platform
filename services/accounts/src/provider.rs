// SPDX-FileCopyrightText: 2026 Leven OS contributors
// SPDX-License-Identifier: GPL-3.0-or-later
use serde::Serialize;

/// Error codes the Settings page turns into sentences
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub enum Problem {
    Unreachable,
    NotThisService,
    WrongPassword,
    TooMany,
    BadInput,
    Wallet,
    MountFailed,
    Denied,
    ZeroTierMissing,
    NotAllowed,
    Unknown,
}

impl Problem {
    pub fn code(self) -> &'static str {
        match self {
            Problem::Unreachable => "unreachable",
            Problem::NotThisService => "not_this_service",
            Problem::WrongPassword => "wrong_password",
            Problem::TooMany => "too_many",
            Problem::BadInput => "bad_input",
            Problem::Wallet => "wallet",
            Problem::MountFailed => "mount_failed",
            Problem::Denied => "denied",
            Problem::ZeroTierMissing => "zerotier_missing",
            Problem::NotAllowed => "not_allowed",
            Problem::Unknown => "unknown",
        }
    }
}

#[derive(Serialize, Clone, PartialEq, Debug)]
pub struct Found {
    /// Host or host:port
    pub address: String,
    pub name: String,
}

#[derive(Serialize)]
pub struct Description {
    pub kind: &'static str,
    pub name: &'static str,
    /// "password" in our window; "browser" is meant for Google and Microsoft
    pub sign_in: &'static str,
    /// "network", "address", "id"
    pub find: &'static [&'static str],
}

pub struct SignedIn {
    /// What the server calls itself, empty when it does not say
    pub name: String,
}

/// One kind of account. Calls block; the service runs them off the main loop.
pub trait Provider: Send + Sync {
    fn describe(&self) -> Description;
    fn search(&self) -> Vec<Found>;
    /// The server inside a network we joined, from our own addresses there ("10.1.2.3/24")
    fn find_in(&self, own: &[String]) -> Option<String>;
    fn sign_in(&self, address: &str, user: &str, password: &str) -> Result<SignedIn, Problem>;
    /// Where the drives are served from, for the mounter
    fn drive_root(&self, address: &str, user: &str) -> String;
}

/// Accepts "nas.local", "10.0.0.5", "10.0.0.5:8080" and "http://10.0.0.5/"
pub fn clean_address(input: &str) -> Result<String, Problem> {
    let text = input.trim();
    let text = text.strip_prefix("http://").unwrap_or(text).trim_end_matches('/');
    let (host, port) = match text.split_once(':') {
        Some((h, p)) => (h, Some(p)),
        None => (text, None),
    };
    let host_ok = !host.is_empty() && host.len() <= 253 && !host.starts_with('-') && host.chars().all(|c| c.is_ascii_alphanumeric() || c == '.' || c == '-');
    let port_ok = port.is_none_or(|p| p.parse::<u16>().is_ok_and(|n| n > 0));
    if host_ok && port_ok { Ok(text.to_ascii_lowercase()) } else { Err(Problem::BadInput) }
}

/// A Remote ID is a ZeroTier network number
pub fn is_remote_id(input: &str) -> bool {
    let text = input.trim();
    text.len() == 16 && text.chars().all(|c| c.is_ascii_hexdigit())
}

/// Percent encoding for one part of a smb:// address
pub fn encode(part: &str) -> String {
    part.bytes()
        .map(|b| if b.is_ascii_alphanumeric() || b"-._~".contains(&b) { (b as char).to_string() } else { format!("%{b:02X}") })
        .collect()
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn address_is_cleaned() {
        assert_eq!(clean_address(" http://NAS.local/ ").unwrap(), "nas.local");
        assert_eq!(clean_address("10.0.0.5:8080").unwrap(), "10.0.0.5:8080");
        for bad in ["", "a b", "x/y", "user@host", "-h", "h:0", "h:port", "https://h"] {
            assert!(clean_address(bad).is_err(), "{bad}");
        }
    }

    #[test]
    fn remote_id_and_encoding() {
        assert!(is_remote_id("0123456789abcdef"));
        assert!(!is_remote_id("0123456789abcde"));
        assert!(!is_remote_id("192.168.100.1000"));
        assert_eq!(encode("Jana Nováková@x"), "Jana%20Nov%C3%A1kov%C3%A1%40x");
    }
}
