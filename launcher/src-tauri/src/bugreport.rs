//! "Report a bug": gathers the launcher's and the game's settings and logs, strips secrets, and
//! uploads them to the bug report server (xioabugs.rubyred.dev, POST /api/reports, JSON with text
//! logs). The window shows the file list first, so nothing leaves without being seen.

use crate::config;
use crate::game::Paths;
use serde::Serialize;
use serde_json::{json, Value};
use std::fs;
use std::io::{Read, Seek, SeekFrom};
use std::path::{Path, PathBuf};
use std::time::Duration;
use tauri::{AppHandle, Emitter, Manager};

const URL: &str = "https://xioabugs.rubyred.dev/api/reports";
/// Each log keeps its last megabyte: the end is where the trouble is.
const MAX_FILE: u64 = 1024 * 1024;
/// The server takes 32 MB a report and 40 files.
const MAX_BODY: usize = 28 * 1024 * 1024;
const MAX_FILES: usize = 30;
const REMOVED: &str = "[removed]";
/// Keys and words whose values never leave this computer.
const SECRET: [&str; 12] = [
    "password", "passwd", "token", "secret", "cookie", "session", "credential", "otp", "apikey", "api_key", "private", "bearer",
];
/// Keys of launcher.json that name the person.
const PRIVATE_KEYS: [&str; 3] = ["login", "user", "email"];
/// host64 flags whose next word is private.
const SECRET_FLAGS: [&str; 6] = ["--otp", "--user", "--password", "--pass", "--token", "--session"];

/// One file in the report.
pub struct Item {
    pub name: String,
    pub text: String,
}

#[derive(Serialize)]
pub struct FileInfo {
    pub name: String,
    pub size: usize,
}

fn lower_has_secret(s: &str) -> bool {
    let l = s.to_ascii_lowercase();
    SECRET.iter().any(|w| l.contains(w))
}

fn home() -> String {
    std::env::var("HOME").or_else(|_| std::env::var("USERPROFILE")).unwrap_or_default()
}

/// A path or line with the user's home folder written as `~`.
fn unhome(s: &str, home: &str) -> String {
    if home.len() < 3 {
        return s.to_string();
    }
    s.replace(home, "~").replace(&home.replace('\\', "/"), "~")
}

/// One log line without anything private: host64's flag values, and the value of a
/// `password=...` or `"token": "..."` style pair.
fn scrub_line(line: &str, home: &str) -> String {
    let line = unhome(line, home);
    let mut words: Vec<String> = line.split(' ').map(str::to_string).collect();
    for i in 0..words.len().saturating_sub(1) {
        if SECRET_FLAGS.contains(&words[i].as_str()) {
            words[i + 1] = REMOVED.into();
        }
    }
    let line = words.join(" ");
    match line.find(['=', ':']) {
        Some(at) if lower_has_secret(&line[..at]) => format!("{}{}", &line[..=at], REMOVED),
        _ => line,
    }
}

fn scrub_text(text: &str, home: &str) -> String {
    text.lines().map(|l| scrub_line(l, home)).collect::<Vec<_>>().join("\n") + "\n"
}

/// launcher.json's values with the secret ones replaced. Booleans stay: `password_saved: true`
/// says a password exists, not what it is.
fn scrub_json(v: &mut Value, home: &str) {
    match v {
        Value::Object(m) => {
            for (k, x) in m.iter_mut() {
                let key = k.to_ascii_lowercase();
                if (lower_has_secret(&key) || PRIVATE_KEYS.contains(&key.as_str())) && !x.is_boolean() {
                    *x = Value::String(REMOVED.into());
                } else {
                    scrub_json(x, home);
                }
            }
        }
        Value::Array(a) => a.iter_mut().for_each(|x| scrub_json(x, home)),
        Value::String(s) => *s = unhome(s, home),
        _ => {}
    }
}

/// The last `MAX_FILE` bytes of a file as text, from a whole line on.
fn read_tail(path: &Path) -> Option<String> {
    let mut f = fs::File::open(path).ok()?;
    let len = f.metadata().ok()?.len();
    let cut = len > MAX_FILE;
    f.seek(SeekFrom::Start(len.saturating_sub(MAX_FILE))).ok()?;
    let mut bytes = Vec::new();
    f.read_to_end(&mut bytes).ok()?;
    let mut text = String::from_utf8_lossy(&bytes).into_owned();
    if cut {
        text = text.split_once('\n').map(|(_, rest)| rest.to_string()).unwrap_or_default();
    }
    Some(text)
}

/// A file name the server accepts.
fn safe_name(s: &str) -> String {
    let n: String = s.chars().map(|c| if c.is_ascii_alphanumeric() || "._-".contains(c) { c } else { '_' }).collect();
    n.trim_start_matches('.').chars().take(100).collect()
}

fn platform() -> String {
    format!("{}-{}", std::env::consts::OS, std::env::consts::ARCH)
}

fn info(app: &AppHandle, paths: &Paths, cfg: &config::LauncherConfig) -> String {
    let mut s = format!("launcher {}\nplatform {}\n", app.package_info().version, platform());
    let host_version = crate::installer::host_version(&paths.host).unwrap_or_else(|| "unknown".into());
    s += &format!("runtime {host_version}\n");
    for (i, a) in cfg.accounts.iter().enumerate() {
        let build = crate::gamever::host64_version(Path::new(&a.game_path)).ok().flatten().unwrap_or_else(|| "unknown".into());
        s += &format!("account {}: kind {}, profile {:?}, client {build}\n", i + 1, a.kind, a.profile);
    }
    s
}

/// Everything a report holds, secrets removed.
pub fn collect(app: &AppHandle, cfg: &config::LauncherConfig, paths: &Paths) -> Vec<Item> {
    let home = home();
    let mut items = vec![Item { name: "info.txt".into(), text: info(app, paths, cfg) }];
    let mut v = serde_json::to_value(cfg).unwrap_or(Value::Null);
    scrub_json(&mut v, &home);
    items.push(Item { name: "launcher.json".into(), text: serde_json::to_string_pretty(&v).unwrap_or_default() });

    let mut files: Vec<(String, PathBuf)> = vec![];
    if let Ok(d) = app.path().app_data_dir() {
        files.push(("launcher.log".into(), d.join("launcher.log")));
    }
    files.push(("host64.log".into(), paths.log_dir.join("host64.log")));
    // the iPhone game writes its log to Documents (ios_main.c), where the Files app shows it
    #[cfg(target_os = "ios")]
    if let Ok(docs) = app.path().document_dir() {
        files.push(("host64.log".into(), docs.join("host64.log")));
        files.push(("host64.prev.log".into(), docs.join("host64.prev.log")));
    }
    for f in ["settings.reg", "saved.reg", "modern.cfg", "addons.cfg"] {
        files.push((f.into(), paths.config_dir.join(f)));
    }
    // other logs the game wrote, next to those
    for dir in [&paths.log_dir, &paths.config_dir] {
        let Ok(rd) = fs::read_dir(dir) else { continue };
        for e in rd.flatten() {
            let name = e.file_name().to_string_lossy().into_owned();
            if name.ends_with(".log") && e.path().is_file() {
                files.push((name, e.path()));
            }
        }
    }
    for (name, path) in files {
        let name = safe_name(&name);
        if items.len() >= MAX_FILES || name.is_empty() || items.iter().any(|i| i.name == name) {
            continue;
        }
        if let Some(text) = read_tail(&path) {
            items.push(Item { name, text: scrub_text(&text, &home) });
        }
    }
    items
}

fn gather(app: &AppHandle) -> Result<(config::LauncherConfig, Paths), String> {
    let dir = app.path().app_config_dir().map_err(|e| e.to_string())?;
    let cfg = config::load(&dir);
    let paths = crate::paths(app, &cfg)?;
    Ok((cfg, paths))
}

/// The files a report would hold, for the window to show.
pub fn preview(app: &AppHandle) -> Result<Vec<FileInfo>, String> {
    let (cfg, paths) = gather(app)?;
    Ok(collect(app, &cfg, &paths).into_iter().map(|i| FileInfo { size: i.text.len(), name: i.name }).collect())
}

/// The title: the first line of what happened.
fn title_of(what: &str) -> String {
    let first = what.trim().lines().next().unwrap_or("").trim();
    let t: String = first.chars().take(80).collect();
    if t.is_empty() { "Bug report".into() } else { t }
}

fn body(app: &AppHandle, what: &str, contact: &str, items: &[Item]) -> Vec<u8> {
    let mut description = what.trim().to_string();
    if !contact.trim().is_empty() {
        description += &format!("\n\nContact: {}", contact.trim());
    }
    let logs: Vec<Value> = items.iter().map(|i| json!({ "name": i.name, "content": i.text })).collect();
    let v = json!({
        "title": title_of(what),
        "description": description,
        "platform": platform(),
        "version": app.package_info().version.to_string(),
        "logs": logs,
    });
    serde_json::to_vec(&v).unwrap_or_default()
}

fn post(bytes: &[u8]) -> Result<String, String> {
    let url = std::env::var("XI_BUG_URL").unwrap_or_else(|_| URL.into());
    let agent: ureq::Agent = ureq::Agent::config_builder()
        .timeout_connect(Some(Duration::from_secs(20)))
        .timeout_global(Some(Duration::from_secs(180)))
        .http_status_as_error(false)
        .build()
        .into();
    let mut res = agent
        .post(&url)
        .header("User-Agent", concat!("xi-launcher/", env!("CARGO_PKG_VERSION")))
        .content_type("application/json")
        .send(bytes)
        .map_err(|e| format!("Could not reach the bug report server: {e}"))?;
    let status = res.status().as_u16();
    let v: Value = res.body_mut().read_to_string().ok().and_then(|t| serde_json::from_str(&t).ok()).unwrap_or(Value::Null);
    match (status, v["id"].as_str(), v["error"].as_str()) {
        (200..=299, Some(id), _) => Ok(id.to_string()),
        (_, _, Some(e)) => Err(e.to_string()),
        _ => Err(format!("The server answered {status}.")),
    }
}

/// Sends the report. A failed send leaves a copy in the data folder.
pub fn send(app: &AppHandle, what: &str, contact: &str, with_files: bool) -> Result<String, String> {
    let (cfg, paths) = gather(app)?;
    let _ = app.emit("bug-progress", "Collecting files…");
    let items = if with_files { collect(app, &cfg, &paths) } else { vec![] };
    let bytes = body(app, what, contact, &items);
    if bytes.len() > MAX_BODY {
        return Err("The report is too large to send.".into());
    }
    let _ = app.emit("bug-progress", format!("Sending {} KB…", bytes.len().div_ceil(1024)));
    post(&bytes).map_err(|e| {
        let saved = paths.config_dir.join("bug-reports");
        let name = format!("report-{}.json", std::time::SystemTime::now().duration_since(std::time::UNIX_EPOCH).map_or(0, |d| d.as_secs()));
        match fs::create_dir_all(&saved).and_then(|_| fs::write(saved.join(&name), &bytes)) {
            Ok(()) => format!("{e} A copy is saved at {}.", unhome(&saved.join(&name).to_string_lossy(), &home())),
            Err(_) => e,
        }
    })
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn json_loses_secrets_and_keeps_flags() {
        let mut v = json!({
            "accounts": [{"login": "joshua", "password_saved": true, "token": "abc", "game_path": "/Users/me/FFXI",
                          "ext": {"Session_ID": "s3", "api_key": "k"}}],
            "last_account": "a1",
        });
        scrub_json(&mut v, "/Users/me");
        let s = v.to_string();
        for bad in ["joshua", "abc", "s3", "\"k\"", "/Users/me"] {
            assert!(!s.contains(bad), "{bad} in {s}");
        }
        assert!(s.contains("\"password_saved\":true") && s.contains("~/FFXI") && s.contains("a1"));
    }

    #[test]
    fn log_lines_lose_secrets() {
        let l = "> host64 --game /Users/me/g --user joshua --otp 123456 --authport 1";
        let out = scrub_line(l, "/Users/me");
        assert!(!out.contains("joshua") && !out.contains("123456") && !out.contains("/Users/me"));
        assert!(out.contains("--authport 1"));
        assert_eq!(scrub_line("FFXI_PASSWORD=hunter2", ""), "FFXI_PASSWORD=[removed]");
        assert_eq!(scrub_line("\"token\": \"x\"", ""), "\"token\":[removed]");
        assert_eq!(scrub_line("frame 12 ok", ""), "frame 12 ok");
    }

    #[test]
    fn names_are_accepted_by_the_server() {
        assert_eq!(safe_name(".bad name!.log"), "bad_name_.log");
    }
}
