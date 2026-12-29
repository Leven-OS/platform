// SPDX-FileCopyrightText: 2026 Leven OS contributors
// SPDX-License-Identifier: GPL-3.0-or-later
use crate::provider::*;
use crate::system::{Drives, Network, Wallet};
use serde::{Deserialize, Serialize};
use std::io::Write;
use std::path::PathBuf;
use std::sync::{Arc, Mutex};

#[derive(Serialize, Deserialize, Clone, PartialEq, Debug)]
pub struct Drive {
    pub name: String,
    /// The person wants it connected
    pub on: bool,
    #[serde(default)]
    pub path: String,
}

/// Saved without the password
#[derive(Serialize, Deserialize, Clone, PartialEq, Debug)]
pub struct Account {
    pub id: String,
    pub provider: String,
    pub address: String,
    pub user: String,
    pub name: String,
    pub drives: Vec<Drive>,
    #[serde(default)]
    pub problem: String,
    /// ZeroTier network of a server added by its ID, empty otherwise
    #[serde(default)]
    pub network: String,
}

pub struct Accounts<D, W, N> {
    pub providers: Vec<Arc<dyn Provider>>,
    pub drives: D,
    pub wallet: W,
    pub network: N,
    file: PathBuf,
    saved: Mutex<Vec<Account>>,
}

impl<D: Drives, W: Wallet, N: Network> Accounts<D, W, N> {
    pub fn new(providers: Vec<Arc<dyn Provider>>, drives: D, wallet: W, network: N, file: PathBuf) -> Self {
        let saved = std::fs::read(&file).ok().and_then(|b| serde_json::from_slice(&b).ok()).unwrap_or_default();
        Accounts { providers, drives, wallet, network, file, saved: Mutex::new(saved) }
    }

    pub fn provider(&self, kind: &str) -> Result<Arc<dyn Provider>, Problem> {
        self.providers.iter().find(|p| p.describe().kind == kind).cloned().ok_or(Problem::BadInput)
    }

    pub fn list(&self) -> Vec<Account> {
        self.saved.lock().unwrap().clone()
    }

    fn get(&self, id: &str) -> Result<Account, Problem> {
        self.list().into_iter().find(|a| a.id == id).ok_or(Problem::BadInput)
    }

    fn keep(&self, account: Option<Account>, id: &str) -> Result<(), Problem> {
        let mut saved = self.saved.lock().unwrap();
        let at = saved.iter().position(|a| a.id == id);
        match (account, at) {
            (Some(a), Some(i)) => saved[i] = a,
            (Some(a), None) => saved.push(a),
            (None, Some(i)) => drop(saved.remove(i)),
            (None, None) => {}
        }
        let write = || -> std::io::Result<()> {
            use std::os::unix::fs::{DirBuilderExt, OpenOptionsExt};
            if let Some(folder) = self.file.parent() {
                std::fs::DirBuilder::new().recursive(true).mode(0o700).create(folder)?;
            }
            let next = self.file.with_extension("new");
            let mut f = std::fs::OpenOptions::new().write(true).create(true).truncate(true).mode(0o600).open(&next)?;
            f.write_all(&serde_json::to_vec_pretty(&*saved)?)?;
            f.sync_all()?;
            std::fs::rename(next, &self.file)
        };
        write().map_err(|_| Problem::Unknown)
    }

    /// Signs in, saves the password and connects every drive the person may open
    pub async fn add(&self, kind: &str, address: &str, user: &str, password: &str) -> Result<Account, Problem> {
        let provider = self.provider(kind)?;
        let network = if is_remote_id(address) { address.trim().to_ascii_lowercase() } else { String::new() };
        let typed = if network.is_empty() { clean_address(address)? } else { String::new() };
        let user = user.trim();
        if user.is_empty() || password.is_empty() || user.chars().chain(password.chars()).any(char::is_control) {
            return Err(Problem::BadInput);
        }
        // A network another account already uses is not joined again
        let known = self.list().into_iter().find(|a| !network.is_empty() && a.network == network).map(|a| a.address);
        let joined = !network.is_empty() && known.is_none();
        let address = match known {
            Some(address) => address,
            None if network.is_empty() => typed,
            None => self.reach(&provider, &network).await?,
        };
        let (p, a, u, w) = (provider.clone(), address.clone(), user.to_string(), password.to_string());
        let signed = tokio::task::spawn_blocking(move || p.sign_in(&a, &u, &w)).await.map_err(|_| Problem::Unknown).and_then(|r| r);
        let id = format!("{kind}:{user}@{}", if network.is_empty() { &address } else { &network });
        let before = self.get(&id).ok();
        let signed = match signed {
            Ok(signed) => self.wallet.store(&id, password).await.map(|_| signed),
            Err(e) => Err(e),
        };
        // Nothing stays behind when signing in fails
        if signed.is_err() && joined {
            self.network.leave(&network).await;
        }
        let signed = signed?;
        let name = if signed.name.is_empty() { provider.describe().name.to_string() } else { signed.name };
        let account = Account { id: id.clone(), provider: kind.into(), address, user: user.into(), name, drives: before.map(|a| a.drives).unwrap_or_default(), problem: String::new(), network };
        let account = self.attach(account, password).await;
        self.keep(Some(account.clone()), &id)?;
        Ok(account)
    }

    /// Joins the server's network and finds the server there
    async fn reach(&self, provider: &Arc<dyn Provider>, network: &str) -> Result<String, Problem> {
        let own = self.network.join(network).await?;
        let provider = provider.clone();
        let found = tokio::task::spawn_blocking(move || provider.find_in(&own)).await.ok().flatten();
        if found.is_none() {
            self.network.leave(network).await;
        }
        found.ok_or(Problem::Unreachable)
    }

    /// Brings the drive list up to date and connects the wanted ones
    async fn attach(&self, mut account: Account, password: &str) -> Account {
        let Ok(provider) = self.provider(&account.provider) else { return account };
        let root = provider.drive_root(&account.address, &account.user);
        let names = match self.drives.list(&root, password).await {
            Ok(names) => names,
            Err(e) => {
                account.problem = e.code().into();
                return account;
            }
        };
        let mut drives = Vec::new();
        let mut problem = None;
        for name in names {
            let on = account.drives.iter().find(|d| d.name == name).is_none_or(|d| d.on);
            if !on {
                drives.push(Drive { name, on, path: String::new() });
                continue;
            }
            match self.drives.mount(&root, &name, password).await {
                Ok(path) => drives.push(Drive { name, on, path }),
                // Not this person's drive
                Err(Problem::Denied) => {}
                Err(e) => {
                    problem = Some(e);
                    drives.push(Drive { name, on, path: String::new() });
                }
            }
        }
        account.problem = problem.map_or(String::new(), |p| p.code().into());
        account.drives = drives;
        account
    }

    /// Used after sign-in to the computer and by "Try again"
    pub async fn connect(&self, id: &str) -> Result<Account, Problem> {
        let mut account = self.get(id)?;
        let password = self.wallet.read(id).await?;
        let provider = self.provider(&account.provider)?;
        let (p, a, u, w) = (provider, account.address.clone(), account.user.clone(), password.clone());
        // A changed password must not be tried against SMB again and again
        match tokio::task::spawn_blocking(move || p.sign_in(&a, &u, &w)).await.map_err(|_| Problem::Unknown)? {
            Ok(_) => account = self.attach(account, &password).await,
            Err(e) => account.problem = e.code().into(),
        }
        self.keep(Some(account.clone()), id)?;
        Ok(account)
    }

    pub async fn set_drive(&self, id: &str, name: &str, on: bool) -> Result<Account, Problem> {
        let mut account = self.get(id)?;
        let root = self.provider(&account.provider)?.drive_root(&account.address, &account.user);
        let at = account.drives.iter().position(|d| d.name == name).ok_or(Problem::BadInput)?;
        let path = if on {
            let password = self.wallet.read(id).await?;
            self.drives.mount(&root, name, &password).await?
        } else {
            self.drives.unmount(&root, name).await;
            String::new()
        };
        account.drives[at] = Drive { name: name.into(), on, path };
        self.keep(Some(account.clone()), id)?;
        Ok(account)
    }

    /// Disconnects the drives and forgets the password; nothing on the server changes
    pub async fn remove(&self, id: &str) -> Result<(), Problem> {
        let account = self.get(id)?;
        let root = self.provider(&account.provider)?.drive_root(&account.address, &account.user);
        for drive in &account.drives {
            self.drives.unmount(&root, &drive.name).await;
        }
        self.wallet.forget(id).await?;
        self.keep(None, id)?;
        if !account.network.is_empty() && !self.list().iter().any(|a| a.network == account.network) {
            self.network.leave(&account.network).await;
        }
        Ok(())
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::zimaos::{tests::fake_server, ZimaOs};
    use std::collections::{BTreeSet, HashMap};

    #[derive(Default)]
    struct FakeDrives {
        mounted: Mutex<BTreeSet<String>>,
    }
    impl Drives for FakeDrives {
        async fn list(&self, _: &str, _: &str) -> Result<Vec<String>, Problem> {
            Ok(vec!["ZimaOS-HD".into(), "Photos".into(), "Somebody else".into()])
        }
        async fn mount(&self, _: &str, name: &str, password: &str) -> Result<String, Problem> {
            if name == "Somebody else" || password != "right" {
                return Err(Problem::Denied);
            }
            self.mounted.lock().unwrap().insert(name.into());
            Ok(format!("/net/{name}"))
        }
        async fn unmount(&self, _: &str, name: &str) {
            self.mounted.lock().unwrap().remove(name);
        }
        async fn path(&self, _: &str, _: &str) -> Option<String> {
            None
        }
    }

    #[derive(Default)]
    struct FakeWallet(Mutex<HashMap<String, String>>);
    impl Wallet for FakeWallet {
        async fn store(&self, account: &str, password: &str) -> Result<(), Problem> {
            self.0.lock().unwrap().insert(account.into(), password.into());
            Ok(())
        }
        async fn read(&self, account: &str) -> Result<String, Problem> {
            self.0.lock().unwrap().get(account).cloned().ok_or(Problem::Wallet)
        }
        async fn forget(&self, account: &str) -> Result<(), Problem> {
            self.0.lock().unwrap().remove(account);
            Ok(())
        }
    }

    #[derive(Default)]
    struct FakeNetwork(Mutex<BTreeSet<String>>);
    impl Network for FakeNetwork {
        async fn join(&self, id: &str) -> Result<Vec<String>, Problem> {
            self.0.lock().unwrap().insert(id.into());
            Ok(vec!["10.147.20.7/24".into()])
        }
        async fn leave(&self, id: &str) {
            self.0.lock().unwrap().remove(id);
        }
    }

    type Fake = Accounts<FakeDrives, FakeWallet, FakeNetwork>;

    fn accounts_at(file: &std::path::Path, server: Option<String>) -> Fake {
        let zima = ZimaOs { smb_port: None, only: server.map(|s| vec![s]) };
        Accounts::new(vec![Arc::new(zima)], FakeDrives::default(), FakeWallet::default(), FakeNetwork::default(), file.into())
    }

    fn accounts(file: &std::path::Path) -> Fake {
        accounts_at(file, None)
    }

    fn mounted(a: &Fake) -> Vec<String> {
        a.drives.mounted.lock().unwrap().iter().cloned().collect()
    }

    #[tokio::test]
    async fn add_switch_and_remove() {
        let folder = std::env::temp_dir().join(format!("leven-accounts-test-{}", std::process::id()));
        let file = folder.join("accounts.json");
        let a = accounts(&file);
        let server = fake_server(true);

        assert_eq!(a.add("zimaos", &server, "jana", "wrong").await, Err(Problem::WrongPassword));
        assert!(a.list().is_empty() && a.wallet.0.lock().unwrap().is_empty());

        let account = a.add("zimaos", &server, "jana", "right").await.unwrap();
        assert_eq!(account.name, "ZimaCube");
        assert_eq!(account.drives.iter().map(|d| d.name.as_str()).collect::<Vec<_>>(), ["ZimaOS-HD", "Photos"]);
        assert_eq!(mounted(&a), ["Photos", "ZimaOS-HD"]);
        assert!(!std::fs::read_to_string(&file).unwrap().contains("right"), "password in the file");

        a.set_drive(&account.id, "Photos", false).await.unwrap();
        a.connect(&account.id).await.unwrap();
        assert_eq!(mounted(&a), ["ZimaOS-HD"], "a switched off drive stays off");
        assert_eq!(accounts(&file).list(), a.list(), "survives a restart");

        a.wallet.store(&account.id, "changed").await.unwrap();
        assert_eq!(a.connect(&account.id).await.unwrap().problem, "wrong_password");

        a.remove(&account.id).await.unwrap();
        assert!(mounted(&a).is_empty() && a.list().is_empty() && a.wallet.0.lock().unwrap().is_empty());
        std::fs::remove_dir_all(folder).unwrap();
    }

    #[tokio::test]
    async fn added_by_id() {
        let folder = std::env::temp_dir().join(format!("leven-accounts-id-{}", std::process::id()));
        let server = fake_server(true);
        let a = accounts_at(&folder.join("accounts.json"), Some(server.clone()));
        let joined = |a: &Fake| a.network.0.lock().unwrap().len();

        assert_eq!(a.add("zimaos", "0123456789ABCDEF", "jana", "wrong").await, Err(Problem::WrongPassword));
        assert_eq!(joined(&a), 0, "a failed sign-in leaves the network");
        let account = a.add("zimaos", "0123456789abcdef", "jana", "right").await.unwrap();
        assert_eq!((account.network.as_str(), account.address.as_str(), joined(&a)), ("0123456789abcdef", server.as_str(), 1));
        assert_eq!(a.add("zimaos", "0123456789abcdef", "jana", "wrong").await, Err(Problem::WrongPassword));
        assert_eq!(joined(&a), 1, "a network in use stays");
        a.remove(&account.id).await.unwrap();
        assert_eq!(joined(&a), 0);
        std::fs::remove_dir_all(folder).unwrap();
    }
}
