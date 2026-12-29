// SPDX-FileCopyrightText: 2026 Leven OS contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//! The "Everyone" mode: LocalSend devices nearby, turned on and off by the person
use crate::status::FileEntry;
use crate::{computer_name, file, outgoing, ted, Service, ID};
use serde_json::{json, Value};
use std::path::PathBuf;
use std::sync::Arc;
use std::time::Duration;
use tokio::sync::{broadcast, mpsc};
use zima_connect_net::localsend::{Config, LocalSend, LsEvent, Peer, Pending, SendError, SendFailure, PORT};
use zima_connect_net::{next_event, Next};

const PREFIX: &str = "ls:";
/// The person switches it off, so no time limit that matters
const SHOWN: Duration = Duration::from_secs(365 * 24 * 3600);

pub fn is_nearby(receiver: &str) -> bool {
    receiver.starts_with(PREFIX)
}

/// In the runtime folder, so it is gone after logout
fn flag() -> Option<PathBuf> {
    Some(PathBuf::from(std::env::var_os("XDG_RUNTIME_DIR")?).join(format!("{ID}.everyone")))
}

impl Service {
    pub fn everyone(&self) -> bool {
        flag().is_some_and(|f| f.exists())
    }

    pub async fn set_everyone(self: &Arc<Self>, yes: bool) -> Result<(), &'static str> {
        if !yes {
            self.stop_nearby().await;
            return Ok(());
        }
        if !self.status.lock().unwrap().data.is_on {
            self.status.lock().unwrap().data.is_on = true;
            self.save();
        }
        self.start_nearby().await.map_err(|e| {
            eprintln!("Startup: {e:#}");
            "start"
        })?;
        if let Some(f) = flag() {
            std::fs::write(f, "").map_err(|_| "start")?;
        }
        Ok(())
    }

    pub async fn start_nearby(self: &Arc<Self>) -> anyhow::Result<()> {
        let mut running = self.nearby.lock().await;
        if running.is_some() {
            return Ok(());
        }
        *self.card.lock().unwrap() = crate::network::defaults();
        // One engine for the life of the service; while hidden it listens on nothing
        let engine = self.engine.get_or_try_init(|| self.new_engine()).await?;
        engine.set_alias(&computer_name());
        engine.show_for(SHOWN);
        *running = Some(engine.clone());
        Ok(())
    }

    async fn new_engine(self: &Arc<Self>) -> anyhow::Result<LocalSend> {
        let engine = LocalSend::start(Config { data_dir: self.folder.clone(), receive_dir: file::downloads(), alias: computer_name(), model: "Leven OS".into(), device_type: "desktop".into(), port: PORT, discovery: true }).await?;
        engine.set_messages(true);
        tokio::spawn(self.clone().listen_nearby(engine.clone(), engine.subscribe()));
        Ok(engine)
    }

    /// Closes the port, keeps the choice (restart, shutdown)
    pub async fn close_nearby(&self) {
        if let Some(n) = self.nearby.lock().await.take() {
            n.stop().await;
        }
    }

    pub async fn stop_nearby(&self) {
        if let Some(f) = flag() {
            let _ = std::fs::remove_file(f);
        }
        self.close_nearby().await;
    }

    pub async fn answer_nearby(&self, id: &str, yes: bool) {
        if let Some(n) = self.nearby.lock().await.as_ref() {
            let _ = n.decide(id, yes);
        }
    }

    /// Devices around and the question waiting for an answer
    pub async fn around(&self) -> (Vec<Value>, Option<Value>) {
        let running = self.nearby.lock().await;
        let Some(n) = running.as_ref() else { return (vec![], None) };
        let devices = n.peers().iter().map(device).collect();
        (devices, n.pending().map(|p| offer(&p)))
    }

    async fn listen_nearby(self: Arc<Self>, engine: LocalSend, mut events: broadcast::Receiver<LsEvent>) {
        while let Some(next) = next_event(&mut events).await {
            match next {
                Next::Event(LsEvent::Incoming { session, from, .. }) => {
                    // Nobody is there to say yes
                    if self.locked().await {
                        let _ = engine.decide(&session, false);
                        self.missed(&from).await;
                    } else if let Some(p) = engine.pending() {
                        self.report("offer", Some(&offer(&p).to_string())).await;
                    }
                }
                Next::Event(LsEvent::Missed { from, .. }) => self.missed(&from).await,
                Next::Event(LsEvent::Received { from, path, size, .. }) => {
                    let path = file::modify(&PathBuf::from(path), &from);
                    let entry = FileEntry { program: file::is_program(&path), path: path.to_string_lossy().into_owned(), extent: size };
                    let id = self.status.lock().unwrap().file(&format!("{PREFIX}{from}"), &from, entry, ted());
                    self.save();
                    tokio::spawn(self.clone().when_done(id));
                }
                Next::Event(LsEvent::Message { from, text }) => self.receive_text("text", &format!("{PREFIX}{from}"), &from, text).await,
                Next::Event(LsEvent::NoSpace { from }) => {
                    let id = self.status.lock().unwrap().text("nospace", PREFIX, &from, String::new(), ted());
                    self.save();
                    self.notify(id).await;
                }
                Next::Event(LsEvent::Done { .. } | LsEvent::Peers) | Next::Missed(_) => {}
            }
            self.report("changed", None).await;
        }
    }

    async fn missed(&self, name: &str) {
        let id = self.status.lock().unwrap().text("missed", PREFIX, name, String::new(), ted());
        self.save();
        self.notify(id).await;
    }

    async fn locked(&self) -> bool {
        let answer = self.connection.call_method(Some("org.freedesktop.ScreenSaver"), "/ScreenSaver", Some("org.freedesktop.ScreenSaver"), "GetActive", &());
        matches!(tokio::time::timeout(Duration::from_secs(1), answer).await, Ok(Ok(m)) if m.body().deserialize::<bool>().unwrap_or(false))
    }

    pub async fn send_nearby(self: &Arc<Self>, receiver: &str, files: Vec<String>, text: String) -> Result<u64, &'static str> {
        let (engine, peer) = {
            let running = self.nearby.lock().await;
            let n = running.as_ref().ok_or("unknown")?;
            let peer = n.peers().into_iter().find(|p| format!("{PREFIX}{}", p.fingerprint) == receiver).ok_or("unknown")?;
            (n.clone(), peer)
        };
        let id = self.status.lock().unwrap().send(receiver, &peer.alias, files, text, ted());
        self.update_outgoing(id, |o| o.status = "asking".into()).await;
        tokio::spawn(self.clone().deliver(engine, peer, id));
        Ok(id)
    }

    async fn deliver(self: Arc<Self>, engine: LocalSend, peer: Peer, id: u64) {
        let find = |s: &Service| s.status.lock().unwrap().data.outgoing.iter().find(|o| o.id == id).cloned();
        let Some(o) = find(&self) else { return };
        let packed = self.folder.join("baleni").join(id.to_string());
        let (progress, mut sent) = mpsc::unbounded_channel();
        let work = async {
            if o.files.is_empty() {
                return engine.send_text(&peer, &o.text).await.map_err(reason);
            }
            let mut paths = Vec::new();
            for f in &o.files {
                let path = PathBuf::from(f);
                paths.push(if path.is_dir() {
                    let into = packed.join(paths.len().to_string());
                    tokio::task::spawn_blocking(move || outgoing::pack(&path, &into)).await.map_err(|_| "rejected")?.map_err(|_| "read_aloud")?
                } else {
                    path
                });
            }
            engine.send_with_progress(&peer, &paths, |done| _ = progress.send(done)).await.map_err(reason)
        };
        tokio::pin!(work);
        // Cancelling removes the entry; dropping the work tells the other side
        let result = loop {
            tokio::select! {
                result = &mut work => break Some(result),
                Some(done) = sent.recv() => self.update_outgoing(id, |o| (o.status, o.done) = ("is_sending".into(), done)).await,
                _ = tokio::time::sleep(Duration::from_millis(200)) => if find(&self).is_none() { break None },
            }
        };
        let _ = std::fs::remove_dir_all(&packed);
        let Some(result) = result else { return };
        let reason = result.err();
        self.update_outgoing(id, |o| match reason {
            Some(r) => (o.status, o.reason) = ("error".into(), r.into()),
            None => (o.status, o.done) = ("sent".into(), o.files.len()),
        })
        .await;
    }

    async fn update_outgoing(&self, id: u64, change: impl FnOnce(&mut outgoing::Outgoing)) {
        let Some(mut o) = self.status.lock().unwrap().data.outgoing.iter().find(|o| o.id == id).cloned() else { return };
        change(&mut o);
        self.save_outgoing(&o);
        self.report("sending", serde_json::to_string(&o).ok().as_deref()).await;
    }
}

fn device(p: &Peer) -> Value {
    let platform = if p.device_type == "mobile" { "android" } else { "linux" };
    json!({"id": format!("{PREFIX}{}", p.fingerprint), "name": p.alias, "platform": platform, "nearby": true})
}

/// What the question window shows
fn offer(p: &Pending) -> Value {
    let size = p.files.iter().fold(0u64, |sum, f| sum.saturating_add(f.size));
    json!({"id": p.session, "name": p.from, "files": p.files, "size": size, "is_text": p.message})
}

fn reason(e: anyhow::Error) -> &'static str {
    match e.downcast_ref::<SendError>().map(|e| e.reason) {
        Some(SendFailure::Declined) => "declined",
        Some(SendFailure::Busy) => "busy",
        Some(SendFailure::Unreachable) => "unavailable",
        Some(SendFailure::NeedsPin) => "pin",
        Some(SendFailure::FileGone) => "disappeared",
        Some(SendFailure::FileUnreadable) => "read_aloud",
        Some(SendFailure::Stopped) | None => "rejected",
    }
}
