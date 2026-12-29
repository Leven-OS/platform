// SPDX-FileCopyrightText: 2026 Leven OS contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//! The only part of online accounts that runs as administrator: joins and leaves one ZeroTier network
use serde_json::{json, Value};
use std::os::unix::fs::MetadataExt;
use std::path::PathBuf;
use std::process::Command;
use std::time::{Duration, Instant};

const CLI: &str = "usr/sbin/zerotier-cli";
const SYSTEMCTL: &str = "usr/bin/systemctl";
const FIREWALL: &str = "usr/bin/firewall-cmd";
/// Who asked for which network, and whether the service was off before us
const STATE: &str = "var/lib/leven-zerotier/networks.json";
const UNIT: &str = "zerotier-one.service";

struct System {
    root: PathBuf,
    patience: Duration,
}

impl System {
    fn new() -> Self {
        // Tests point the helper at a stand-in system; never as administrator
        let administrator = std::fs::metadata("/proc/self").map_or(true, |m| m.uid() == 0);
        match std::env::var_os("LEVEN_TRIAL_ZT_ROOT") {
            Some(root) if !administrator => System { root: root.into(), patience: Duration::from_secs(3) },
            _ => System { root: "/".into(), patience: Duration::from_secs(30) },
        }
    }

    fn run(&self, program: &str, arguments: &[&str]) -> Option<String> {
        let out = Command::new(self.root.join(program)).args(arguments).env_clear().env("LC_ALL", "C.UTF-8").output().ok()?;
        out.status.success().then(|| String::from_utf8_lossy(&out.stdout).into_owned())
    }

    fn networks(&self) -> Option<Vec<Value>> {
        serde_json::from_str(&self.run(CLI, &["-j", "listnetworks"])?).ok()
    }

    fn network(&self, id: &str) -> Option<Value> {
        self.networks()?.into_iter().find(|n| n["nwid"] == id || n["id"] == id)
    }

    fn state(&self) -> Value {
        std::fs::read(self.root.join(STATE)).ok().and_then(|b| serde_json::from_slice(&b).ok()).unwrap_or_else(|| json!({ "enabled": false, "networks": {} }))
    }

    fn keep(&self, state: &Value) -> Option<()> {
        let file = self.root.join(STATE);
        std::fs::create_dir_all(file.parent()?).ok()?;
        std::fs::write(file, state.to_string()).ok()
    }

    /// Nobody from the server's network may open a connection to this computer
    fn close_incoming(&self, device: &str) {
        let interface = format!("--change-interface={device}");
        self.run(FIREWALL, &["--permanent", "--zone=drop", &interface]);
        self.run(FIREWALL, &["--zone=drop", &interface]);
    }

    fn open_again(&self, device: &str) {
        let interface = format!("--remove-interface={device}");
        self.run(FIREWALL, &["--permanent", "--zone=drop", &interface]);
        self.run(FIREWALL, &["--zone=drop", &interface]);
    }

    fn join(&self, id: &str, person: &str) -> Result<Value, &'static str> {
        if !self.root.join(CLI).exists() {
            return Err("zerotier_missing");
        }
        let mut state = self.state();
        if self.run(SYSTEMCTL, &["is-enabled", "--quiet", UNIT]).is_none() {
            state["enabled"] = json!(true);
        }
        self.run(SYSTEMCTL, &["enable", "--now", UNIT]).ok_or("unknown")?;
        let start = Instant::now();
        let before = loop {
            if let Some(list) = self.networks() {
                break list;
            }
            if start.elapsed() > self.patience {
                return Err("unknown");
            }
            std::thread::sleep(Duration::from_millis(500));
        };
        // A network somebody set up themselves stays theirs and as it was
        let theirs = state["networks"][id].is_null() && before.iter().any(|n| n["nwid"] == id);
        if !theirs {
            let mut people: Vec<Value> = state["networks"][id].as_array().cloned().unwrap_or_default();
            if !people.iter().any(|p| p == person) {
                people.push(person.into());
            }
            state["networks"][id] = people.into();
            self.keep(&state).ok_or("unknown")?;
            self.run(CLI, &["join", id]).ok_or("unknown")?;
            // Addresses for the network only: no internet traffic, default route or name servers
            for setting in ["allowGlobal=0", "allowDefault=0", "allowDNS=0"] {
                self.run(CLI, &["set", id, setting]).ok_or("unknown")?;
            }
        }
        let start = Instant::now();
        loop {
            let network = self.network(id).unwrap_or_default();
            let addresses: Vec<&str> = network["assignedAddresses"].as_array().into_iter().flatten().filter_map(Value::as_str).collect();
            match network["status"].as_str() {
                Some("OK") if !addresses.is_empty() => {
                    if !theirs {
                        if let Some(device) = network["portDeviceName"].as_str().filter(|d| !d.is_empty()) {
                            self.close_incoming(device);
                        }
                    }
                    return Ok(json!({ "addresses": addresses }));
                }
                Some("ACCESS_DENIED") => return Err("denied"),
                Some("NOT_FOUND") => return Err("unreachable"),
                _ => {}
            }
            if start.elapsed() > self.patience {
                return Err("unreachable");
            }
            std::thread::sleep(Duration::from_millis(500));
        }
    }

    /// Only networks this helper joined, and only for the person who asked for them
    fn leave(&self, id: &str, person: &str) {
        let mut state = self.state();
        let Some(people) = state["networks"][id].as_array().cloned() else { return };
        let left: Vec<Value> = people.into_iter().filter(|p| p != person).collect();
        let Some(networks) = state["networks"].as_object_mut() else { return };
        if left.is_empty() {
            networks.remove(id);
            if let Some(device) = self.network(id).and_then(|n| n["portDeviceName"].as_str().map(String::from)) {
                self.open_again(&device);
            }
            self.run(CLI, &["leave", id]);
            if networks.is_empty() && state["enabled"] == true {
                self.run(SYSTEMCTL, &["disable", "--now", UNIT]);
                state["enabled"] = json!(false);
            }
        } else {
            networks.insert(id.into(), left.into());
        }
        self.keep(&state);
    }
}

fn main() {
    let arguments: Vec<String> = std::env::args().skip(1).collect();
    let person = std::env::var("PKEXEC_UID").unwrap_or_else(|_| "0".into());
    let system = System::new();
    let answer = match arguments.iter().map(String::as_str).collect::<Vec<_>>()[..] {
        [verb @ ("join" | "leave"), id] if id.len() == 16 && id.bytes().all(|b| matches!(b, b'0'..=b'9' | b'a'..=b'f')) => {
            if verb == "join" {
                system.join(id, &person).unwrap_or_else(|code| {
                    system.leave(id, &person);
                    json!({ "error": code })
                })
            } else {
                system.leave(id, &person);
                json!({})
            }
        }
        _ => json!({ "error": "bad_input" }),
    };
    println!("{answer}");
}
