// SPDX-FileCopyrightText: 2026 Leven OS contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//! Online accounts over D-Bus; bus activated, leaves when idle (drives stay with GVfs)
mod accounts;
mod provider;
mod system;
mod zimaos;

use accounts::Accounts;
use anyhow::Result;
use futures_util::StreamExt;
use provider::Problem;
use serde_json::{json, Value};
use std::path::PathBuf;
use std::sync::atomic::{AtomicUsize, Ordering};
use std::sync::Arc;
use std::time::{Duration, Instant};
use system::{Gvfs, SessionWallet, ZeroTier};
use zbus::message::Type;

const ID: &str = env!("PROJECT_ID");
const PATH: &str = "/Accounts";
const IDLE: Duration = Duration::from_secs(60);

type Service = Accounts<Gvfs, SessionWallet, ZeroTier>;

fn answer<T: serde::Serialize>(result: Result<T, Problem>) -> Value {
    match result {
        Ok(v) => json!({ "ok": v }),
        Err(e) => json!({ "error": e.code() }),
    }
}

/// Every method returns one JSON text
async fn serve(service: &Service, message: &zbus::Message) -> Option<(Value, bool)> {
    let body = message.body();
    let method = message.header().member()?.to_string();
    let bad = || Some((json!({ "error": Problem::BadInput.code() }), false));
    Some(match method.as_str() {
        "Providers" => (json!({ "ok": service.providers.iter().map(|p| p.describe()).collect::<Vec<_>>() }), false),
        "List" => (json!({ "ok": service.list() }), false),
        "Search" => {
            let Ok(kind) = body.deserialize::<&str>() else { return bad() };
            let found = match service.provider(kind) {
                Ok(p) => tokio::task::spawn_blocking(move || p.search()).await.map_err(|_| Problem::Unknown),
                Err(e) => Err(e),
            };
            (answer(found), false)
        }
        "Add" => {
            let Ok((kind, address, user, password)) = body.deserialize::<(&str, &str, &str, &str)>() else { return bad() };
            (answer(service.add(kind, address, user, password).await), true)
        }
        "Connect" => {
            let Ok(id) = body.deserialize::<&str>() else { return bad() };
            (answer(service.connect(id).await), true)
        }
        // At sign-in to the computer
        "ConnectAll" => {
            for account in service.list() {
                if let Err(e) = service.connect(&account.id).await {
                    eprintln!("{}: {}", account.id, e.code());
                }
            }
            (json!({ "ok": service.list() }), true)
        }
        "SetDrive" => {
            let Ok((id, name, on)) = body.deserialize::<(&str, &str, bool)>() else { return bad() };
            (answer(service.set_drive(id, name, on).await), true)
        }
        "Remove" => {
            let Ok(id) = body.deserialize::<&str>() else { return bad() };
            (answer(service.remove(id).await), true)
        }
        _ => return None,
    })
}

#[tokio::main]
async fn main() -> Result<()> {
    let config = std::env::var_os("XDG_CONFIG_HOME").map(PathBuf::from).unwrap_or_else(|| PathBuf::from(std::env::var_os("HOME").unwrap_or_default()).join(".config"));
    let service: Arc<Service> = Arc::new(Accounts::new(
        vec![Arc::new(zimaos::ZimaOs::from_environment())],
        Gvfs,
        SessionWallet { application: ID.into() },
        ZeroTier::from_environment(env!("ZEROTIER_HELPER")),
        config.join(ID).join("accounts.json"),
    ));
    let connection = zbus::Connection::session().await?;
    // Listen before taking the name so the first call is not lost
    let mut messages = zbus::MessageStream::from(&connection);
    connection.request_name(format!("{ID}.Accounts")).await?;

    let busy = Arc::new(AtomicUsize::new(0));
    // One change at a time, so two calls never write over each other
    let changes = Arc::new(tokio::sync::Mutex::new(()));
    let mut last = Instant::now();
    let mut clock = tokio::time::interval(Duration::from_secs(10));
    loop {
        tokio::select! {
            m = messages.next() => {
                let Some(Ok(m)) = m else { break };
                if m.message_type() != Type::MethodCall || m.header().path().is_none_or(|p| p.as_str() != PATH) {
                    continue;
                }
                last = Instant::now();
                let (service, connection, busy, changes) = (service.clone(), connection.clone(), busy.clone(), changes.clone());
                busy.fetch_add(1, Ordering::SeqCst);
                tokio::spawn(async move {
                    let reading = m.header().member().is_some_and(|n| ["Providers", "List", "Search"].contains(&n.as_str()));
                    let _turn = if reading { None } else { Some(changes.lock().await) };
                    let result = serve(&service, &m).await;
                    let sent = match &result {
                        Some((v, _)) => connection.reply(&m.header(), &v.to_string()).await,
                        None => connection.reply_error(&m.header(), "org.freedesktop.DBus.Error.UnknownMethod", &"unknown method").await,
                    };
                    if let Err(e) = sent {
                        eprintln!("Reply: {e}");
                    }
                    if result.is_some_and(|(_, changed)| changed) {
                        let _ = connection.emit_signal(None::<&str>, PATH, format!("{ID}.Accounts"), "changed", &()).await;
                    }
                    busy.fetch_sub(1, Ordering::SeqCst);
                });
            }
            _ = clock.tick() => {
                if busy.load(Ordering::SeqCst) > 0 {
                    last = Instant::now();
                } else if last.elapsed() > IDLE {
                    break;
                }
            }
        }
    }
    Ok(())
}
