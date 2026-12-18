//! A private server's own files: its DAT overlays and, for CatsEyeXI, its game client.
//!
//! - CatsEyeXI publishes everything in its launcher's manifest (launcher.catseyexi.com): the client,
//!   the server's DATs (in its Ashita build, under polplugins/DATs) and optional packs (HD textures,
//!   maps, music).
//! - Other servers' packs, such as Phoenix's era DATs, are in this project's private bucket, behind a
//!   Worker that wants the app's token (launcher/overlays). The URL and token are set at build time.
//!
//! Overlays go in a folder of overlays per server (overlays_dir), which the account takes as its DATs
//! folder: one subfolder per pack, in the order the game should prefer them (game.rs dat_folders).
//! Files are fetched in parallel, checked against the manifest's hash, and recorded, so a second run
//! only fetches what changed. Files a pack no longer has are removed from its folder.

use crate::installer::Progress;
use crate::installs::{CANCEL, CANCELLED};
use serde::{Deserialize, Serialize};
use sha1::Sha1;
use sha2::{Digest, Sha256};
use std::collections::HashMap;
use std::fs;
use std::io::{Read, Write};
use std::path::{Path, PathBuf};
use std::sync::atomic::{AtomicU64, AtomicUsize, Ordering};
use std::sync::Mutex;
use std::time::{Duration, Instant};

const CEXI: &str = "https://launcher.catseyexi.com";
const WORKERS: usize = 8;
const RECORD: &str = ".xioa-files.json";

/// The overlay server's address and the app's token for it, from the build's environment.
fn pack_server() -> Result<(&'static str, &'static str), String> {
    match (option_env!("XIOA_OVERLAY_URL"), option_env!("XIOA_OVERLAY_TOKEN")) {
        (Some(u), Some(t)) if !u.is_empty() && !t.is_empty() => Ok((u.trim_end_matches('/'), t)),
        _ => Err("This build of the launcher has no overlay downloads.".into()),
    }
}

/// Where a server's overlays go: a folder of overlays the account takes as its DATs folder.
pub fn overlays_dir(server: &str) -> Result<PathBuf, String> {
    if server.is_empty() || !server.chars().all(|c| c.is_ascii_alphanumeric() || c == '-') {
        return Err(format!("Not a server: {server}"));
    }
    let installs = crate::installs::installs_dir();
    Ok(installs.parent().unwrap_or(&installs).join("Overlays").join(server))
}

/// One pack a player can pick, as the launcher shows it.
#[derive(Serialize, Clone, Debug)]
pub struct Part {
    pub id: String,
    pub name: String,
    /// the game will not play on the server without it
    pub required: bool,
    /// picked unless the player says otherwise
    pub default_on: bool,
    pub files: usize,
    /// bytes, when the manifest says
    pub size: Option<u64>,
    pub installed: bool,
}

/// What to fetch for one pack: each file's URL, where it goes under the pack's folder, and its hash.
struct Plan {
    folder: String,
    files: Vec<Entry>,
    header: Option<(&'static str, &'static str)>,
}

#[derive(Clone)]
struct Entry {
    url: String,
    rel: String,
    size: Option<u64>,
    check: Check,
}

#[derive(Clone, PartialEq)]
enum Check {
    Sha256(String),
    /// the first hex digits of SHA-1, as CatsEyeXI's manifest gives them
    Sha1Prefix(String),
}

impl Check {
    fn key(&self) -> String {
        match self {
            Check::Sha256(h) => format!("sha256:{h}"),
            Check::Sha1Prefix(h) => format!("sha1:{h}"),
        }
    }
    fn matches(&self, data: &[u8]) -> bool {
        match self {
            Check::Sha256(h) => hex(&Sha256::digest(data)).eq_ignore_ascii_case(h),
            Check::Sha1Prefix(h) => hex(&Sha1::digest(data)).starts_with(&h.to_ascii_lowercase()),
        }
    }
}

fn hex(b: &[u8]) -> String {
    b.iter().map(|x| format!("{x:02x}")).collect()
}

fn agent() -> ureq::Agent {
    ureq::Agent::config_builder()
        .timeout_connect(Some(Duration::from_secs(15)))
        .timeout_recv_response(Some(Duration::from_secs(30)))
        .timeout_recv_body(Some(Duration::from_secs(120)))
        .http_status_as_error(false)
        .build()
        .into()
}

fn get(agent: &ureq::Agent, url: &str, header: Option<(&str, &str)>) -> Result<Vec<u8>, String> {
    let mut req = agent.get(url).header("User-Agent", concat!("XI-on-Anything/", env!("CARGO_PKG_VERSION")));
    if let Some((k, v)) = header {
        req = req.header(k, v);
    }
    let mut resp = req.call().map_err(|e| format!("{url}: {e}"))?;
    let status = resp.status().as_u16();
    if status == 403 {
        return Err("The overlay server refused this app. Update the launcher.".into());
    }
    if status != 200 {
        return Err(format!("{url}: HTTP {status}"));
    }
    let mut out = Vec::new();
    resp.body_mut()
        .with_config()
        .limit(2 << 30)
        .reader()
        .read_to_end(&mut out)
        .map_err(|e| format!("{url}: {e}"))?;
    Ok(out)
}

/// A path for a URL: each part percent-encoded.
fn url_path(p: &str) -> String {
    p.split('/')
        .map(|part| {
            part.bytes()
                .map(|b| match b {
                    b'A'..=b'Z' | b'a'..=b'z' | b'0'..=b'9' | b'-' | b'.' | b'_' | b'~' => (b as char).to_string(),
                    _ => format!("%{b:02X}"),
                })
                .collect::<String>()
        })
        .collect::<Vec<_>>()
        .join("/")
}

// --- CatsEyeXI ------------------------------------------------------------------------------------

#[derive(Deserialize)]
struct CexiLauncher {
    builds: Vec<CexiBuild>,
}

#[derive(Deserialize, Clone)]
struct CexiBuild {
    name: String,
    tag: String,
    folder: String,
}

/// The packs CatsEyeXI offers, as (part, the build it is in, the prefix in that build, the prefix
/// it drops). The server's DATs are in the Ashita build; the maps come in two sizes.
fn cexi_parts() -> Vec<(&'static str, &'static str, bool, bool, &'static str, String)> {
    let maps = if cfg!(any(target_os = "android", target_os = "ios")) { "1024x1024/" } else { "2048x2048/" };
    vec![
        ("catseyexi", "CatsEyeXI DATs", true, true, "ashita", "polplugins/DATs/catseyexi/".into()),
        ("ffxi-hd", "HD textures", false, false, "hd", String::new()),
        ("ffxi-maps", "HD maps", false, true, "maps", maps.into()),
        ("cexi-ui", "CatsEyeXI interface", false, false, "cexi-ui", String::new()),
        ("ffxi-lofi", "Lo-fi music", false, false, "lofi", String::new()),
    ]
}

fn cexi_builds(agent: &ureq::Agent) -> Result<Vec<CexiBuild>, String> {
    let body = get(agent, &format!("{CEXI}/launcher/launcher.json"), None)?;
    let l: CexiLauncher = serde_json::from_slice(&body).map_err(|e| format!("CatsEyeXI's launcher.json: {e}"))?;
    Ok(l.builds.into_iter().filter(|b| b.tag == "main").collect())
}

/// One CatsEyeXI build's files: "path=hash" lines, gzipped.
fn cexi_manifest(agent: &ureq::Agent, build: &CexiBuild) -> Result<Vec<(String, String)>, String> {
    let gz = get(agent, &format!("{CEXI}/launcher/build_main_{}.gz", build.name), None)?;
    let mut text = String::new();
    flate2::read::GzDecoder::new(&gz[..])
        .read_to_string(&mut text)
        .map_err(|e| format!("CatsEyeXI's {} file list: {e}", build.name))?;
    Ok(text
        .lines()
        .filter_map(|l| l.split_once('='))
        .map(|(p, h)| (p.replace('\\', "/"), h.trim().to_string()))
        .filter(|(p, _)| !p.is_empty())
        .collect())
}

fn cexi_entries(build: &CexiBuild, files: &[(String, String)], take: &str) -> Vec<Entry> {
    let folder = build.folder.replace('\\', "/");
    files
        .iter()
        .filter_map(|(p, h)| {
            let rel = p.strip_prefix(take)?;
            (!rel.is_empty() && dat_file(rel)).then(|| Entry {
                url: format!("{CEXI}/{}/{}", url_path(&folder), url_path(p)),
                rel: rel.to_string(),
                size: None,
                check: Check::Sha1Prefix(h.clone()),
            })
        })
        .collect()
}

/// Only what the game reads from an overlay: its ROM and sound folders and tables, no notes.
fn dat_file(rel: &str) -> bool {
    let top = rel.split('/').next().unwrap_or("").to_ascii_lowercase();
    top.starts_with("rom") || top.starts_with("sound") || top.ends_with(".dat")
}

fn cexi_plans(agent: &ureq::Agent) -> Result<Vec<(Part, Plan)>, String> {
    let builds = cexi_builds(agent)?;
    let mut lists: HashMap<String, Vec<(String, String)>> = HashMap::new();
    let mut out = Vec::new();
    for (id, name, required, default_on, build, take) in cexi_parts() {
        let Some(b) = builds.iter().find(|b| b.name == build) else { continue };
        if !lists.contains_key(build) {
            lists.insert(build.to_string(), cexi_manifest(agent, b)?);
        }
        let files = cexi_entries(b, &lists[build], &take);
        if files.is_empty() {
            continue;
        }
        let part = Part { id: id.into(), name: name.into(), required, default_on, files: files.len(), size: None, installed: false };
        out.push((part, Plan { folder: id.into(), files, header: None }));
    }
    if !out.iter().any(|(p, _)| p.required) {
        return Err("CatsEyeXI's file list has no server DATs in it.".into());
    }
    Ok(out)
}

/// CatsEyeXI's game client (its "game" build: FINAL FANTASY XI and the PlayOnline Viewer).
fn cexi_game_plan(agent: &ureq::Agent) -> Result<Plan, String> {
    let builds = cexi_builds(agent)?;
    let b = builds.iter().find(|b| b.name == "game").ok_or("CatsEyeXI offers no game client now.")?;
    let folder = b.folder.replace('\\', "/");
    let files = cexi_manifest(agent, b)?
        .into_iter()
        .map(|(p, h)| Entry { url: format!("{CEXI}/{}/{}", url_path(&folder), url_path(&p)), rel: p, size: None, check: Check::Sha1Prefix(h) })
        .collect();
    Ok(Plan { folder: String::new(), files, header: None })
}

// --- this project's packs -------------------------------------------------------------------------

#[derive(Deserialize)]
struct Index {
    packs: Vec<IndexPack>,
}

#[derive(Deserialize)]
struct IndexPack {
    id: String,
    name: String,
    #[serde(default)]
    server: String,
    #[serde(default)]
    size: Option<u64>,
    #[serde(default)]
    required: bool,
}

#[derive(Deserialize)]
struct Manifest {
    files: Vec<ManifestFile>,
}

#[derive(Deserialize)]
struct ManifestFile {
    path: String,
    size: u64,
    sha256: String,
}

fn pack_plans(agent: &ureq::Agent, server: &str) -> Result<Vec<(Part, Plan)>, String> {
    let (base, token) = pack_server()?;
    let header = Some(("X-XIOA-Token", token));
    let index: Index = serde_json::from_slice(&get(agent, &format!("{base}/v1/packs"), header)?).map_err(|e| format!("The overlay list: {e}"))?;
    let mut out = Vec::new();
    for p in index.packs.into_iter().filter(|p| p.server == server) {
        let m: Manifest = serde_json::from_slice(&get(agent, &format!("{base}/v1/packs/{}", url_path(&p.id)), header)?)
            .map_err(|e| format!("{}'s file list: {e}", p.name))?;
        let files: Vec<Entry> = m
            .files
            .into_iter()
            .filter(|f| crate::installs::inside(Path::new("/"), Path::new(&f.path)).is_some())
            .map(|f| Entry {
                url: format!("{base}/v1/packs/{}/f/{}", url_path(&p.id), url_path(&f.path)),
                rel: f.path,
                size: Some(f.size),
                check: Check::Sha256(f.sha256),
            })
            .collect();
        // a server with one pack: that pack is what it needs
        let part = Part { id: p.id.clone(), name: p.name, required: p.required, default_on: true, files: files.len(), size: p.size, installed: false };
        out.push((part, Plan { folder: p.id, files, header }));
    }
    if out.is_empty() {
        return Err(format!("No overlays for {server} yet."));
    }
    if !out.iter().any(|(p, _)| p.required) {
        out[0].0.required = true;
    }
    Ok(out)
}

fn plans(agent: &ureq::Agent, server: &str) -> Result<Vec<(Part, Plan)>, String> {
    match server {
        "cexi" => cexi_plans(agent),
        _ => pack_plans(agent, server),
    }
}

// --- the catalog and the install ------------------------------------------------------------------

/// The packs a server offers, and which are in its overlays folder already.
pub fn catalog(server: &str) -> Result<Vec<Part>, String> {
    let dir = overlays_dir(server)?;
    let agent = agent();
    Ok(plans(&agent, server)?
        .into_iter()
        .map(|(mut part, plan)| {
            part.installed = dir.join(&plan.folder).join(RECORD).is_file();
            part
        })
        .collect())
}

/// Fetches the packs `ids` (and every required one) into the server's overlays folder, and removes
/// any other pack the launcher put there. Returns that folder, for the account's DATs.
pub fn install(server: &str, ids: &[String], report: &mut dyn FnMut(Progress)) -> Result<PathBuf, String> {
    CANCEL.store(false, Ordering::SeqCst);
    let dir = overlays_dir(server)?;
    fs::create_dir_all(&dir).map_err(|e| format!("{}: {e}", dir.display()))?;
    let agent = agent();
    report(Progress { step: 1, steps: 1, label: "Getting the file list".into(), fraction: None, detail: String::new() });
    let all = plans(&agent, server)?;
    let picked: Vec<&(Part, Plan)> = all.iter().filter(|(p, _)| p.required || ids.contains(&p.id)).collect();
    let steps = picked.len() as u32;
    for (i, (part, plan)) in picked.iter().enumerate() {
        let step = i as u32 + 1;
        fetch(&agent, plan, &dir.join(&plan.folder), &mut |fraction, detail| {
            report(Progress { step, steps, label: format!("Downloading {}", part.name), fraction, detail })
        })?;
    }
    // a pack not picked now goes: its folder is the launcher's own
    for (part, plan) in &all {
        if !picked.iter().any(|(p, _)| p.id == part.id) && dir.join(&plan.folder).join(RECORD).is_file() {
            let _ = fs::remove_dir_all(dir.join(&plan.folder));
        }
    }
    Ok(dir)
}

/// Installs CatsEyeXI's game client into `dest` (an install's folder); returns the folder holding
/// FFXiMain.dll.
pub fn install_cexi_game(dest: &Path, report: &mut dyn FnMut(Progress)) -> Result<PathBuf, String> {
    CANCEL.store(false, Ordering::SeqCst);
    let agent = agent();
    report(Progress { step: 1, steps: 1, label: "Getting CatsEyeXI's file list".into(), fraction: None, detail: String::new() });
    let plan = cexi_game_plan(&agent)?;
    fetch(&agent, &plan, dest, &mut |fraction, detail| {
        report(Progress { step: 1, steps: 1, label: "Downloading CatsEyeXI's game".into(), fraction, detail })
    })?;
    crate::installs::locate(dest).ok_or_else(|| "CatsEyeXI's files have no FFXiMain.dll in them.".into())
}

/// Brings `dir` to the plan's files: fetches what is missing or changed, then drops what the plan no
/// longer has (when the launcher made the folder: it has a record).
fn fetch(agent: &ureq::Agent, plan: &Plan, dir: &Path, on: &mut dyn FnMut(Option<f32>, String)) -> Result<(), String> {
    fs::create_dir_all(dir).map_err(|e| format!("{}: {e}", dir.display()))?;
    let record_path = dir.join(RECORD);
    let old: HashMap<String, String> = fs::read(&record_path).ok().and_then(|b| serde_json::from_slice(&b).ok()).unwrap_or_default();
    let had_record = record_path.is_file();

    // what is already there, by the record and the file's size
    let mut todo = Vec::new();
    let mut have: HashMap<String, String> = HashMap::new();
    for e in &plan.files {
        let Some(dest) = crate::installs::inside(dir, Path::new(&e.rel)) else { continue };
        let size_ok = match (e.size, fs::metadata(&dest)) {
            (_, Err(_)) => false,
            (Some(want), Ok(m)) => m.len() == want,
            (None, Ok(_)) => true,
        };
        if size_ok && old.get(&e.rel) == Some(&e.check.key()) {
            have.insert(e.rel.clone(), e.check.key());
        } else {
            todo.push((e.clone(), dest));
        }
    }
    let total_files = todo.len();
    let total_bytes: u64 = todo.iter().filter_map(|(e, _)| e.size).sum();
    let done_files = AtomicUsize::new(0);
    let done_bytes = AtomicU64::new(0);
    let next = AtomicUsize::new(0);
    let failed: Mutex<Option<String>> = Mutex::new(None);
    let got: Mutex<Vec<(String, String)>> = Mutex::new(Vec::new());

    std::thread::scope(|s| {
        for _ in 0..WORKERS.min(total_files.max(1)) {
            s.spawn(|| loop {
                let i = next.fetch_add(1, Ordering::SeqCst);
                if i >= todo.len() || CANCEL.load(Ordering::SeqCst) || failed.lock().unwrap().is_some() {
                    return;
                }
                let (e, dest) = &todo[i];
                match fetch_one(agent, e, dest, plan.header) {
                    Ok(n) => {
                        done_bytes.fetch_add(n, Ordering::SeqCst);
                        done_files.fetch_add(1, Ordering::SeqCst);
                        got.lock().unwrap().push((e.rel.clone(), e.check.key()));
                    }
                    Err(err) => {
                        failed.lock().unwrap().get_or_insert(err);
                    }
                }
            });
        }
        let mut shown = Instant::now() - Duration::from_secs(1);
        while done_files.load(Ordering::SeqCst) < total_files && failed.lock().unwrap().is_none() && !CANCEL.load(Ordering::SeqCst) {
            if shown.elapsed() >= Duration::from_millis(250) {
                shown = Instant::now();
                let (f, b) = (done_files.load(Ordering::SeqCst), done_bytes.load(Ordering::SeqCst));
                let fraction = if total_bytes > 0 { b as f32 / total_bytes as f32 } else { f as f32 / total_files.max(1) as f32 };
                let mb = |n: u64| n as f64 / 1_048_576.0;
                let detail = if total_bytes > 0 {
                    format!("{f} of {total_files} files, {:.0} of {:.0} MB", mb(b), mb(total_bytes))
                } else {
                    format!("{f} of {total_files} files, {:.0} MB", mb(b))
                };
                on(Some(fraction.min(1.0)), detail);
            }
            std::thread::sleep(Duration::from_millis(50));
        }
    });

    // what came, recorded even when the run stopped part way, so the next carries on
    for (rel, key) in got.into_inner().unwrap() {
        have.insert(rel, key);
    }
    let record = serde_json::to_vec(&have).map_err(|e| e.to_string())?;
    fs::write(&record_path, record).map_err(|e| format!("{}: {e}", record_path.display()))?;
    if CANCEL.load(Ordering::SeqCst) {
        return Err(CANCELLED.into());
    }
    if let Some(e) = failed.into_inner().unwrap() {
        return Err(e);
    }
    // files from an older version of the pack
    if had_record {
        for rel in old.keys().filter(|r| !have.contains_key(*r)) {
            if let Some(p) = crate::installs::inside(dir, Path::new(rel)) {
                let _ = fs::remove_file(p);
            }
        }
    }
    on(Some(1.0), format!("{total_files} files"));
    Ok(())
}

/// One file, checked, written beside its place and then moved there. Returns its size.
fn fetch_one(agent: &ureq::Agent, e: &Entry, dest: &Path, header: Option<(&str, &str)>) -> Result<u64, String> {
    let mut last = String::new();
    for attempt in 0..4 {
        if attempt > 0 {
            std::thread::sleep(Duration::from_millis(500 << attempt));
        }
        let data = match get(agent, &e.url, header) {
            Ok(d) => d,
            Err(err) => {
                last = err;
                continue;
            }
        };
        if !e.check.matches(&data) || e.size.is_some_and(|s| s != data.len() as u64) {
            last = format!("{}: the download did not match its checksum", e.rel);
            continue;
        }
        if let Some(parent) = dest.parent() {
            fs::create_dir_all(parent).map_err(|err| format!("{}: {err}", parent.display()))?;
        }
        let mut part = dest.as_os_str().to_owned();
        part.push(".part");
        let part = PathBuf::from(part);
        let mut f = fs::File::create(&part).map_err(|err| format!("{}: {err}", part.display()))?;
        f.write_all(&data).map_err(|err| format!("{}: {err}", part.display()))?;
        drop(f);
        fs::rename(&part, dest).map_err(|err| format!("{}: {err}", dest.display()))?;
        return Ok(data.len() as u64);
    }
    Err(last)
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn checks_match_their_hashes() {
        assert!(Check::Sha1Prefix("a9993e".into()).matches(b"abc"));
        assert!(!Check::Sha1Prefix("a9993f".into()).matches(b"abc"));
        assert!(Check::Sha256("ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad".into()).matches(b"abc"));
    }

    #[test]
    fn urls_keep_slashes_and_encode_the_rest() {
        assert_eq!(url_path("FINAL FANTASY XI/ROM/0/1.DAT"), "FINAL%20FANTASY%20XI/ROM/0/1.DAT");
    }

    #[test]
    fn cexi_entries_take_the_prefix_and_dats_only() {
        let b = CexiBuild { name: "ashita".into(), tag: "main".into(), folder: "builds\\main\\Ashita".into() };
        let files = vec![
            ("polplugins/DATs/catseyexi/ROM/1/2.DAT".to_string(), "abc123".to_string()),
            ("polplugins/DATs/catseyexi/FTABLE.DAT".to_string(), "def456".to_string()),
            ("polplugins/DATs/README.txt".to_string(), "000000".to_string()),
            ("addons/x.lua".to_string(), "111111".to_string()),
        ];
        let e = cexi_entries(&b, &files, "polplugins/DATs/catseyexi/");
        let rels: Vec<&str> = e.iter().map(|e| e.rel.as_str()).collect();
        assert_eq!(rels, ["ROM/1/2.DAT", "FTABLE.DAT"]);
        assert_eq!(e[0].url, "https://launcher.catseyexi.com/builds/main/Ashita/polplugins/DATs/catseyexi/ROM/1/2.DAT");
    }

    #[test]
    #[ignore] // live: CatsEyeXI's server
    fn cexi_catalog_is_there() {
        let parts = cexi_plans(&agent()).unwrap();
        assert!(parts.iter().any(|(p, plan)| p.id == "catseyexi" && plan.files.len() > 100));
    }

    #[test]
    #[ignore] // live: fetches CatsEyeXI's small interface pack twice, the second time from the record
    fn cexi_pack_downloads_and_resumes() {
        let a = agent();
        let (_, plan) = cexi_plans(&a).unwrap().into_iter().find(|(p, _)| p.id == "cexi-ui").unwrap();
        let dir = std::env::temp_dir().join(format!("xioa-cexi-ui-{}", std::process::id()));
        let mut lines = Vec::new();
        fetch(&a, &plan, &dir, &mut |_, d| lines.push(d)).unwrap();
        assert!(dir.join("ROM/0/12.DAT").is_file());
        lines.clear();
        fetch(&a, &plan, &dir, &mut |_, d| lines.push(d)).unwrap();
        assert_eq!(lines.last().map(String::as_str), Some("0 files"));
        let _ = fs::remove_dir_all(&dir);
    }

    #[test]
    #[ignore] // live: the overlay Worker; build with XIOA_OVERLAY_URL and XIOA_OVERLAY_TOKEN set
    fn phoenix_pack_downloads() {
        let a = agent();
        let (part, plan) = pack_plans(&a, "phoenix").unwrap().into_iter().next().unwrap();
        assert_eq!(part.id, "phoenix-era");
        let dir = std::env::temp_dir().join(format!("xioa-phoenix-{}", std::process::id()));
        fetch(&a, &plan, &dir, &mut |_, _| {}).unwrap();
        assert!(dir.join("ROM/0/4.DAT").is_file());
        let _ = fs::remove_dir_all(&dir);
    }
}
