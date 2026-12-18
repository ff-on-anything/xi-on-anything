//! HorizonXI's own install and update path (desktop only).
//!
//! HorizonXI publishes its client as a chain of zips. The launcher API lists them
//! (`update-game?ver=N` gives every update after version N), each with a magnet link and the files
//! that update removes. Each zip holds an Ashita v4 folder: the game in
//! `SquareEnix/FINAL FANTASY XI`, the DAT overlays under `polplugins`. The zips are downloaded by
//! torrent one at a time and extracted over the install in order. The version reached is written
//! to the install after each zip, so a stopped install carries on where it was.

use crate::installer::Progress;
use serde::Deserialize;
use std::fs;
use std::io;
use std::path::{Path, PathBuf};
use std::sync::atomic::Ordering;
use std::time::Duration;

const API: &str = "https://api.horizonxi.com/api/v1/launcher/update-game?ver=";
const INSTALL_API: &str = "https://api.horizonxi.com/api/v1/launcher/install-game";
/// in the install folder: the number of the last update applied
const VERSION_FILE: &str = ".horizon-version";
/// in the install folder: where the torrents download, emptied as each zip is used
const WORK: &str = ".horizon-download";

/// One update, as the API lists it.
#[derive(Deserialize, Clone, Debug)]
#[serde(rename_all = "camelCase")]
pub struct Update {
    pub version: u32,
    pub marketing_version: String,
    pub update_zip_name: String,
    pub update_magnet_link: String,
    #[serde(default)]
    pub delete_files: Vec<String>,
}

/// What `install-game` says: the full client, which later updates go over.
#[derive(Deserialize)]
#[serde(rename_all = "camelCase")]
struct InstallData {
    install_data: Base,
}

#[derive(Deserialize)]
#[serde(rename_all = "camelCase")]
struct Base {
    base_game_version: u32,
    base_game_marketing_version: String,
    base_game_magnet_link: String,
    base_zip_name: String,
}

/// The full client as an update, so it installs like one.
fn base() -> Result<Update, String> {
    let text = get(INSTALL_API)?;
    let b = serde_json::from_str::<InstallData>(&text).map_err(|e| format!("HorizonXI's install data: {e}"))?.install_data;
    Ok(Update {
        version: b.base_game_version,
        marketing_version: b.base_game_marketing_version,
        update_zip_name: b.base_zip_name,
        update_magnet_link: b.base_game_magnet_link,
        delete_files: Vec::new(),
    })
}

fn get(url: &str) -> Result<String, String> {
    let agent: ureq::Agent = ureq::Agent::config_builder().timeout_global(Some(Duration::from_secs(30))).build().into();
    agent
        .get(url)
        .call()
        .and_then(|r| r.into_body().read_to_string())
        .map_err(|e| format!("HorizonXI's launcher API: {e}"))
}

/// Where an install ended up.
pub struct Installed {
    /// the folder holding FFXiMain.dll
    pub game: PathBuf,
    /// the DAT overlays folder, when the install has one
    pub dats: Option<PathBuf>,
    pub version: String,
}

/// The number of the last update applied to `dir`, 0 for none.
pub fn installed_version(dir: &Path) -> u32 {
    fs::read_to_string(dir.join(VERSION_FILE)).ok().and_then(|t| t.trim().parse().ok()).unwrap_or(0)
}

/// The updates after `after`, oldest first, each zip once (the API lists some twice).
pub fn updates_after(after: u32) -> Result<Vec<Update>, String> {
    let text = get(&format!("{API}{after}"))?;
    let list: Vec<Update> = serde_json::from_str(&text).map_err(|e| format!("HorizonXI's update list: {e}"))?;
    Ok(newer(list, after))
}

/// `list` as the updates after `after`, oldest first, each zip once.
fn newer(mut list: Vec<Update>, after: u32) -> Vec<Update> {
    list.retain(|u| u.version > after && !u.update_magnet_link.is_empty());
    list.sort_by_key(|u| u.version);
    let mut seen = Vec::new();
    list.retain(|u| {
        let new = !seen.contains(&u.update_zip_name);
        seen.push(u.update_zip_name.clone());
        new
    });
    list
}

/// The Ashita folder inside an install. The full client's zip holds one folder (`HorizonXI`) that
/// has it, the updates' zips are the folder's contents, so updates go where `Ashita.dll` is.
fn ashita_root(dir: &Path) -> PathBuf {
    if dir.join("Ashita.dll").is_file() {
        return dir.to_path_buf();
    }
    let inner = fs::read_dir(dir)
        .into_iter()
        .flatten()
        .flatten()
        .map(|e| e.path())
        .find(|p| p.join("Ashita.dll").is_file());
    inner.unwrap_or_else(|| dir.to_path_buf())
}

/// The DAT overlays folder of an install: `DATs` (or `pivot`) under a `polplugins` folder.
pub fn find_dats(dir: &Path) -> Option<PathBuf> {
    let mut stack = vec![dir.to_path_buf()];
    while let Some(d) = stack.pop() {
        let parent = d.file_name().map(|n| n.to_string_lossy().to_ascii_lowercase()).unwrap_or_default();
        for e in fs::read_dir(&d).ok()?.flatten() {
            let p = e.path();
            if !p.is_dir() {
                continue;
            }
            let name = e.file_name().to_string_lossy().to_ascii_lowercase();
            if parent == "polplugins" && (name == "dats" || name == "pivot") {
                return Some(p);
            }
            if !name.starts_with('.') {
                stack.push(p);
            }
        }
    }
    None
}

/// The DATs folder of the install that `path` is in or is: the game folder, the install's folder or
/// the Ashita folder. Looks only at the few places it can be.
pub fn dats_near(path: &Path) -> Option<PathBuf> {
    for p in path.ancestors().take(4) {
        for root in [p.to_path_buf(), p.join("HorizonXI")] {
            for name in ["DATs", "pivot"] {
                let d = root.join("polplugins").join(name);
                if d.is_dir() {
                    return Some(d);
                }
            }
        }
    }
    None
}

fn stopped() -> bool {
    crate::installs::CANCEL.load(Ordering::SeqCst)
}

/// Brings the install in `dir` up to date, downloading and applying each update in turn.
pub fn install(dir: &Path, report: &mut dyn FnMut(Progress)) -> Result<Installed, String> {
    crate::installs::CANCEL.store(false, Ordering::SeqCst);
    fs::create_dir_all(dir).map_err(|e| format!("{}: {e}", dir.display()))?;
    // an empty install starts from the full client, then takes the updates after it
    let mut todo = Vec::new();
    let mut have = installed_version(dir);
    if have == 0 {
        let b = base()?;
        have = b.version;
        todo.push(b);
    }
    todo.extend(updates_after(have)?);
    let steps = todo.len() as u32;
    for (i, u) in todo.iter().enumerate() {
        if stopped() {
            return Err(crate::installs::CANCELLED.into());
        }
        let step = i as u32 + 1;
        let label = format!("HorizonXI {}", u.marketing_version);
        let zip = download(dir, u, &mut |fraction, detail| {
            report(Progress { step, steps, label: format!("Downloading {label}"), fraction, detail })
        })?;
        report(Progress { step, steps, label: format!("Installing {label}"), fraction: None, detail: u.update_zip_name.clone() });
        let root = ashita_root(dir);
        extract(&zip, &root)?;
        let root = ashita_root(dir);
        for rel in &u.delete_files {
            if let Some(p) = crate::installs::inside(&root, Path::new(rel)) {
                if p.is_dir() {
                    let _ = fs::remove_dir_all(&p);
                } else {
                    let _ = fs::remove_file(&p);
                }
            }
        }
        fs::write(dir.join(VERSION_FILE), u.version.to_string()).map_err(|e| e.to_string())?;
        let _ = fs::remove_dir_all(dir.join(WORK).join(&u.update_zip_name));
    }
    let _ = fs::remove_dir_all(dir.join(WORK));
    let game = crate::installs::locate(dir).ok_or("HorizonXI's files have no FFXiMain.dll in them.")?;
    let version = todo.last().map(|u| u.marketing_version.clone()).unwrap_or_default();
    Ok(Installed { game, dats: find_dats(dir), version })
}

/// Downloads one update's zip by its magnet link; returns the file.
fn download(dir: &Path, u: &Update, on: &mut dyn FnMut(Option<f32>, String)) -> Result<PathBuf, String> {
    use librqbit::{AddTorrent, AddTorrentOptions, Session};
    let out = dir.join(WORK).join(&u.update_zip_name);
    fs::create_dir_all(&out).map_err(|e| format!("{}: {e}", out.display()))?;
    let magnet = u.update_magnet_link.clone();
    let run = async {
        let session = Session::new(out.clone()).await.map_err(|e| format!("Torrent: {e}"))?;
        let added = session
            .add_torrent(AddTorrent::from_url(magnet), Some(AddTorrentOptions { overwrite: true, ..Default::default() }))
            .await
            .map_err(|e| format!("Torrent: {e}"))?;
        let handle = added.into_handle().ok_or("Torrent: nothing to download.")?;
        loop {
            let s = handle.stats();
            if let Some(e) = &s.error {
                return Err(format!("Torrent: {e}"));
            }
            if s.finished {
                break;
            }
            if stopped() {
                return Err(crate::installs::CANCELLED.to_string());
            }
            let fraction = (s.total_bytes > 0).then(|| s.progress_bytes as f32 / s.total_bytes as f32);
            let detail = match s.total_bytes {
                0 => "Finding peers".to_string(),
                t => format!("{:.0} of {:.0} MB", s.progress_bytes as f64 / 1e6, t as f64 / 1e6),
            };
            on(fraction, detail);
            tokio::time::sleep(Duration::from_millis(500)).await;
        }
        session.stop().await;
        Ok::<(), String>(())
    };
    tauri::async_runtime::block_on(run)?;
    find_zip(&out).ok_or_else(|| format!("The download of {} has no zip in it.", u.update_zip_name))
}

fn find_zip(dir: &Path) -> Option<PathBuf> {
    for e in fs::read_dir(dir).ok()?.flatten() {
        let p = e.path();
        if p.is_dir() {
            if let Some(z) = find_zip(&p) {
                return Some(z);
            }
        } else if p.extension().is_some_and(|x| x.eq_ignore_ascii_case("zip")) {
            return Some(p);
        }
    }
    None
}

/// Extracts the zip over `dest`: files replace what is there.
fn extract(zip: &Path, dest: &Path) -> Result<(), String> {
    let file = fs::File::open(zip).map_err(|e| format!("{}: {e}", zip.display()))?;
    let mut archive = zip::ZipArchive::new(file).map_err(|e| format!("{}: {e}", zip.display()))?;
    for i in 0..archive.len() {
        if stopped() {
            return Err(crate::installs::CANCELLED.into());
        }
        let mut f = archive.by_index(i).map_err(|e| e.to_string())?;
        let Some(path) = crate::installs::inside(dest, Path::new(f.name())) else { continue };
        if f.is_dir() {
            fs::create_dir_all(&path).map_err(|e| format!("{}: {e}", path.display()))?;
            continue;
        }
        if let Some(parent) = path.parent() {
            fs::create_dir_all(parent).map_err(|e| format!("{}: {e}", parent.display()))?;
        }
        let mut out = fs::File::create(&path).map_err(|e| format!("{}: {e}", path.display()))?;
        io::copy(&mut f, &mut out).map_err(|e| format!("{}: {e}", path.display()))?;
    }
    Ok(())
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn dats_are_found_from_any_folder_of_the_install() {
        let root = std::env::temp_dir().join(format!("hz-dats-{}", std::process::id()));
        let game = root.join("HorizonXI/SquareEnix/FINAL FANTASY XI");
        let dats = root.join("HorizonXI/polplugins/DATs");
        fs::create_dir_all(&game).unwrap();
        fs::create_dir_all(&dats).unwrap();
        assert_eq!(dats_near(&game), Some(dats.clone()));
        assert_eq!(dats_near(&root), Some(dats));
        assert_eq!(dats_near(Path::new("/nonexistent/place")), None);
        let _ = fs::remove_dir_all(&root);
    }

    #[test]
    fn updates_are_ordered_and_unique() {
        let json = r#"[
            {"deleteFiles":[],"updateZipName":"b.zip","updateMagnetLink":"magnet:?xt=b","version":21,"marketingVersion":"2.0.2"},
            {"deleteFiles":["addons/x"],"updateZipName":"a.zip","updateMagnetLink":"magnet:?xt=a","version":20,"marketingVersion":"2.0.2"},
            {"deleteFiles":[],"updateZipName":"a.zip","updateMagnetLink":"magnet:?xt=a","version":19,"marketingVersion":"2.0.1"}
        ]"#;
        let list: Vec<Update> = serde_json::from_str(json).unwrap();
        let got = newer(list.clone(), 0);
        assert_eq!(got.iter().map(|u| u.version).collect::<Vec<_>>(), [19, 21]);
        assert_eq!(newer(list, 19).len(), 2);
    }
}

#[cfg(test)]
mod live {
    use super::*;

    /// Downloads the base client by torrent into $HORIZON_TEST_DIR and extracts it.
    #[test]
    #[ignore]
    fn base_client() {
        let dir = PathBuf::from(std::env::var("HORIZON_TEST_DIR").unwrap());
        let u = base().unwrap();
        eprintln!("base {} {}", u.version, u.update_zip_name);
        let mut last = 0;
        let zip = download(&dir, &u, &mut |f, d| {
            let pct = f.map_or(0, |f| (f * 100.0) as u32);
            if pct >= last + 2 || f.is_none() {
                last = pct;
                eprintln!("{pct}% {d}");
            }
        })
        .unwrap();
        extract(&zip, &dir).unwrap();
        eprintln!("game {:?} dats {:?}", crate::installs::locate(&dir), find_dats(&dir));
    }

    /// Downloads the first update by torrent into $HORIZON_TEST_DIR and extracts it.
    #[test]
    #[ignore]
    fn first_update() {
        let dir = PathBuf::from(std::env::var("HORIZON_TEST_DIR").unwrap());
        let u = updates_after(0).unwrap().remove(0);
        eprintln!("update {} {}", u.version, u.update_zip_name);
        let mut last = 0;
        let zip = download(&dir, &u, &mut |f, d| {
            let pct = f.map_or(0, |f| (f * 100.0) as u32);
            if pct != last || f.is_none() {
                last = pct;
                eprintln!("{pct}% {d}");
            }
        })
        .unwrap();
        eprintln!("zip {} bytes {}", zip.display(), fs::metadata(&zip).unwrap().len());
        extract(&zip, &dir).unwrap();
        eprintln!("game {:?} dats {:?}", crate::installs::locate(&dir), find_dats(&dir));
    }
}
