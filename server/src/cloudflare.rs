//! Cloudflare Realtime TURN (`--relay-mode cloudflare`): mints TURN credentials through the
//! Cloudflare API and keeps one set cached for every member (PROTOCOL.md, "ICE servers and relay
//! modes"). The API token never leaves the server; clients get only the minted, short-lived
//! username and credential.

use std::sync::{Arc, RwLock};
use std::time::Duration;

use serde_json::{json, Value};

use crate::config::Args;

/// Most URLs kept from Cloudflare's list (the client accepts 16 ICE entries in all).
const MAX_URLS: usize = 8;
/// A refresh that fails is tried again after this long, doubling up to RETRY_MAX.
const RETRY_MIN: Duration = Duration::from_secs(15);
const RETRY_MAX: Duration = Duration::from_secs(300);
/// Timeout of one API call.
const HTTP_TIMEOUT: Duration = Duration::from_secs(10);

/// The cached Cloudflare ICE servers.
#[derive(Debug, Clone, PartialEq)]
pub struct CfIce {
    /// Filtered `iceServers` entries, WebRTC style.
    pub servers: Vec<Value>,
    /// Unix seconds when the credentials stop working.
    pub expires: u64,
}

pub type CfCache = Arc<RwLock<Option<CfIce>>>;

/// True for an ICE URL the game can use: `stun:` or `turn:` over UDP (libjuice speaks neither TCP
/// nor TLS TURN, so `turns:` and `?transport=tcp` are dropped).
pub fn usable_url(url: &str) -> bool {
    let (scheme, rest) = match url.split_once(':') {
        Some(p) => p,
        None => return false,
    };
    if scheme != "stun" && scheme != "turn" {
        return false;
    }
    match rest.split_once('?') {
        None => true,
        Some((_, query)) => !query.contains("transport=") || query.contains("transport=udp"),
    }
}

/// Keeps the usable URLs of a Cloudflare `iceServers` array (at most MAX_URLS in all), dropping
/// STUN URLs already in `known` (the --stun list). Entries left with no URL are dropped.
pub fn filter_ice_servers(ice_servers: &Value, known: &[String]) -> Vec<Value> {
    let mut out = Vec::new();
    let mut count = 0usize;
    let Some(list) = ice_servers.as_array() else { return out };
    for entry in list {
        let urls: Vec<&str> = match entry.get("urls") {
            Some(Value::String(s)) => vec![s.as_str()],
            Some(Value::Array(a)) => a.iter().filter_map(Value::as_str).collect(),
            _ => continue,
        };
        let mut keep = Vec::new();
        for u in urls {
            if count >= MAX_URLS || u.len() > 256 || !usable_url(u) {
                continue;
            }
            if u.starts_with("stun:") && known.iter().any(|k| k == u) {
                continue;
            }
            keep.push(Value::String(u.to_string()));
            count += 1;
        }
        if keep.is_empty() {
            continue;
        }
        let mut e = json!({ "urls": keep });
        for k in ["username", "credential"] {
            if let Some(Value::String(s)) = entry.get(k) {
                e[k] = Value::String(s.clone());
            }
        }
        out.push(e);
    }
    out
}

/// Calls the Cloudflare API once: POST .../credentials/generate-ice-servers {"ttl": ttl}.
pub async fn fetch(client: &reqwest::Client, args: &Args, now: u64) -> anyhow::Result<CfIce> {
    let key = args.cf_turn_key_id.as_deref().unwrap_or("");
    let token = args.cf_turn_token.as_deref().unwrap_or("");
    let url = format!("{}/v1/turn/keys/{}/credentials/generate-ice-servers", args.cf_api.trim_end_matches('/'), key);
    let resp = client
        .post(&url)
        .bearer_auth(token)
        .json(&json!({ "ttl": args.turn_ttl }))
        .send()
        .await
        .map_err(|e| anyhow::anyhow!("request failed: {}", e.without_url()))?;
    let status = resp.status();
    if !status.is_success() {
        anyhow::bail!("Cloudflare answered HTTP {}", status.as_u16());
    }
    let body: Value = resp.json().await.map_err(|e| anyhow::anyhow!("bad response body: {}", e.without_url()))?;
    let servers = filter_ice_servers(body.get("iceServers").unwrap_or(&Value::Null), &args.stun);
    if !servers.iter().any(|e| {
        e["urls"].as_array().is_some_and(|u| u.iter().any(|u| u.as_str().is_some_and(|u| u.starts_with("turn:"))))
    }) {
        anyhow::bail!("the response holds no usable TURN URL");
    }
    Ok(CfIce { servers, expires: now + args.turn_ttl })
}

/// Keeps `cache` filled: mints at once, then again when half the lifetime has passed; retries with
/// a backoff when a call fails (clients get only the --stun list while the cache is empty or
/// expired). Runs until the process exits.
pub async fn run_refresher(args: Args, cache: CfCache) {
    let client = match reqwest::Client::builder().timeout(HTTP_TIMEOUT).build() {
        Ok(c) => c,
        Err(e) => {
            tracing::error!("cloudflare: cannot build the HTTP client: {e}");
            return;
        }
    };
    let mut retry = RETRY_MIN;
    loop {
        let now = crate::session::unix_now();
        match fetch(&client, &args, now).await {
            Ok(ice) => {
                tracing::info!("cloudflare: minted TURN credentials, valid for {} s", args.turn_ttl);
                *cache.write().unwrap_or_else(|e| e.into_inner()) = Some(ice);
                retry = RETRY_MIN;
                tokio::time::sleep(Duration::from_secs((args.turn_ttl / 2).max(1))).await;
            }
            Err(e) => {
                tracing::warn!("cloudflare: minting TURN credentials failed: {e}; retrying in {} s", retry.as_secs());
                tokio::time::sleep(retry).await;
                retry = (retry * 2).min(RETRY_MAX);
            }
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn urls() {
        assert!(usable_url("stun:stun.cloudflare.com:3478"));
        assert!(usable_url("turn:turn.cloudflare.com:3478?transport=udp"));
        assert!(usable_url("turn:turn.cloudflare.com:53"));
        assert!(!usable_url("turn:turn.cloudflare.com:3478?transport=tcp"));
        assert!(!usable_url("turns:turn.cloudflare.com:5349?transport=tcp"));
        assert!(!usable_url("http://x"));
        assert!(!usable_url("nonsense"));
    }

    #[test]
    fn filter() {
        let body = json!([
            { "urls": ["stun:stun.cloudflare.com:3478", "stun:stun.cloudflare.com:53"] },
            { "urls": [
                "turn:turn.cloudflare.com:3478?transport=udp",
                "turn:turn.cloudflare.com:53?transport=udp",
                "turn:turn.cloudflare.com:3478?transport=tcp",
                "turns:turn.cloudflare.com:5349?transport=tcp"
              ],
              "username": "u1", "credential": "c1" },
            { "urls": "turns:turn.cloudflare.com:443?transport=tcp", "username": "u1", "credential": "c1" }
        ]);
        let known = vec!["stun:stun.cloudflare.com:3478".to_string()];
        assert_eq!(
            filter_ice_servers(&body, &known),
            vec![
                json!({ "urls": ["stun:stun.cloudflare.com:53"] }),
                json!({
                    "urls": ["turn:turn.cloudflare.com:3478?transport=udp", "turn:turn.cloudflare.com:53?transport=udp"],
                    "username": "u1", "credential": "c1"
                }),
            ]
        );
        assert!(filter_ice_servers(&json!(null), &known).is_empty());
    }
}
