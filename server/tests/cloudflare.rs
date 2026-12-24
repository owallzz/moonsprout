//! `--relay-mode cloudflare` against a local stub of the Cloudflare Realtime TURN API.

mod common;

use std::sync::{Arc, Mutex};
use std::time::{Duration, Instant};

use axum::extract::{Path, State};
use axum::http::{HeaderMap, StatusCode};
use axum::routing::post;
use axum::{Json, Router};
use common::*;
use serde_json::{json, Value};

#[derive(Clone, Default)]
struct Stub {
    calls: Arc<Mutex<Vec<(String, String, Value)>>>, // key id, Authorization, body
}

async fn generate(
    State(s): State<Stub>,
    Path(key): Path<String>,
    headers: HeaderMap,
    Json(body): Json<Value>,
) -> (StatusCode, Json<Value>) {
    let auth = headers.get("authorization").and_then(|v| v.to_str().ok()).unwrap_or("").to_string();
    s.calls.lock().unwrap().push((key, auth, body));
    (
        StatusCode::CREATED,
        Json(json!({ "iceServers": [
            { "urls": ["stun:stun.cloudflare.com:3478", "stun:stun.cloudflare.com:53"] },
            { "urls": [
                "turn:turn.cloudflare.com:3478?transport=udp",
                "turn:turn.cloudflare.com:53?transport=udp",
                "turn:turn.cloudflare.com:3478?transport=tcp",
                "turns:turn.cloudflare.com:5349?transport=tcp"
              ],
              "username": "minted-user",
              "credential": "minted-cred" }
        ]})),
    )
}

async fn start_stub() -> (u16, Stub) {
    let stub = Stub::default();
    let app = Router::new()
        .route("/v1/turn/keys/{key}/credentials/generate-ice-servers", post(generate))
        .with_state(stub.clone());
    let listener = tokio::net::TcpListener::bind("127.0.0.1:0").await.unwrap();
    let port = listener.local_addr().unwrap().port();
    tokio::spawn(async move { axum::serve(listener, app).await.unwrap() });
    (port, stub)
}

#[tokio::test(flavor = "multi_thread")]
async fn cloudflare_mints_and_hands_out_turn() {
    let (port, stub) = start_stub().await;
    let api = format!("http://127.0.0.1:{port}");
    let srv = Server::start(&[
        "--relay-mode",
        "cloudflare",
        "--cf-turn-key-id",
        "key-1",
        "--cf-turn-token",
        "sekrit-token",
        "--cf-api",
        &api,
        "--turn-ttl",
        "3600",
        "--stun",
        "stun:stun.cloudflare.com:3478",
    ]);
    assert!(srv.ready_line.ends_with("relay=- ports=- mode=cloudflare"), "{}", srv.ready_line);
    srv.wait_log("cloudflare: minted TURN credentials", T);
    {
        let calls = stub.calls.lock().unwrap();
        assert_eq!(calls.len(), 1);
        assert_eq!(calls[0].0, "key-1");
        assert_eq!(calls[0].1, "Bearer sekrit-token");
        assert_eq!(calls[0].2, json!({ "ttl": 3600 }));
    }
    let expect = json!([
        { "urls": ["stun:stun.cloudflare.com:3478"] },
        { "urls": ["stun:stun.cloudflare.com:53"] },
        { "urls": ["turn:turn.cloudflare.com:3478?transport=udp", "turn:turn.cloudflare.com:53?transport=udp"],
          "username": "minted-user", "credential": "minted-cred" }
    ]);
    let (_h, c) = create(&srv.url(), "H").await;
    assert_eq!(c["ice"], expect);
    assert_eq!(c["relay"], json!(null));
    let (_m, j) = join(&srv.url(), c["code"].as_str().unwrap(), "M", false).await;
    assert_eq!(j["ice"], expect);
    assert!(!j.to_string().contains("sekrit"), "the API token never reaches a client");
    // One cached credential set serves every member.
    assert_eq!(stub.calls.lock().unwrap().len(), 1);
}

#[tokio::test(flavor = "multi_thread")]
async fn cloudflare_down_gives_stun_only() {
    // Nothing listens on this port: minting fails, the lobby still works with STUN only.
    let dead = std::net::TcpListener::bind("127.0.0.1:0").unwrap();
    let port = dead.local_addr().unwrap().port();
    drop(dead);
    let api = format!("http://127.0.0.1:{port}");
    let srv = Server::start(&[
        "--relay-mode",
        "cloudflare",
        "--cf-turn-key-id",
        "k",
        "--cf-turn-token",
        "t",
        "--cf-api",
        &api,
        "--stun",
        "stun:127.0.0.1:3478",
    ]);
    let end = Instant::now() + T;
    while !srv.log_lines().iter().any(|l| l.contains("minting TURN credentials failed")) {
        assert!(Instant::now() < end, "{:?}", srv.log_lines());
        tokio::time::sleep(Duration::from_millis(20)).await;
    }
    let (_h, c) = create(&srv.url(), "H").await;
    assert_eq!(c["ice"], json!([{ "urls": ["stun:127.0.0.1:3478"] }]));
}

#[test]
fn cloudflare_without_key_exits_2() {
    let (code, err) = run_to_exit(&["--relay-mode", "cloudflare"]);
    assert_eq!(code, 2);
    assert!(err.contains("--relay-mode cloudflare needs"), "{err}");
}
