// SPDX-FileCopyrightText: 2026 Leven OS contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//! Phone and device link: Leven Connect engine, our rules and D-Bus; bus activated
mod file;
mod network;
mod outgoing;
mod status;
mod strangers;

use anyhow::{anyhow, Result};
use futures_util::StreamExt;
use serde_json::json;
use status::{FileEntry, Status};
use std::path::{Path, PathBuf};
use std::sync::{Arc, Mutex};
use std::time::{Duration, Instant, SystemTime, UNIX_EPOCH};
use zbus::message::Type;
use zima_connect_net::{next_event, Cap, Code, Event, Next, Node, NodeConfig, Refused};

const ID: &str = env!("PROJECT_ID");
const PATH: &str = "/Devices";
const APP: &str = "https://github.com/jirkacepelka/zima-connect/releases/latest";
/// Pairing code validity, set by the engine
const CODE_VALIDITY: Duration = Duration::from_secs(15 * 60);

fn ted() -> u64 {
    SystemTime::now().duration_since(UNIX_EPOCH).map_or(0, |d| d.as_secs())
}
fn idle_time() -> Duration {
    Duration::from_millis(std::env::var("LEVEN_TRIAL_IDLE_TIME").ok().and_then(|t| t.parse().ok()).unwrap_or(60_000))
}

struct Service {
    folder: PathBuf,
    status: Mutex<Status>,
    node: tokio::sync::Mutex<Option<Node>>,
    connection: zbus::Connection,
    last_time: Mutex<Instant>,
    code_until: Mutex<Option<Instant>>,
    problem: Mutex<&'static str>,
    /// The engine keeps the port open after stop (Leven Connect 802f585), only exit closes it
    end: tokio::sync::Notify,
    card: Mutex<Option<String>>,
    queue: tokio::sync::Notify,
    /// The "Everyone" mode: LocalSend runs only while this is set
    nearby: tokio::sync::Mutex<Option<zima_connect_net::localsend::LocalSend>>,
    engine: tokio::sync::OnceCell<zima_connect_net::localsend::LocalSend>,
}

impl Service {
    async fn report(&self, signal: &str, text: Option<&str>) {
        let iface = format!("{ID}.Devices");
        let v = match text {
            Some(t) => self.connection.emit_signal(None::<&str>, PATH, iface.as_str(), signal, &t).await,
            None => self.connection.emit_signal(None::<&str>, PATH, iface.as_str(), signal, &()).await,
        };
        if let Err(e) = v {
            eprintln!("Signal {signal}: {e}");
        }
    }

    fn save(&self) {
        if let Err(e) = self.status.lock().unwrap().save() {
            eprintln!("Failed to save state: {e}");
        }
    }

    fn paired(&self) -> bool {
        self.folder.join("paired").exists()
    }

    async fn launch(self: &Arc<Self>) -> Result<Node> {
        let mut g = self.node.lock().await;
        if let Some(n) = g.as_ref() {
            return Ok(n.clone());
        }
        let downloads = file::downloads();
        std::fs::create_dir_all(&downloads)?;
        *self.card.lock().unwrap() = network::defaults();
        let start = Node::start(NodeConfig {
            data_dir: self.folder.join("motor"),
            download_dir: downloads,
            device_name: computer_name(),
            platform: "linux".into(),
            // Home network only; outside goes via foreign servers, not yet decided
            internet: false,
            hub: None,
        })
        .await;
        let node = match start {
            Ok(n) => n,
            Err(e) => {
                *self.problem.lock().unwrap() = "start";
                return Err(e);
            }
        };
        *self.problem.lock().unwrap() = "";
        for p in node.problems() {
            eprintln!("Saved pairing was damaged: {p}");
        }
        *g = Some(node.clone());
        drop(g);
        self.note_down(&node);
        tokio::spawn(self.clone().listen(node.clone()));
        tokio::spawn(self.clone().keep_sending(node.clone()));
        Ok(node)
    }

    async fn stop_playback(&self) {
        if let Some(n) = self.node.lock().await.take() {
            n.shutdown().await;
        }
        *self.code_until.lock().unwrap() = None;
    }

    /// File that tells the desktop to start the service after login
    fn note_down(&self, node: &Node) {
        let c = self.folder.join("paired");
        if sam(node) {
            let _ = std::fs::remove_file(c);
        } else {
            let _ = std::fs::write(c, "");
        }
    }

    async fn listen(self: Arc<Self>, node: Node) {
        let mut events = node.subscribe();
        while let Some(u) = next_event(&mut events).await {
            // It is reachable, send what is waiting
            self.queue.notify_one();
            match u {
                Next::Event(Event::Paired { peer }) => {
                    if let Err(e) = node.set_peer_caps(&peer.id, vec![Cap::Files, Cap::Clipboard]) {
                        eprintln!("Device permission was not saved: {e}");
                    }
                    *self.code_until.lock().unwrap() = None;
                    self.note_down(&node);
                    self.report("is_attached", Some(&json!({"id": peer.id, "name": file::clean_name(&peer.name)}).to_string())).await;
                }
                Next::Event(Event::Joined { .. } | Event::HouseholdUpdated { .. }) => self.note_down(&node),
                Next::Event(Event::FileReceived { from, from_name, path, size, .. }) => {
                    let name = file::clean_name(&from_name);
                    let kde = file::modify(Path::new(&path), &name);
                    let s = FileEntry { program: file::is_program(&kde), path: kde.to_string_lossy().into_owned(), extent: size };
                    let id = self.status.lock().unwrap().file(&from, &name, s, ted());
                    self.save();
                    tokio::spawn(self.clone().when_done(id));
                }
                Next::Event(Event::Clipboard { from, from_name, text }) => self.receive_text("text", &from, &from_name, text).await,
                Next::Event(Event::OpenUrl { from, from_name, url }) => self.receive_text("link", &from, &from_name, url).await,
                Next::Event(_) => {}
                Next::Missed(how_many) => eprintln!("Lost {how_many} messages, their files are saved in Downloads"),
            }
            self.report("changed", None).await;
        }
    }

    async fn keep_sending(self: Arc<Self>, node: Node) {
        let mut attempt = 0;
        while self.node.lock().await.is_some() {
            let queued = |o: &&outgoing::Outgoing| o.status != "error" && !strangers::is_nearby(&o.receiver);
            let waiting: Vec<_> = self.status.lock().unwrap().data.outgoing.iter().filter(queued).cloned().collect();
            let mut somebody = false;
            for o in &waiting {
                match self.send_one(&node, o.clone()).await {
                    true => somebody = true,
                    false => {}
                }
            }
            attempt = if somebody || waiting.is_empty() { 0 } else { attempt + 1 };
            let remaining = self.status.lock().unwrap().data.outgoing.iter().any(|o| queued(&o));
            let spi = if remaining { outgoing::pause(attempt) } else { Duration::from_secs(24 * 3600) };
            let _ = tokio::time::timeout(spi, self.queue.notified()).await;
        }
    }

    async fn send_one(&self, node: &Node, mut o: outgoing::Outgoing) -> bool {
        let je = |s: &Self| s.status.lock().unwrap().data.outgoing.iter().any(|x| x.id == o.id);
        if !je(self) {
            return false;
        }
        let temporary_dir = self.folder.join("baleni").join(o.id.to_string());
        let result = loop {
            let sending_task = async {
                if o.files.is_empty() {
                    return if only_link(&o.text) { node.send_url(&o.receiver, &o.text).await } else { node.send_clipboard(&o.receiver, o.text.clone()).await.map(|_| ()) };
                }
                let mut path = PathBuf::from(&o.files[o.done]);
                if path.is_dir() {
                    let d = temporary_dir.clone();
                    path = tokio::task::spawn_blocking(move || outgoing::pack(&path, &d)).await??;
                }
                node.send_file(&o.receiver, &path).await.map(|_| ())
            };
            let cancelled = async {
                while je(self) {
                    tokio::time::sleep(Duration::from_millis(200)).await;
                }
            };
            let v = tokio::select! { v = sending_task => v, _ = cancelled => { let _ = std::fs::remove_dir_all(&temporary_dir); return true } };
            let _ = std::fs::remove_dir_all(&temporary_dir);
            if v.is_ok() && o.done + 1 < o.files.len() {
                o.done += 1;
                self.save_outgoing(&o);
                self.report("sending", Some(&serde_json::to_string(&o).unwrap_or_default())).await;
                continue;
            }
            break v;
        };
        let pred = o.status.clone();
        match result {
            Ok(()) => (o.done, o.status) = (o.files.len(), "sent".into()),
            Err(e) => match outgoing::parse(&e) {
                outgoing::End::Never(d) => {
                    eprintln!("Sending: {e:#}");
                    (o.status, o.reason) = ("error".into(), d.into());
                }
                outgoing::End::Later if ted().saturating_sub(o.when) > outgoing::APPLIES => (o.status, o.reason) = ("error".into(), "expired".into()),
                outgoing::End::Later => o.status = "waiting".into(),
            },
        }
        self.save_outgoing(&o);
        if o.status != pred {
            self.report("sending", Some(&serde_json::to_string(&o).unwrap_or_default())).await;
        }
        o.status != "waiting"
    }

    fn save_outgoing(&self, o: &outgoing::Outgoing) {
        {
            let mut s = self.status.lock().unwrap();
            if o.status == "sent" {
                s.data.outgoing.retain(|x| x.id != o.id);
            } else if let Some(x) = s.data.outgoing.iter_mut().find(|x| x.id == o.id) {
                *x = o.clone();
            }
        }
        self.save();
    }

    async fn enqueue(self: &Arc<Self>, receiver: &str, files: Vec<String>, text: String) -> Result<u64, &'static str> {
        if !self.status.lock().unwrap().data.is_on {
            return Err("is_off");
        }
        if (files.is_empty() && text.trim().is_empty()) || files.iter().any(|s| !Path::new(s).is_absolute()) {
            return Err("parametr");
        }
        if files.iter().any(|s| !Path::new(s).exists()) {
            return Err("disappeared");
        }
        if strangers::is_nearby(receiver) {
            return self.send_nearby(receiver, files, text).await;
        }
        let node = self.launch().await.map_err(|_| "start")?;
        let c = node.contacts().into_iter().find(|c| c.id == receiver).ok_or("unknown")?;
        let id = self.status.lock().unwrap().send(&c.id, &file::clean_name(&c.name), files, text, ted());
        self.save();
        let o = self.status.lock().unwrap().data.outgoing.iter().find(|o| o.id == id).map(|o| serde_json::to_string(o).unwrap_or_default());
        self.report("sending", o.as_deref()).await;
        self.queue.notify_one();
        Ok(id)
    }

    async fn receive_text(&self, kind: &str, od: &str, name: &str, text: String) {
        let kind = if kind == "text" && only_link(&text) { "link" } else { kind };
        let id = self.status.lock().unwrap().text(kind, od, &file::clean_name(name), text.trim().to_owned(), ted());
        self.save();
        self.notify(id).await;
    }

    async fn when_done(self: Arc<Self>, id: u64) {
        let how_many = |s: &Self| s.status.lock().unwrap().data.things.iter().find(|v| v.id == id).map(|v| v.files.len());
        let pred = how_many(&self);
        tokio::time::sleep(Duration::from_millis(1500)).await;
        if pred.is_some() && how_many(&self) == pred {
            self.notify(id).await;
        }
    }

    async fn notify(&self, id: u64) {
        let vec = self.status.lock().unwrap().data.things.iter().find(|v| v.id == id).map(|v| serde_json::to_string(v).unwrap_or_default());
        if let Some(t) = vec {
            self.report("arrived", Some(&t)).await;
        }
    }

    async fn description(&self) -> String {
        let node = self.node.lock().await.clone();
        let devices: Vec<_> = node.iter().flat_map(|n| n.contacts()).map(|c| {
            json!({"id": c.id, "name": file::clean_name(&c.name), "platform": c.platform, "household": c.user_id.is_some(), "mine": c.mine, "person": c.user_name.as_deref().map(file::clean_name)})
        }).collect();
        let household = node.as_ref().and_then(|n| n.household_info()).map(|r| json!({"label": file::clean_name(&r.household), "person": file::clean_name(&r.me.name)}));
        let (nearby, offer) = self.around().await;
        let s = self.status.lock().unwrap();
        json!({"everyone": self.everyone(), "nearby": nearby, "offer": offer, "is_on": s.data.is_on, "is_running": node.is_some(), "ports": ports(), "name": computer_name(), "devices": devices, "household": household, "things": s.data.things, "outgoing": s.data.outgoing, "problem": *self.problem.lock().unwrap()}).to_string()
    }

    async fn code(self: &Arc<Self>) -> Result<String> {
        let node = self.launch().await?;
        let text = node.pairing_ticket().await?;
        *self.code_until.lock().unwrap() = Some(Instant::now() + CODE_VALIDITY);
        self.report("changed", None).await;
        Ok(json!({"text": text, "connection": squares(&text)?, "app": squares(APP)?, "applies": CODE_VALIDITY.as_secs()}).to_string())
    }

    /// Code from a home server (zch1-) or another device (zc1-), returns what was joined
    async fn attach_code(self: &Arc<Self>, code: &str) -> Result<String, &'static str> {
        if !self.status.lock().unwrap().data.is_on {
            return Err("is_off");
        }
        // A copied code may be wrapped
        let code: String = code.split_whitespace().collect();
        let server = code.starts_with("zch1-");
        if !server && !code.starts_with("zc1-") {
            return Err("code");
        }
        let node = self.launch().await.map_err(|_| "start")?;
        let attempt = async {
            if server {
                node.join(&code, person_name()).await.map(|r| r.household)
            } else {
                node.pair(&code).await.map(|p| p.name)
            }
        };
        let v = tokio::time::timeout(Duration::from_secs(20), attempt).await.unwrap_or_else(|_| Err(anyhow!("device unreachable: timeout")));
        self.note_down(&node);
        v.map(|j| file::clean_name(&j)).map_err(|e| {
            eprintln!("Connect by code: {e:#}");
            reason_code(&e)
        })
    }

    async fn leave_now(&self) -> Result<Node> {
        let node = self.node.lock().await.clone().ok_or_else(|| anyhow!("not running"))?;
        if tokio::time::timeout(Duration::from_secs(5), node.leave_household_async()).await.is_err() {
            node.leave_household();
        }
        self.note_down(&node);
        Ok(node)
    }

    async fn serve(self: Arc<Self>, z: zbus::Message) {
        *self.last_time.lock().unwrap() = Instant::now();
        let h = z.header();
        let method_name = h.member().map(|m| m.to_string()).unwrap_or_default();
        let body = z.body();
        let (mut change, mut should_finish) = (false, false);
        if method_name == "send" || method_name == "sendText" {
            let r = match method_name.as_str() {
                "send" => body.deserialize::<(String, Vec<String>)>().map(|(k, s)| (k, s, String::new())),
                _ => body.deserialize::<(String, String)>().map(|(k, t)| (k, vec![], t)),
            };
            let v = match r {
                Ok((receiver, files, text)) => self.enqueue(&receiver, files, text).await,
                Err(_) => Err("parametr"),
            };
            let r = match v {
                Ok(id) => self.connection.reply(&h, &id).await,
                Err(k) => self.connection.reply_error(&h, format!("{ID}.Devices.Failure").as_str(), &k).await,
            };
            if let Err(e) = r {
                eprintln!("Response: {e}");
            }
            return;
        }
        let v: Result<Option<String>, &'static str> = match method_name.as_str() {
            "status" => {
                if self.everyone() {
                    if let Err(e) = self.start_nearby().await {
                        eprintln!("Startup: {e:#}");
                    }
                }
                if self.paired() && self.status.lock().unwrap().data.is_on {
                    if let Err(e) = self.launch().await {
                        eprintln!("Startup: {e:#}");
                    }
                }
                Ok(Some(self.description().await))
            }
            "turn_on" => match body.deserialize::<bool>() {
                Ok(yes) => {
                    self.status.lock().unwrap().data.is_on = yes;
                    self.save();
                    if !yes {
                        self.stop_nearby().await;
                        self.stop_playback().await;
                        should_finish = true;
                    } else if self.paired() {
                        if let Err(e) = self.launch().await {
                            eprintln!("Startup: {e:#}");
                        }
                    }
                    change = true;
                    Ok(None)
                }
                Err(_) => Err("parametr"),
            },
            "everyone" => match body.deserialize::<bool>() {
                Ok(yes) => {
                    change = true;
                    self.set_everyone(yes).await.map(|_| None)
                }
                Err(_) => Err("parametr"),
            },
            "answer" => match body.deserialize::<(String, bool)>() {
                Ok((id, yes)) => {
                    self.answer_nearby(&id, yes).await;
                    self.report("changed", None).await;
                    Ok(None)
                }
                Err(_) => Err("parametr"),
            },
            "code" => {
                let is_on = self.status.lock().unwrap().data.is_on;
                if !is_on {
                    Err("is_off")
                } else {
                    self.code().await.map(Some).map_err(|e| {
                        eprintln!("Kód: {e:#}");
                        "start"
                    })
                }
            }
            "remove" => match body.deserialize::<String>() {
                Ok(id) => match self.launch().await.and_then(|n| n.unpair(&id).map(|_| n)) {
                    Ok(n) => {
                        self.note_down(&n);
                        if sam(&n) {
                            self.stop_playback().await;
                            should_finish = !self.everyone();
                        }
                        change = true;
                        Ok(None)
                    }
                    Err(e) => {
                        eprintln!("Removal: {e:#}");
                        Err("removal")
                    }
                },
                Err(_) => Err("parametr"),
            },
            "attachCode" => match body.deserialize::<String>() {
                Ok(code) => {
                    change = true;
                    self.attach_code(&code).await.map(Some)
                }
                Err(_) => Err("parametr"),
            },
            "leave_now" => match self.leave_now().await {
                Ok(n) => {
                    if sam(&n) {
                        self.stop_playback().await;
                        should_finish = !self.everyone();
                    }
                    change = true;
                    Ok(None)
                }
                Err(_) => Err("removal"),
            },
            "is_handled" => match body.deserialize::<u64>() {
                Ok(id) => {
                    self.status.lock().unwrap().is_handled(id);
                    self.save();
                    change = true;
                    Ok(None)
                }
                Err(_) => Err("parametr"),
            },
            _ => Err("method_name"),
        };
        let r = match v {
            Ok(Some(t)) => self.connection.reply(&h, &t).await,
            Ok(None) => self.connection.reply(&h, &()).await,
            Err(k) => self.connection.reply_error(&h, format!("{ID}.Devices.Failure").as_str(), &k).await,
        };
        if let Err(e) = r {
            eprintln!("Response: {e}");
        }
        if change {
            self.report("changed", None).await;
        }
        if should_finish {
            self.end.notify_one();
        }
    }

    fn is_idle(&self) -> bool {
        let waiting = self.code_until.lock().unwrap().is_some_and(|k| k > Instant::now());
        !waiting && !self.everyone() && !(self.paired() && self.status.lock().unwrap().data.is_on) && self.last_time.lock().unwrap().elapsed() > idle_time()
    }
}

fn sam(node: &Node) -> bool {
    node.contacts().is_empty() && !node.is_joined()
}

fn reason_code(e: &anyhow::Error) -> &'static str {
    if let Some(r) = e.downcast_ref::<Refused>() {
        return if r.code == Code::BadCode { "is_not_valid" } else { "attachment" };
    }
    let t = e.to_string();
    if t.contains("corrupted") || t.contains("not a Zima") {
        "code"
    } else if t.contains("unreachable") {
        "unavailable"
    } else {
        "attachment"
    }
}

/// Full name from the account, the server creates a new person with it
fn person_name() -> Option<String> {
    use std::os::unix::fs::MetadataExt;
    let ja = std::fs::metadata("/proc/self").ok()?.uid().to_string();
    let accounts = std::fs::read_to_string("/etc/passwd").ok()?;
    let account: Vec<&str> = accounts.lines().map(|r| r.split(':').collect::<Vec<_>>()).find(|s| s.get(2) == Some(&ja.as_str()))?;
    let whole = account.get(4)?.split(',').next().unwrap_or_default().trim();
    Some(if whole.is_empty() { account[0] } else { whole }.to_owned())
}

fn only_link(text: &str) -> bool {
    let t = text.trim();
    (t.starts_with("https://") || t.starts_with("http://")) && !t.contains(char::is_whitespace) && t.len() < 4096
}

fn ports() -> Vec<u16> {
    let mine: Vec<String> = std::fs::read_dir("/proc/self/fd")
        .into_iter()
        .flatten()
        .filter_map(|f| Some(std::fs::read_link(f.ok()?.path()).ok()?.to_str()?.strip_prefix("socket:[")?.strip_suffix(']')?.to_owned()))
        .collect();
    // Every UDP socket and the listening TCP ones
    let mut v: Vec<u16> = [("udp", ""), ("udp6", ""), ("tcp", "0A"), ("tcp6", "0A")]
        .iter()
        .flat_map(|(t, state)| std::fs::read_to_string(format!("/proc/self/net/{t}")).unwrap_or_default().lines().skip(1).filter(|r| state.is_empty() || r.split_whitespace().nth(3) == Some(*state)).map(str::to_owned).collect::<Vec<_>>())
        .filter_map(|r| {
            let s: Vec<&str> = r.split_whitespace().collect();
            let port = u16::from_str_radix(s.get(1)?.rsplit(':').next()?, 16).ok()?;
            (mine.iter().any(|m| m == s.get(9).unwrap_or(&"")) && port != 5353).then_some(port)
        })
        .collect();
    v.sort();
    v.dedup();
    v
}

fn computer_name() -> String {
    let pretty = std::fs::read_to_string("/etc/machine-info").ok().and_then(|t| t.lines().find_map(|r| r.strip_prefix("PRETTY_HOSTNAME=").map(|j| j.trim_matches('"').to_owned())));
    pretty
        .filter(|j| !j.is_empty())
        .or_else(|| std::fs::read_to_string("/etc/hostname").ok().map(|j| j.trim().to_owned()).filter(|j| !j.is_empty()))
        .unwrap_or_else(|| "Linux".into())
}

/// QR code as a vector path of unit squares, adjacent ones merged to avoid seams
fn squares(text: &str) -> Result<serde_json::Value> {
    let code = qrcode::QrCode::with_error_correction_level(text, qrcode::EcLevel::L).map_err(|e| anyhow!("QR: {e}"))?;
    let (side, colors) = (code.width(), code.to_colors());
    let mut path = String::new();
    for y in 0..side {
        let mut x = 0;
        while x < side {
            let od = x;
            while x < side && colors[y * side + x] == qrcode::Color::Dark {
                x += 1;
            }
            if x > od {
                path += &format!("M{od} {y}h{0}v1h-{0}z", x - od);
            } else {
                x += 1;
            }
        }
    }
    Ok(json!({"side": side, "path": path}))
}

#[tokio::main(worker_threads = 2)]
async fn main() -> Result<()> {
    use std::os::unix::fs::DirBuilderExt;
    let data = std::env::var_os("XDG_DATA_HOME").map(PathBuf::from).unwrap_or_else(|| PathBuf::from(std::env::var_os("HOME").unwrap_or_default()).join(".local/share"));
    let folder = data.join(ID).join("devices");
    std::fs::DirBuilder::new().recursive(true).mode(0o700).create(&folder)?;
    // Two copies with one key would steal connections; wait for an exiting one
    let lockscreen = std::fs::File::create(folder.join("lockscreen"))?;
    let od = Instant::now();
    while rustix::fs::flock(&lockscreen, rustix::fs::FlockOperation::NonBlockingLockExclusive).is_err() {
        if od.elapsed() > Duration::from_secs(3) {
            eprintln!("Service is already running, exiting");
            return Ok(());
        }
        tokio::time::sleep(Duration::from_millis(50)).await;
    }
    let connection = zbus::Connection::session().await?;
    let mut status = Status::load(&folder.join("status.json"));
    status.abandon_nearby();
    let service = Arc::new(Service {
        status: Mutex::new(status),
        folder,
        node: Default::default(),
        connection: connection.clone(),
        last_time: Mutex::new(Instant::now()),
        code_until: Default::default(),
        problem: Mutex::new(""),
        end: Default::default(),
        queue: Default::default(),
        card: Default::default(),
        nearby: Default::default(),
        engine: Default::default(),
    });
    // Listen before taking the name so the first call is not lost
    let mut messaging = zbus::MessageStream::from(&connection);
    connection.request_name(format!("{ID}.Devices")).await?;

    // "Everyone" survives a restart of the service, not the end of the session
    if service.everyone() {
        let s = service.clone();
        tokio::spawn(async move {
            if let Err(e) = s.start_nearby().await {
                eprintln!("Startup: {e:#}");
            }
            s.report("changed", None).await;
        });
    }

    // systemd restarted us unasked: start and announce, the panel then opens new ports
    if service.paired() && service.status.lock().unwrap().data.is_on {
        let s = service.clone();
        tokio::spawn(async move {
            if let Err(e) = s.launch().await {
                eprintln!("Startup: {e:#}");
            }
            s.report("changed", None).await;
        });
    }

    let mut end = tokio::signal::unix::signal(tokio::signal::unix::SignalKind::terminate())?;
    let mut clock = tokio::time::interval(idle_time().min(Duration::from_secs(30)));
    let mut grace_deadline: Option<tokio::time::Instant> = None;
    let network_change = Arc::new(tokio::sync::Notify::new());
    tokio::spawn(network::watch(network_change.clone()));
    let mut again = false;
    loop {
        tokio::select! {
            // Release the name at once so new calls go to a new copy; earlier ones get answered
            _ = service.end.notified() => {
                connection.release_name(format!("{ID}.Devices")).await?;
                grace_deadline = Some(tokio::time::Instant::now() + Duration::from_millis(300));
            }
            _ = tokio::time::sleep_until(grace_deadline.unwrap_or_else(tokio::time::Instant::now)), if grace_deadline.is_some() => break,
            z = messaging.next() => match z {
                Some(Ok(z)) if z.message_type() == Type::MethodCall && z.header().path().is_some_and(|c| c.as_str() == PATH) => {
                    tokio::spawn(service.clone().serve(z));
                }
                Some(_) => {}
                None => break,
            },
            _ = clock.tick() => if service.is_idle() { break },
            _ = end.recv() => break,
            // The engine searches only the interface default at start, so systemd restarts it
            _ = network_change.notified() => {
                let fresh_one = network::defaults();
                let running = service.node.lock().await.is_some() || service.nearby.lock().await.is_some();
                if fresh_one.is_some() && fresh_one != *service.card.lock().unwrap() && running {
                    eprintln!("Network changed, restarting");
                    again = true;
                    break;
                }
            }
        }
    }
    service.close_nearby().await;
    service.stop_playback().await;
    if again {
        std::process::exit(network::AGAIN);
    }
    Ok(())
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn link_is_recognized() {
        assert!(only_link(" https://cs.wikipedia.org/wiki/Linux "));
        assert!(!only_link("podívej https://a.cz"));
        assert!(!only_link("javascript:alert(1)"));
        assert!(!only_link("file:///etc/passwd"));
    }

    #[test]
    fn reason_is_recognized() {
        assert_eq!(reason_code(&anyhow!("server code is corrupted")), "code");
        assert_eq!(reason_code(&anyhow!("device unreachable: timeout")), "unavailable");
        assert_eq!(reason_code(&Refused::new(Code::BadCode, "invalid or expired invite").into()), "is_not_valid");
        assert_eq!(reason_code(&anyhow!("cannot pair with itself")), "attachment");
    }

    #[test]
    fn qr_has_marker() {
        let k = squares("zc1-zkouska").unwrap();
        assert!(k["side"].as_u64().unwrap() >= 21);
        assert!(k["path"].as_str().unwrap().starts_with("M0 0h7v1h-7z"), "{k}");
    }
}
