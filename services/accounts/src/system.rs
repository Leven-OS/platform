// SPDX-FileCopyrightText: 2026 Leven OS contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//! The two things the system does for us: drives through GVfs, passwords in the wallet
use crate::provider::{encode, Problem};
use secret_service::{EncryptionType, SecretService};
use std::collections::HashMap;
use std::process::Stdio;
use std::time::Duration;
use tokio::io::AsyncWriteExt;
use tokio::process::Command;

/// Network drives of one server; `root` is like smb://user@host/
pub trait Drives: Send + Sync {
    async fn list(&self, root: &str, password: &str) -> Result<Vec<String>, Problem>;
    /// Returns the folder where the drive appeared, empty when there is none
    async fn mount(&self, root: &str, name: &str, password: &str) -> Result<String, Problem>;
    async fn unmount(&self, root: &str, name: &str);
    async fn path(&self, root: &str, name: &str) -> Option<String>;
}

pub trait Wallet: Send + Sync {
    async fn store(&self, account: &str, password: &str) -> Result<(), Problem>;
    async fn read(&self, account: &str) -> Result<String, Problem>;
    async fn forget(&self, account: &str) -> Result<(), Problem>;
}

/// The private network of a server known only by its ID
pub trait Network: Send + Sync {
    /// Returns our own addresses in that network
    async fn join(&self, id: &str) -> Result<Vec<String>, Problem>;
    async fn leave(&self, id: &str);
}

/// ZeroTier through our administrator helper
pub struct ZeroTier {
    pub helper: String,
    /// Tests run the helper directly
    pub direct: bool,
}

impl ZeroTier {
    pub fn from_environment(helper: &str) -> Self {
        match std::env::var("LEVEN_TRIAL_ZT_HELPER") {
            Ok(helper) => ZeroTier { helper, direct: true },
            Err(_) => ZeroTier { helper: helper.into(), direct: false },
        }
    }

    async fn run(&self, verb: &str, id: &str) -> Result<serde_json::Value, Problem> {
        let mut command = if self.direct { Command::new(&self.helper) } else { Command::new("pkexec") };
        if !self.direct {
            command.arg(&self.helper);
        }
        // Long enough for a person to type the password
        let out = tokio::time::timeout(Duration::from_secs(180), command.args([verb, id]).kill_on_drop(true).output())
            .await
            .map_err(|_| Problem::NotAllowed)?
            .map_err(|_| Problem::Unknown)?;
        // pkexec: 126 the person closed the question, 127 not allowed
        if matches!(out.status.code(), Some(126 | 127)) {
            return Err(Problem::NotAllowed);
        }
        serde_json::from_slice(&out.stdout).map_err(|_| Problem::Unknown)
    }
}

impl Network for ZeroTier {
    async fn join(&self, id: &str) -> Result<Vec<String>, Problem> {
        let answer = self.run("join", id).await?;
        match answer["error"].as_str() {
            None => Ok(serde_json::from_value(answer["addresses"].clone()).unwrap_or_default()),
            Some("zerotier_missing") => Err(Problem::ZeroTierMissing),
            Some("denied") => Err(Problem::Denied),
            Some("unreachable") => Err(Problem::Unreachable),
            Some(_) => Err(Problem::Unknown),
        }
    }

    async fn leave(&self, id: &str) {
        let _ = self.run("leave", id).await;
    }
}

pub struct Gvfs;

impl Gvfs {
    /// Runs gio; the password goes to its standard input, never to the command line
    async fn gio(arguments: &[&str], password: Option<&str>) -> Result<(bool, String, String), Problem> {
        let mut child = Command::new("gio")
            .args(arguments)
            .env("LC_ALL", "C.UTF-8")
            .stdin(Stdio::piped())
            .stdout(Stdio::piped())
            .stderr(Stdio::piped())
            .kill_on_drop(true)
            .spawn()
            .map_err(|_| Problem::MountFailed)?;
        let mut input = child.stdin.take().ok_or(Problem::MountFailed)?;
        if let Some(password) = password {
            // Answers to "Domain" and "Password"; closing the input ends a second round
            let _ = input.write_all(format!("\n{password}\n").as_bytes()).await;
        }
        drop(input);
        let out = tokio::time::timeout(Duration::from_secs(25), child.wait_with_output()).await.map_err(|_| Problem::Unreachable)?.map_err(|_| Problem::MountFailed)?;
        Ok((out.status.success(), String::from_utf8_lossy(&out.stdout).into_owned(), String::from_utf8_lossy(&out.stderr).into_owned()))
    }

    fn url(root: &str, name: &str) -> String {
        format!("{root}{}", encode(name))
    }
}

fn reason(output: &str) -> Problem {
    let text = output.to_ascii_lowercase();
    if text.contains("password") || text.contains("permission denied") || text.contains("access denied") {
        Problem::Denied
    } else if text.contains("unreachable") || text.contains("no route") || text.contains("connection refused") || text.contains("timed out") {
        Problem::Unreachable
    } else {
        Problem::MountFailed
    }
}

/// System and printer shares are not drives for people
pub fn is_drive(name: &str) -> bool {
    !name.is_empty() && !name.ends_with('$') && !name.contains('/') && !["print$", "printers"].contains(&name)
}

impl Drives for Gvfs {
    async fn list(&self, root: &str, password: &str) -> Result<Vec<String>, Problem> {
        let (ok, out, err) = Self::gio(&["mount", root], Some(password)).await?;
        if !ok && !err.contains("already mounted") {
            return Err(reason(&(out + &err)));
        }
        let (ok, out, err) = Self::gio(&["list", root], None).await?;
        if !ok {
            return Err(reason(&err));
        }
        Ok(out.lines().map(str::trim).filter(|n| is_drive(n)).map(String::from).collect())
    }

    async fn mount(&self, root: &str, name: &str, password: &str) -> Result<String, Problem> {
        let url = Self::url(root, name);
        let (ok, out, err) = Self::gio(&["mount", &url], Some(password)).await?;
        if !ok && !err.contains("already mounted") {
            return Err(reason(&(out + &err)));
        }
        // Some servers let the drive connect and refuse only its content
        let (ok, _, err) = Self::gio(&["list", &url], None).await?;
        if !ok {
            self.unmount(root, name).await;
            return Err(reason(&err));
        }
        Ok(self.path(root, name).await.unwrap_or_default())
    }

    async fn unmount(&self, root: &str, name: &str) {
        let _ = Self::gio(&["mount", "-u", &Self::url(root, name)], None).await;
    }

    async fn path(&self, root: &str, name: &str) -> Option<String> {
        let (ok, out, _) = Self::gio(&["info", &Self::url(root, name)], None).await.ok()?;
        if !ok {
            return None;
        }
        Some(out.lines().find_map(|l| l.strip_prefix("local path: ")).unwrap_or_default().to_string())
    }
}

/// The Secret Service of the session, KWallet in our system
pub struct SessionWallet {
    pub application: String,
}

impl SessionWallet {
    fn attributes<'a>(&'a self, account: &'a str) -> HashMap<&'a str, &'a str> {
        HashMap::from([("application", self.application.as_str()), ("account", account)])
    }

    async fn run(&self, account: &str, password: Option<&str>, forget: bool) -> Result<Option<String>, secret_service::Error> {
        let service = SecretService::connect(EncryptionType::Dh).await?;
        let found = service.search_items(self.attributes(account)).await?;
        if let Some(password) = password {
            let collection = service.get_default_collection().await?;
            collection.unlock().await?;
            collection.create_item(&format!("Leven OS: {account}"), self.attributes(account), password.as_bytes(), true, "text/plain").await?;
            return Ok(None);
        }
        for item in found.unlocked.iter().chain(&found.locked) {
            item.unlock().await?;
            if forget {
                item.delete().await?;
            } else {
                return Ok(String::from_utf8(item.get_secret().await?).ok());
            }
        }
        Ok(None)
    }

    async fn limited(&self, account: &str, password: Option<&str>, forget: bool) -> Result<Option<String>, Problem> {
        // Long enough for a person to unlock the wallet
        tokio::time::timeout(Duration::from_secs(90), self.run(account, password, forget)).await.map_err(|_| Problem::Wallet)?.map_err(|_| Problem::Wallet)
    }
}

impl Wallet for SessionWallet {
    async fn store(&self, account: &str, password: &str) -> Result<(), Problem> {
        self.limited(account, Some(password), false).await.map(|_| ())
    }
    async fn read(&self, account: &str) -> Result<String, Problem> {
        self.limited(account, None, false).await?.ok_or(Problem::Wallet)
    }
    async fn forget(&self, account: &str) -> Result<(), Problem> {
        self.limited(account, None, true).await.map(|_| ())
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn drives_and_reasons() {
        assert!(is_drive("ZimaOS-HD") && is_drive("Jana fotky"));
        assert!(!is_drive("IPC$") && !is_drive("print$") && !is_drive(""));
        assert_eq!(reason("Password required for share x"), Problem::Denied);
        assert_eq!(reason("Failed to mount: Connection refused"), Problem::Unreachable);
    }
}
