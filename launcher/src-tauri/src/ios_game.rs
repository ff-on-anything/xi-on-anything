//! iOS: the game in this app's own process (one process an app). The game is xi-on-anything's host
//! and one game build's translation as one library. The app carries one per game build in its
//! Frameworks, XIGame-<build>.dylib, which Sideloadly signs with the rest of the app. Play calls its
//! xi_ios_play (platforms/ios/ios_main.c) on the main thread, where it runs until the game ends, SDL
//! pumping the run loop as it goes, and the launcher's view comes back after. A later Play runs the
//! game again in the same library (Image).

use std::ffi::{c_char, c_int, CString};
use std::path::{Path, PathBuf};
use tauri::{AppHandle, Emitter, Manager};

type Play = unsafe extern "C" fn(c_int, *mut *mut c_char) -> c_int;

/// The app's game library for the install at `game`: Frameworks/XIGame-<build>.dylib.
fn library_for(game: &str) -> Result<PathBuf, String> {
    let build = crate::gamever::host64_build(Path::new(game))?.ok_or("This version of the game can't be played with the app yet.")?;
    let exe = std::env::current_exe().map_err(|e| e.to_string())?;
    let lib = exe.parent().unwrap_or(Path::new(".")).join("Frameworks").join(format!("XIGame-{build}.dylib"));
    if lib.is_file() {
        Ok(lib)
    } else {
        Err(format!("This app has no game for game version {build} yet. Update the app, or report it if this is the newest."))
    }
}

fn lookup(handle: *mut libc::c_void) -> Option<Play> {
    let p = unsafe { libc::dlsym(handle, c"xi_ios_play".as_ptr()) };
    (!p.is_null()).then(|| unsafe { std::mem::transmute::<*mut libc::c_void, Play>(p) })
}

/// Whether the game is in the process from its start: injected (Sideloadly), or linked into the app.
pub fn loaded() -> bool {
    lookup(libc::RTLD_DEFAULT).is_some()
}

fn open(path: &Path) -> Result<Play, String> {
    let c = CString::new(path.to_string_lossy().as_bytes()).map_err(|e| e.to_string())?;
    let h = unsafe { libc::dlopen(c.as_ptr(), libc::RTLD_NOW | libc::RTLD_LOCAL) };
    if h.is_null() {
        let e = unsafe { std::ffi::CStr::from_ptr(libc::dlerror()) }.to_string_lossy().into_owned();
        return Err(format!("{}: {e}", path.display()));
    }
    lookup(h).ok_or_else(|| format!("{}: no xi_ios_play in it", path.display()))
}

/// The game's entry: in the process already (a developer's build, or Sideloadly's), else the
/// library at the first of `paths` loaded now. dyld opens a path once, so a later Play of the same
/// build gets the same library back.
fn play_fn(paths: &[PathBuf]) -> Result<Play, String> {
    if let Some(p) = lookup(libc::RTLD_DEFAULT) {
        return Ok(p);
    }
    let mut why = String::new();
    for path in paths.iter().filter(|p| p.is_file()) {
        match open(path) {
            Ok(p) => return Ok(p),
            Err(e) => why = e,
        }
    }
    Err(if why.is_empty() { "The app has no game library.".into() } else { format!("The game library didn't load ({why}).") })
}

/// A game library in this process. iOS runs only signed code from the app, and dyld never unloads a
/// library with Objective-C or thread-locals in it, so the game runs again in the same library: its
/// writable data is copied as it was loaded and put back before the next run. The run gives back
/// all it holds outside that data first (end_run, platforms/ios/ios_main.c).
struct Image {
    /// the data sections' addresses and contents as loaded; None for the app's own executable
    data: Option<Vec<(usize, Vec<u8>)>>,
    /// a thread-local's descriptor and the thread-locals' first contents
    tls: Option<(usize, Vec<u8>)>,
    /// xi_ios_clean: whether the last run gave everything back
    clean: usize,
    ran: bool,
}

static IMAGES: std::sync::Mutex<Vec<(usize, Image)>> = std::sync::Mutex::new(Vec::new());

#[repr(C)]
struct MachHeader {
    magic: u32,
    cputype: i32,
    cpusubtype: i32,
    filetype: u32,
    ncmds: u32,
    sizeofcmds: u32,
    flags: u32,
    reserved: u32,
}

#[repr(C)]
struct Segment {
    cmd: u32,
    cmdsize: u32,
    segname: [u8; 16],
    vmaddr: u64,
    vmsize: u64,
    fileoff: u64,
    filesize: u64,
    maxprot: i32,
    initprot: i32,
    nsects: u32,
    flags: u32,
}

#[repr(C)]
struct Section {
    sectname: [u8; 16],
    segname: [u8; 16],
    addr: u64,
    size: u64,
    offset: u32,
    align: u32,
    reloff: u32,
    nreloc: u32,
    flags: u32,
    reserved: [u32; 3],
}

#[repr(C)]
struct TlvDescriptor {
    thunk: unsafe extern "C" fn(*mut TlvDescriptor) -> *mut u8,
    key: usize,
    offset: usize,
}

const LC_SEGMENT_64: u32 = 0x19;
const S_THREAD_LOCAL_REGULAR: u32 = 0x11;
const S_THREAD_LOCAL_ZEROFILL: u32 = 0x12;
const S_THREAD_LOCAL_VARIABLES: u32 = 0x13;

fn name(b: &[u8; 16]) -> &str {
    std::str::from_utf8(&b[..b.iter().position(|&c| c == 0).unwrap_or(16)]).unwrap_or("")
}

/// Every section of the loaded image at `header`, with its address in memory.
fn sections(header: usize) -> Vec<(String, String, usize, usize, u32)> {
    let mh = unsafe { &*(header as *const MachHeader) };
    let mut segs = Vec::new();
    let mut at = header + std::mem::size_of::<MachHeader>();
    for _ in 0..mh.ncmds {
        let seg = unsafe { &*(at as *const Segment) };
        if seg.cmd == LC_SEGMENT_64 {
            segs.push(at);
        }
        at += seg.cmdsize as usize;
    }
    let text = segs.iter().map(|&a| unsafe { &*(a as *const Segment) }).find(|s| name(&s.segname) == "__TEXT");
    let slide = header.wrapping_sub(text.map_or(0, |t| t.vmaddr as usize));
    let mut out = Vec::new();
    for a in segs {
        let seg = unsafe { &*(a as *const Segment) };
        for i in 0..seg.nsects as usize {
            let s = unsafe { &*((a + std::mem::size_of::<Segment>() + i * std::mem::size_of::<Section>()) as *const Section) };
            out.push((name(&s.segname).to_string(), name(&s.sectname).to_string(), slide.wrapping_add(s.addr as usize), s.size as usize, s.flags & 0xff));
        }
    }
    out
}

/// The image's writable data and its thread-locals' first contents, as loaded. Objective-C's own
/// sections are the runtime's, which keeps its classes in them: they stay as they are.
fn snapshot(header: usize) -> Image {
    extern "C" {
        fn _dyld_get_image_header(index: u32) -> *const libc::c_void;
    }
    let main = unsafe { _dyld_get_image_header(0) } as usize;
    if header == main {
        return Image { data: None, tls: None, clean: 0, ran: false };
    }
    let all = sections(header);
    let mut data = Vec::new();
    for (seg, sect, addr, size, _) in &all {
        if seg.starts_with("__DATA") && matches!(sect.as_str(), "__data" | "__bss" | "__common") {
            data.push((*addr, unsafe { std::slice::from_raw_parts(*addr as *const u8, *size) }.to_vec()));
        }
    }
    let tls = all.iter().find(|s| s.4 == S_THREAD_LOCAL_VARIABLES && s.3 > 0).map(|s| s.2).and_then(|desc| {
        let parts: Vec<_> = all.iter().filter(|s| s.4 == S_THREAD_LOCAL_REGULAR || s.4 == S_THREAD_LOCAL_ZEROFILL).collect();
        let lo = parts.iter().map(|s| s.2).min()?;
        let hi = parts.iter().map(|s| s.2 + s.3).max()?;
        let mut first = vec![0u8; hi - lo];
        for s in parts.iter().filter(|s| s.4 == S_THREAD_LOCAL_REGULAR) {
            first[s.2 - lo..s.2 - lo + s.3].copy_from_slice(unsafe { std::slice::from_raw_parts(s.2 as *const u8, s.3) });
        }
        Some((desc, first))
    });
    Image { data: Some(data), tls, clean: 0, ran: false }
}

/// Puts the image's data back as it was loaded, and this thread's (the main thread's, where the game
/// runs) thread-locals as they start. Only once the last run gave everything back.
fn restore(img: &Image) {
    for (addr, bytes) in img.data.iter().flatten() {
        unsafe { std::ptr::copy_nonoverlapping(bytes.as_ptr(), *addr as *mut u8, bytes.len()) };
    }
    if let Some((desc, first)) = &img.tls {
        let d = *desc as *mut TlvDescriptor;
        unsafe {
            // newer dyld keeps the variable's offset in the key's high half and the block's size
            // in the offset's
            let (key, offset) = ((*d).key, (*d).offset);
            let packed = offset & 0xffff_ffff == 0 && offset >> 32 != 0;
            let block = ((*d).thunk)(d).sub(if packed { key >> 32 } else { offset });
            let len = if packed { first.len().min(offset >> 32) } else { first.len() };
            std::ptr::copy_nonoverlapping(first.as_ptr(), block, len);
        }
    }
}

/// The image `play` is in, noted (its data copied) the first time.
fn note(play: Play) -> Result<usize, String> {
    let mut info: libc::Dl_info = unsafe { std::mem::zeroed() };
    if unsafe { libc::dladdr(play as *const libc::c_void, &mut info) } == 0 {
        return Err("The game library can't be found in the app.".into());
    }
    let header = info.dli_fbase as usize;
    let mut images = IMAGES.lock().map_err(|e| e.to_string())?;
    if !images.iter().any(|(h, _)| *h == header) {
        let mut img = snapshot(header);
        let h = unsafe { libc::dlopen(info.dli_fname, libc::RTLD_NOLOAD | libc::RTLD_LOCAL) };
        if !h.is_null() {
            img.clean = unsafe { libc::dlsym(h, c"xi_ios_clean".as_ptr()) } as usize;
        }
        images.push((header, img));
    }
    Ok(header)
}

/// Readies the image for a run, on the main thread: after a first run, its data goes back as loaded.
fn ready(header: usize) -> Result<(), String> {
    let mut images = IMAGES.lock().map_err(|e| e.to_string())?;
    let img = &mut images.iter_mut().find(|(h, _)| *h == header).ok_or("The game library was not noted.")?.1;
    if img.ran {
        let clean = img.clean != 0 && unsafe { std::mem::transmute::<usize, unsafe extern "C" fn() -> c_int>(img.clean)() } != 0;
        if img.data.is_none() || !clean {
            return Err("Close the app and open it again to play again.".into());
        }
        restore(img);
    }
    img.ran = true;
    Ok(())
}

/// Starts the game with `args` (after the app's own defaults) and `env` (its sign-in), returning at
/// once. It plays the app's library for the install's game build (library_for). The game runs on the
/// main thread; game-exited (its exit code) says when it
/// ended, and game-state an error before it started.
pub fn start(app: &AppHandle, game: &str, args: &[String], env: &[(String, String)], pol: Option<String>) -> Result<(), String> {
    if PLAYING.swap(true, Ordering::SeqCst) {
        return Err("The game is already starting.".into());
    }
    let begun = std::time::Instant::now();
    // argv[0] the app's own path, and the base registry (the game's defaults, gamepad map included)
    // from the launcher's resources: the game looks beside argv[0], where the app has none
    let exe = std::env::current_exe().map(|e| e.to_string_lossy().into_owned()).unwrap_or_else(|_| "XI on Anything".into());
    let mut all = vec![exe];
    let bundle = std::env::current_exe().ok().and_then(|e| e.parent().map(Path::to_path_buf));
    let regs = [bundle.map(|b| b.join("assets").join("ffxi.reg")), app.path().resource_dir().ok().map(|r| r.join("ffxi.reg"))];
    if let Some(reg) = regs.into_iter().flatten().find(|r| r.is_file()) {
        all.extend(["--reg".to_string(), reg.to_string_lossy().into_owned()]);
    }
    all.extend(args.iter().cloned());
    let env = env.to_vec();
    let app2 = app.clone();
    let game = game.to_string();
    std::thread::spawn(move || {
        // a game linked into the app itself (a developer's build) plays as it is
        let paths = if loaded() {
            Vec::new()
        } else {
            match library_for(&game) {
                Ok(lib) => vec![lib],
                Err(e) => return failed(&app2, e),
            }
        };
        let play = match play_fn(&paths).and_then(|p| note(p).map(|h| (p, h))) {
            Ok(p) => p,
            Err(e) => return failed(&app2, e),
        };
        crate::launch_log(&app2, &format!("ios: game library ready in {} ms", begun.elapsed().as_millis()));
        let (play, header) = play;
        let app3 = app2.clone();
        // from a run loop timer, not in tao's run_on_main_thread: the game runs for as long as it is
        // played, pumping the run loop, and tao panics at an event (a window losing focus) that comes
        // while one of its own callbacks is still running
        on_main(move || {
            // the hook after ready, which puts the library's data back as loaded
            if let Err(e) = ready(header).and_then(|_| pol.map_or(Ok(()), |account| pol_bridge(play, account))) {
                return failed(&app3, e);
            }
            crate::launch_log(&app3, &format!("ios: game started {} ms after Play", begun.elapsed().as_millis()));
            let _ = app3.emit("game-state", serde_json::json!({ "state": "playing", "message": "" }));
            for (k, v) in &env {
                std::env::set_var(k, v);
            }
            let owned: Vec<CString> = all.iter().filter_map(|a| CString::new(a.as_str()).ok()).collect();
            let mut argv: Vec<*mut c_char> = owned.iter().map(|c| c.as_ptr() as *mut c_char).collect();
            argv.push(std::ptr::null_mut());
            let code = unsafe { play((argv.len() - 1) as c_int, argv.as_mut_ptr()) };
            // the sign-in goes with the game
            for (k, _) in &env {
                std::env::remove_var(k);
            }
            PLAYING.store(false, Ordering::SeqCst);
            crate::launch_log(&app3, &format!("ios: game exited with code {code}"));
            let _ = app3.emit("game-exited", code);
        });
    });
    Ok(())
}

/// Set from Play until the game exits: a second Play meanwhile would start a second game.
static PLAYING: AtomicBool = AtomicBool::new(false);

fn failed(app: &AppHandle, message: String) {
    PLAYING.store(false, Ordering::SeqCst);
    crate::launch_log(app, &format!("ios: game did not start: {message}"));
    let _ = app.emit("game-state", serde_json::json!({ "state": "error", "message": message }));
}

/// The file of the library that holds `play`.
fn library_of(play: Play) -> Option<PathBuf> {
    let mut info: libc::Dl_info = unsafe { std::mem::zeroed() };
    if unsafe { libc::dladdr(play as *const libc::c_void, &mut info) } == 0 || info.dli_fname.is_null() {
        return None;
    }
    Some(PathBuf::from(unsafe { std::ffi::CStr::from_ptr(info.dli_fname) }.to_string_lossy().into_owned()))
}

type PolAnswer = unsafe extern "C" fn(*const c_char);

/// The account whose PlayOnline session answers the game's requests, and where the answers go.
static POL: std::sync::Mutex<Option<(String, PolAnswer)>> = std::sync::Mutex::new(None);

/// Connects the game's PlayOnline requests (--pol-status app, host64.c) to the provider's session
/// for `account`, as the desktop launcher does through host64's stdin and stdout.
fn pol_bridge(play: Play, account: String) -> Result<(), String> {
    let lib = library_of(play).ok_or("The game library is not loaded.")?;
    let c = CString::new(lib.to_string_lossy().as_bytes()).map_err(|e| e.to_string())?;
    let h = unsafe { libc::dlopen(c.as_ptr(), libc::RTLD_NOW | libc::RTLD_NOLOAD) };
    let sym = |n: &std::ffi::CStr| (!h.is_null()).then(|| unsafe { libc::dlsym(h, n.as_ptr()) }).filter(|p| !p.is_null());
    let (Some(set), Some(answer)) = (sym(c"xi_ios_pol"), sym(c"xi_ios_pol_answer")) else {
        return Err("This app's game can't sign in to PlayOnline.".into());
    };
    let set: unsafe extern "C" fn(Option<extern "C" fn(*const c_char)>) = unsafe { std::mem::transmute(set) };
    *POL.lock().unwrap() = Some((account, unsafe { std::mem::transmute::<*mut libc::c_void, PolAnswer>(answer) }));
    unsafe { set(Some(pol_line)) };
    Ok(())
}

/// One request from the game. The provider waits for PlayOnline, so not on the game's thread.
extern "C" fn pol_line(line: *const c_char) {
    let line = unsafe { std::ffi::CStr::from_ptr(line) }.to_string_lossy().into_owned();
    let Some((account, answer)) = POL.lock().unwrap().clone() else { return };
    std::thread::spawn(move || {
        let reply = crate::provider::call("play.line", serde_json::json!({ "account_id": account, "line": line }))
            .ok()
            .and_then(|v| v["reply"].as_str().map(str::to_string));
        if let Some(reply) = reply.and_then(|r| CString::new(r.trim_end()).ok()) {
            unsafe { answer(reply.as_ptr()) };
        }
    });
}

/// `f` on the main thread, from a one-shot timer on the main run loop, as SDL's own app starts its
/// main. Not from GCD's main queue: that queue is serial, so while the game ran in one of its blocks
/// nothing else queued there could run, UIKit's touch delivery included.
fn on_main(f: impl FnOnce() + Send + 'static) {
    use std::ffi::c_void;
    #[repr(C)]
    struct TimerContext {
        version: isize,
        info: *mut c_void,
        retain: *const c_void,
        release: *const c_void,
        copy_description: *const c_void,
    }
    extern "C" {
        static kCFRunLoopCommonModes: *const c_void;
        fn CFRunLoopGetMain() -> *mut c_void;
        fn CFAbsoluteTimeGetCurrent() -> f64;
        fn CFRunLoopTimerCreate(
            allocator: *const c_void,
            fire_date: f64,
            interval: f64,
            flags: usize,
            order: isize,
            callout: extern "C" fn(*mut c_void, *mut c_void),
            context: *mut TimerContext,
        ) -> *mut c_void;
        fn CFRunLoopAddTimer(rl: *mut c_void, timer: *mut c_void, mode: *const c_void);
        fn CFRunLoopWakeUp(rl: *mut c_void);
        fn CFRelease(cf: *const c_void);
    }
    extern "C" fn fire(_timer: *mut c_void, info: *mut c_void) {
        let f = unsafe { Box::from_raw(info as *mut Box<dyn FnOnce() + Send>) };
        f();
    }
    let boxed: Box<Box<dyn FnOnce() + Send>> = Box::new(Box::new(f));
    let mut ctx = TimerContext {
        version: 0,
        info: Box::into_raw(boxed) as *mut c_void,
        retain: std::ptr::null(),
        release: std::ptr::null(),
        copy_description: std::ptr::null(),
    };
    unsafe {
        let timer = CFRunLoopTimerCreate(std::ptr::null(), CFAbsoluteTimeGetCurrent(), 0.0, 0, 0, fire, &mut ctx);
        let main = CFRunLoopGetMain();
        CFRunLoopAddTimer(main, timer, kCFRunLoopCommonModes);
        CFRelease(timer);
        CFRunLoopWakeUp(main);
    }
}

// --- updates and notifications ---------------------------------------------------------------------

use std::sync::atomic::{AtomicBool, Ordering};
use std::sync::Mutex;

extern "C" {
    fn xi_notify_request();
    fn xi_notify(title: *const std::ffi::c_char, body: *const std::ffi::c_char);
}

/// Asks for permission to notify, once the player has started something long.
pub fn notify_request() {
    unsafe { xi_notify_request() };
}

/// A notification for work that ended while the app was away.
pub fn notify_done(title: &str, text: &str) {
    if let (Ok(t), Ok(b)) = (CString::new(title), CString::new(text)) {
        unsafe { xi_notify(t.as_ptr(), b.as_ptr()) };
    }
}

/// Held while an update at Play time runs: silent audio and the screen lock off keep iOS from
/// suspending the app once it is in the background.
static AWAKE: Mutex<Option<crate::Awake>> = Mutex::new(None);
static CHANGED: AtomicBool = AtomicBool::new(false);

/// The provider's `state` events: an update keeps the app running, then says when it is done.
pub fn game_state(p: &serde_json::Value) {
    let state = p["state"].as_str().unwrap_or_default();
    let message = p["message"].as_str().unwrap_or_default();
    let Ok(mut awake) = AWAKE.lock() else { return };
    if state == "updating" {
        if awake.is_none() {
            CHANGED.store(false, Ordering::SeqCst);
            notify_request();
            *awake = Some(crate::Awake::new());
        }
    } else if awake.take().is_some() {
        if state == "error" {
            notify_done("The update did not finish", message);
        } else if CHANGED.swap(false, Ordering::SeqCst) {
            notify_done("FINAL FANTASY XI update complete", "The game is ready to play.");
        }
    }
}

/// The provider's `update-progress`: files are being replaced.
pub fn update_progress(p: &serde_json::Value) {
    if p["to_update"].as_u64().unwrap_or(0) > 0 {
        CHANGED.store(true, Ordering::SeqCst);
    }
}
