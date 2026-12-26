// SPDX-FileCopyrightText: 2026 Leven OS contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//! Test phone: pair, text, link, file, listen, code, server, input
use zima_connect_net::{AdminOp, Node, NodeConfig};

#[tokio::main]
async fn main() -> anyhow::Result<()> {
    let a: Vec<String> = std::env::args().skip(1).collect();
    let node = Node::start(NodeConfig {
        data_dir: format!("{}/data", a[0]).into(),
        download_dir: format!("{}/received", a[0]).into(),
        device_name: std::env::var("PHONE_LABEL").unwrap_or("Telefon Jana".into()),
        platform: "android".into(),
        internet: false,
        hub: (a[1] == "server").then(|| "Novákovi".into()),
    })
    .await?;
    if a[1] == "pair" {
        println!("paired with {}", node.pair(&a[2]).await?.name);
    }
    if a[1] == "input" {
        println!("in family {}", node.join(&a[2], Some("Jana".into())).await?.household);
        tokio::time::sleep(std::time::Duration::from_secs(1)).await;
    }
    if a[1] == "code" || a[1] == "server" {
        if a[1] == "code" {
            println!("{}", node.pairing_ticket().await?);
        } else {
            for _ in 0..3 {
                println!("{}", node.hub_admin(AdminOp::CreateInvite { user_id: None, new_user_name: None }).await?.unwrap_or_default());
            }
        }
        tokio::time::sleep(std::time::Duration::from_secs(a[2].parse()?)).await;
        return Ok(());
    }
    if a[1] == "listen" {
        for c in node.contacts() {
            let _ = node.send_battery(&c.id, 80, false).await;
        }
        tokio::time::sleep(std::time::Duration::from_secs(a[2].parse()?)).await;
    }
    for c in node.contacts() {
        match a[1].as_str() {
            "text" => println!("{:?}", node.send_clipboard(&c.id, a[2].clone()).await?),
            "link" => node.send_url(&c.id, &a[2]).await?,
            "zvon" => node.ring(&c.id).await?,
            "file" => {
                for s in &a[2..] {
                    println!("{:?}", node.send_file(&c.id, s.as_ref()).await?);
                }
            }
            _ => {}
        }
    }
    node.shutdown().await;
    Ok(())
}
