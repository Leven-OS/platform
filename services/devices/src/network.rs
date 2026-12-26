// SPDX-FileCopyrightText: 2026 Leven OS contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//! Which network interface leads to the home network and when it changes
use futures_util::StreamExt;
use std::{sync::Arc, time::Duration};
use tokio::sync::Notify;
use zbus::{MatchRule, MessageStream};

/// Exit code asking systemd to restart (leven-devices.service)
pub const AGAIN: i32 = 75;

/// Physical interface with the default route, VPNs and virtual ones excluded
pub fn defaults() -> Option<String> {
    selection(&std::fs::read_to_string("/proc/net/route").ok()?, |k| std::path::Path::new("/sys/class/net").join(k).join("device").exists())
}

fn selection(paths: &str, real_scale: impl Fn(&str) -> bool) -> Option<String> {
    paths
        .lines()
        .skip(1)
        .filter_map(|r| {
            let s: Vec<_> = r.split_whitespace().collect();
            (s.len() > 7 && s[1] == "00000000" && s[7] == "00000000" && real_scale(s[0])).then(|| (s[6].parse::<u32>().unwrap_or(u32::MAX), s[0].to_owned()))
        })
        .min()
        .map(|(_, k)| k)
}

/// Fires after a connection change once the network settles
pub async fn watch(change: Arc<Notify>) {
    let Some(mut z) = messaging().await else { return };
    while z.next().await.is_some() {
        while let Ok(Some(_)) = tokio::time::timeout(Duration::from_secs(2), z.next()).await {}
        change.notify_one();
    }
}

async fn messaging() -> Option<MessageStream> {
    let bus = zbus::Connection::system().await.ok()?;
    let rule = MatchRule::builder()
        .msg_type(zbus::message::Type::Signal)
        .sender("org.freedesktop.NetworkManager").ok()?
        .path("/org/freedesktop/NetworkManager").ok()?
        .interface("org.freedesktop.DBus.Properties").ok()?
        .member("PropertiesChanged").ok()?
        .build();
    MessageStream::for_match_rule(rule, &bus, None).await.ok()
}

#[cfg(test)]
mod tests {
    use super::*;

    const HEAD: &str = "Iface\tDestination\tGateway\tFlags\tRefCnt\tUse\tMetric\tMask\tMTU\tWindow\tIRTT\n";

    #[test]
    fn picks_lowest_metric() {
        let c = format!("{HEAD}wlan0\t00000000\t0101A8C0\t0003\t0\t0\t600\t00000000\t0\t0\t0\neth0\t00000000\t0101A8C0\t0003\t0\t0\t100\t00000000\t0\t0\t0\neth0\t0001A8C0\t00000000\t0001\t0\t0\t100\t00FFFFFF\t0\t0\t0\n");
        assert_eq!(selection(&c, |_| true).as_deref(), Some("eth0"));
    }

    #[test]
    fn vpn_route_ignored() {
        let c = format!("{HEAD}tun0\t00000000\t00000000\t0001\t0\t0\t50\t00000000\t0\t0\t0\nwlan0\t0001A8C0\t00000000\t0001\t0\t0\t600\t00FFFFFF\t0\t0\t0\n");
        assert_eq!(selection(&c, |k| !k.starts_with("tun")), None);
        assert_eq!(selection("", |_| true), None);
    }
}
