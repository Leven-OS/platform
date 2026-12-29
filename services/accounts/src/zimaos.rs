// SPDX-FileCopyrightText: 2026 Leven OS contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//! ZimaOS and CasaOS: found by asking port 80, signed in over its HTTP API, drives over SMB
use crate::provider::*;
use serde_json::{json, Value};
use std::net::{Ipv4Addr, SocketAddr, TcpStream};
use std::time::Duration;

const ANSWER: Duration = Duration::from_secs(8);
const PROBE: Duration = Duration::from_millis(700);

pub struct ZimaOs {
    /// Port of the SMB server, changed only by tests
    pub smb_port: Option<u16>,
    /// Addresses to probe instead of the local network, for tests
    pub only: Option<Vec<String>>,
}

impl ZimaOs {
    pub fn from_environment() -> Self {
        ZimaOs {
            smb_port: std::env::var("LEVEN_TRIAL_SMB_PORT").ok().and_then(|p| p.parse().ok()),
            only: std::env::var("LEVEN_TRIAL_SCAN").ok().map(|l| l.split(',').map(String::from).collect()),
        }
    }
}

fn agent(timeout: Duration) -> ureq::Agent {
    // A local server must not go through a proxy or send the password elsewhere
    ureq::Agent::config_builder().timeout_global(Some(timeout)).http_status_as_error(false).max_redirects(0).proxy(None).build().into()
}

fn read(response: &mut ureq::http::Response<ureq::Body>) -> Option<Value> {
    let text = response.body_mut().with_config().limit(256 * 1024).read_to_string().ok()?;
    serde_json::from_str(&text).ok()
}

/// Unauthenticated question every ZimaOS and CasaOS answers
fn is_zima(address: &str, timeout: Duration) -> bool {
    let Ok(mut response) = agent(timeout).get(format!("http://{address}/v1/users/status")).call() else { return false };
    response.status() == 200 && read(&mut response).is_some_and(|v| v["data"]["initialized"].is_boolean())
}

/// The /24 around our own address in a joined network
fn members(own: &[String]) -> Vec<Ipv4Addr> {
    let mut all = Vec::new();
    for ip in own.iter().filter_map(|a| a.split('/').next()?.parse::<Ipv4Addr>().ok()).filter(Ipv4Addr::is_private) {
        let [a, b, c, own] = ip.octets();
        all.extend((1..255).filter(|d| *d != own).map(|d| Ipv4Addr::new(a, b, c, d)));
    }
    all
}

/// Anybody with the ID can be a member, so never guess between several servers
fn choose(found: Vec<Found>) -> Option<String> {
    let first = found.iter().find(|f| f.address.ends_with(".1"));
    first.or_else(|| (found.len() == 1).then(|| &found[0])).map(|f| f.address.clone())
}

fn only_zima(candidates: Vec<String>) -> Vec<Found> {
    std::thread::scope(|scope| {
        let tasks: Vec<_> = candidates.iter().map(|a| scope.spawn(move || is_zima(a, Duration::from_secs(3)).then(|| Found { address: a.clone(), name: "ZimaOS".into() }))).collect();
        tasks.into_iter().filter_map(|t| t.join().ok().flatten()).collect()
    })
}

/// The /24 around each address of a real network card
fn neighbours(ip_json: &str) -> Vec<Ipv4Addr> {
    let cards: Vec<Value> = serde_json::from_str(ip_json).unwrap_or_default();
    let mut all = Vec::new();
    for card in cards {
        let name = card["ifname"].as_str().unwrap_or("");
        if ["docker", "br-", "veth", "virbr", "tun", "wg", "zt", "tailscale"].iter().any(|p| name.starts_with(p)) {
            continue;
        }
        for info in card["addr_info"].as_array().into_iter().flatten() {
            let Some(ip) = info["local"].as_str().and_then(|s| s.parse::<Ipv4Addr>().ok()) else { continue };
            if !ip.is_private() {
                continue;
            }
            let [a, b, c, own] = ip.octets();
            all.extend((1..255).filter(|d| *d != own).map(|d| Ipv4Addr::new(a, b, c, d)));
        }
    }
    all.sort();
    all.dedup();
    all.truncate(1024);
    all
}

fn local_hosts() -> Vec<String> {
    let out = std::process::Command::new("ip").args(["-j", "-4", "addr", "show", "scope", "global"]).output();
    listening(out.map(|o| neighbours(&String::from_utf8_lossy(&o.stdout))).unwrap_or_default())
}

/// Hosts that answer on port 80
fn listening(hosts: Vec<Ipv4Addr>) -> Vec<String> {
    std::thread::scope(|scope| {
        let tasks: Vec<_> = hosts
            .chunks(16)
            .map(|group| scope.spawn(move || group.iter().filter(|ip| TcpStream::connect_timeout(&SocketAddr::from((**ip, 80)), PROBE).is_ok()).map(|ip| ip.to_string()).collect::<Vec<_>>()))
            .collect();
        tasks.into_iter().flat_map(|t| t.join().unwrap_or_default()).collect()
    })
}

impl Provider for ZimaOs {
    fn describe(&self) -> Description {
        Description { kind: "zimaos", name: "ZimaOS", sign_in: "password", find: &["network", "address", "id"] }
    }

    fn search(&self) -> Vec<Found> {
        only_zima(self.only.clone().unwrap_or_else(local_hosts))
    }

    fn find_in(&self, own: &[String]) -> Option<String> {
        // A fresh network needs a moment before the members see each other
        (0..3).find_map(|_| choose(only_zima(self.only.clone().unwrap_or_else(|| listening(members(own))))))
    }

    fn sign_in(&self, address: &str, user: &str, password: &str) -> Result<SignedIn, Problem> {
        let http = agent(ANSWER);
        // The password is sent only to something that answers like ZimaOS
        let mut status = http.get(format!("http://{address}/v1/users/status")).call().map_err(|_| Problem::Unreachable)?;
        if !read(&mut status).is_some_and(|v| v["data"]["initialized"].is_boolean()) {
            return Err(Problem::NotThisService);
        }
        let mut response = http.post(format!("http://{address}/v1/users/login")).send_json(json!({ "username": user, "password": password })).map_err(|_| Problem::Unreachable)?;
        let code = response.status().as_u16();
        if code == 429 {
            return Err(Problem::TooMany);
        }
        let body = read(&mut response);
        let token = body.as_ref().and_then(|b| b["data"]["token"]["access_token"].as_str());
        let Some(token) = token else {
            return Err(if (400..500).contains(&code) { Problem::WrongPassword } else { Problem::NotThisService });
        };
        let name = http
            .get(format!("http://{address}/v2/zimaos/device/info"))
            .header("Authorization", token)
            .call()
            .ok()
            .filter(|r| r.status() == 200)
            .and_then(|mut r| read(&mut r))
            .and_then(|v| v["device_name"].as_str().map(|s| s.chars().take(64).collect()))
            .unwrap_or_default();
        Ok(SignedIn { name })
    }

    fn drive_root(&self, address: &str, user: &str) -> String {
        let host = address.split(':').next().unwrap_or(address);
        let port = self.smb_port.map(|p| format!(":{p}")).unwrap_or_default();
        format!("smb://{}@{host}{port}/", encode(user))
    }
}

#[cfg(test)]
pub mod tests {
    use super::*;
    use std::io::{BufRead, BufReader, Read, Write};

    /// A ZimaOS that knows one person, jana with the password "right"
    pub fn fake_server(zima: bool) -> String {
        let listener = std::net::TcpListener::bind("127.0.0.1:0").unwrap();
        let address = listener.local_addr().unwrap().to_string();
        std::thread::spawn(move || {
            for stream in listener.incoming() {
                let Ok(mut stream) = stream else { break };
                let mut reader = BufReader::new(stream.try_clone().unwrap());
                let (mut first, mut length, mut token) = (String::new(), 0, false);
                reader.read_line(&mut first).unwrap();
                loop {
                    let mut line = String::new();
                    reader.read_line(&mut line).unwrap();
                    let lower = line.to_ascii_lowercase();
                    if let Some(v) = lower.strip_prefix("content-length:") {
                        length = v.trim().parse().unwrap();
                    }
                    token |= lower.trim() == "authorization: tok";
                    if line.trim().is_empty() {
                        break;
                    }
                }
                let mut body = vec![0; length];
                reader.read_exact(&mut body).unwrap();
                let sent: Value = serde_json::from_slice(&body).unwrap_or_default();
                let path = first.split(' ').nth(1).unwrap_or("");
                let (code, answer) = match path {
                    _ if !zima => (200, json!({ "hello": "router" })),
                    "/v1/users/status" => (200, json!({ "success": 200, "data": { "initialized": true } })),
                    "/v1/users/login" if sent["username"] == "jana" && sent["password"] == "right" => (200, json!({ "success": 200, "data": { "token": { "access_token": "tok" } } })),
                    "/v1/users/login" if sent["username"] == "flood" => (429, json!({})),
                    "/v1/users/login" => (400, json!({ "success": 10013 })),
                    "/v2/zimaos/device/info" if token => (200, json!({ "device_name": "ZimaCube" })),
                    _ => (401, json!({})),
                };
                let answer = answer.to_string();
                let _ = write!(stream, "HTTP/1.1 {code} X\r\nContent-Length: {}\r\nConnection: close\r\n\r\n{answer}", answer.len());
            }
        });
        address
    }

    #[test]
    fn signs_in_and_reads_the_name() {
        let z = ZimaOs { smb_port: None, only: None };
        let server = fake_server(true);
        assert_eq!(z.sign_in(&server, "jana", "right").map(|s| s.name), Ok("ZimaCube".into()));
        assert_eq!(z.sign_in(&server, "jana", "wrong").err(), Some(Problem::WrongPassword));
        assert_eq!(z.sign_in(&server, "flood", "x").err(), Some(Problem::TooMany));
        assert_eq!(z.sign_in(&fake_server(false), "jana", "right").err(), Some(Problem::NotThisService));
        assert_eq!(z.sign_in("127.0.0.1:1", "jana", "right").err(), Some(Problem::Unreachable));
    }

    #[test]
    fn search_keeps_only_zima() {
        let (zima, router) = (fake_server(true), fake_server(false));
        let z = ZimaOs { smb_port: None, only: Some(vec![router, zima.clone(), "127.0.0.1:1".into()]) };
        assert_eq!(z.search(), vec![Found { address: zima, name: "ZimaOS".into() }]);
    }

    #[test]
    fn only_private_networks_are_probed() {
        let ip = r#"[{"ifname":"eth0","addr_info":[{"local":"192.168.1.7"}]},{"ifname":"docker0","addr_info":[{"local":"172.17.0.1"}]},{"ifname":"eth1","addr_info":[{"local":"8.8.8.8"}]}]"#;
        let hosts = neighbours(ip);
        assert_eq!(hosts.len(), 253);
        assert!(hosts.iter().all(|h| h.octets()[..3] == [192, 168, 1]));
    }

    #[test]
    fn server_in_a_joined_network() {
        let hosts = members(&["10.147.20.77/24".into(), "8.8.8.8/32".into(), "junk".into()]);
        assert!(hosts.len() == 253 && hosts[0] == Ipv4Addr::new(10, 147, 20, 1));
        let found = |a: &[&str]| a.iter().map(|a| Found { address: (*a).into(), name: String::new() }).collect::<Vec<_>>();
        assert_eq!(choose(found(&["10.0.0.9", "10.0.0.1"])), Some("10.0.0.1".into()));
        assert_eq!(choose(found(&["10.0.0.9"])), Some("10.0.0.9".into()));
        assert_eq!(choose(found(&["10.0.0.9", "10.0.0.8"])), None);
    }

    #[test]
    fn drive_address() {
        assert_eq!(ZimaOs { smb_port: None, only: None }.drive_root("10.0.0.5:8080", "jana k"), "smb://jana%20k@10.0.0.5/");
    }
}
