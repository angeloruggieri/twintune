//! Twintune for Windows and Linux. The state lives here; the pages in ../ui draw it and send
//! what the user does. SPDX-License-Identifier: MIT
#![cfg_attr(not(debug_assertions), windows_subsystem = "windows")]

mod engine;
mod files;
mod media;
mod model;
mod player;
mod support;

// The engine needs SQLite: this links the bundled copy.
use libsqlite3_sys as _;

use engine::Engine;
use files::Past;
use model::{pair_key, Match, Model, PairKey, Song, Spot};
use player::Player;
use serde::{Deserialize, Serialize};
use serde_json::{json, Value};
use std::collections::{BTreeSet, HashMap};
use std::sync::{Arc, Mutex, MutexGuard};
use std::time::{Instant, SystemTime, UNIX_EPOCH};
use support::{l, Folder, Settings, TimeLeft};
use tauri::{AppHandle, Emitter, Manager, State};

#[derive(Default)]
struct Scan {
    running: bool,
    stopping: bool,
    id: u64,
    stage: i32,
    done: i64,
    total: i64,
    cached: Option<i64>,
    file: String,
}

#[derive(Default)]
struct Playing {
    song: Option<usize>,
    /// The pair being compared: the player can switch between the two.
    compared: Option<Spot>,
    /// Seconds, from the first song of the pair to the second.
    corrections: HashMap<PairKey, f64>,
    decoded: Vec<(usize, Arc<Vec<i16>>)>,
    preparing: bool,
    request: u64,
}

struct Data {
    model: Model,
    scan: Scan,
    play: Playing,
    history: Vec<Past>,
    /// Batches that Undo can bring back.
    undo: Vec<String>,
    status: String,
    version: u64,
    songs_version: u64,
    counts: HashMap<String, usize>,
}

struct App {
    data: Mutex<Data>,
    engine: Engine,
    player: Mutex<Player>,
}

impl App {
    fn data(&self) -> MutexGuard<'_, Data> {
        self.data.lock().unwrap_or_else(|e| e.into_inner())
    }
    fn player(&self) -> MutexGuard<'_, Player> {
        self.player.lock().unwrap_or_else(|e| e.into_inner())
    }
}

fn now() -> u64 {
    SystemTime::now().duration_since(UNIX_EPOCH).map(|d| d.as_nanos() as u64).unwrap_or(0)
}

fn changed(app: &AppHandle, data: &mut Data) {
    data.version += 1;
    let _ = app.emit("changed", data.version);
}

fn save_settings(data: &Data) {
    let _ = support::save_json(&support::data_dir().join("settings.json"), &data.model.settings);
}

fn save_history(data: &Data) -> Result<(), String> {
    support::save_json(&support::data_dir().join("history.json"), &data.history)
        .map_err(|e| l!("The history could not be saved: ", "Impossibile salvare la cronologia: ") + &e.to_string())
}

/// A question to show before something is done.
#[derive(Serialize)]
struct Ask {
    title: String,
    text: String,
    buttons: Vec<String>,
    danger: bool,
}

fn ask(title: String, text: String, buttons: [String; 2], danger: bool) -> Value {
    json!({ "ask": Ask { title, text, buttons: buttons.into(), danger } })
}

fn alert(title: String, text: String) -> Value {
    json!({ "alert": { "title": title, "text": text } })
}

fn cancel_label() -> String {
    l!("Cancel", "Annulla")
}

// MARK: view

#[tauri::command(async)]
fn view(app: State<Arc<App>>, songs_version: Option<u64>) -> Value {
    let d = app.data();
    let m = &d.model;
    let folders: Vec<Value> = m
        .settings
        .folders
        .iter()
        .map(|f| json!({ "path": f.path, "group": f.group, "there": std::path::Path::new(&f.path).is_dir(), "count": d.counts.get(&f.path).copied().unwrap_or(0) }))
        .collect();
    let cache = (!d.scan.running).then(|| {
        let (songs, bytes, pairs) = (app.engine.cache_count(), app.engine.cache_bytes(), app.engine.ignore_count());
        let size = support::size(bytes);
        l!(format!("{songs} songs, {size} – {pairs} ignored pairs"), format!("{songs} brani, {size} – {pairs} coppie ignorate"))
    });
    json!({
        "it": support::italian(),
        "version": d.version,
        "songsVersion": d.songs_version,
        "songs": (songs_version != Some(d.songs_version)).then_some(&m.songs),
        "groups": m.groups,
        "listed": m.listed(),
        "marks": m.marks,
        "gone": m.gone,
        "selected": m.selected,
        "pairCounts": m.pair_counts,
        "page": m.page,
        "folder": m.folder,
        "filter": m.filter,
        "settings": m.settings,
        "folders": folders,
        "running": d.scan.running,
        "scan": d.scan.id,
        "hasDuplicates": m.has_duplicates,
        "analysed": m.analysed,
        "unsorted": m.unsorted,
        "status": d.status,
        "markedSize": m.marked_size(),
        "ignored": m.ignored.len(),
        "cacheInfo": cache,
        "dataDir": support::data_dir(),
        "cores": std::thread::available_parallelism().map(|n| n.get()).unwrap_or(1),
        "ffmpeg": player::find_ffmpeg().is_some(),
        "history": d.history.len(),
    })
}

// MARK: scanning

struct Feed {
    app: AppHandle,
    shared: Arc<App>,
    id: u64,
    duplicates: bool,
}

fn count_folders(d: &mut Data) {
    d.counts = d
        .model
        .settings
        .folders
        .iter()
        .map(|f| (f.path.clone(), d.model.songs.iter().filter(|s| s.ready && s.inside(&f.path)).count()))
        .collect();
}

impl engine::Listener for Feed {
    fn progress(&self, stage: i32, done: i64, total: i64, file: String) {
        let mut d = self.shared.data();
        let s = &mut d.scan;
        if stage == 1 && s.cached.is_none() {
            s.cached = Some(done);
        }
        if stage > s.stage || done >= s.done {
            (s.stage, s.done, s.total, s.file) = (stage, done, total, file);
        }
    }
    fn partial(&self, songs: Vec<Song>, matches: Vec<Match>) {
        let mut d = self.shared.data();
        if d.scan.running && d.scan.id == self.id {
            d.model.receive(songs, matches, self.duplicates, false);
            count_folders(&mut d);
            d.songs_version += 1;
            changed(&self.app, &mut d);
        }
    }
}

/// Sends the progress of the running scan a few times a second.
fn report(app: AppHandle, shared: Arc<App>, id: u64) {
    let started = Instant::now();
    let mut left = TimeLeft::default();
    loop {
        std::thread::sleep(std::time::Duration::from_millis(100));
        let d = shared.data();
        if !d.scan.running || d.scan.id != id {
            return;
        }
        let s = &d.scan;
        let (mut line, mut remaining, mut current, mut fraction) = (l!("Listing files…", "Elenco dei file…"), String::new(), String::new(), 0.0);
        if s.stopping {
            line = l!("Stopping…", "Interruzione…");
        } else if s.stage == 1 {
            let known = s.cached.unwrap_or(0);
            let new = s.total - known;
            line = l!(format!("{} of {} songs", s.done, s.total), format!("{} di {} brani", s.done, s.total));
            current = std::path::Path::new(&s.file).file_name().map(|f| f.to_string_lossy().into_owned()).unwrap_or_default();
            if new > 0 {
                fraction = 0.95 * (s.done - known) as f64 / new as f64;
                left.update(s.done, known, s.total, started.elapsed().as_secs_f64());
                remaining = left.text();
            }
        } else if s.stage > 1 {
            line = l!("Final comparison…", "Confronto finale…");
            fraction = 0.95 + 0.05 * s.done as f64 / 1000.0;
            remaining = l!("A few seconds left", "Pochi secondi rimasti");
        }
        drop(d);
        let _ = app.emit("progress", json!({ "line": line, "remaining": remaining, "current": current, "fraction": fraction }));
    }
}

fn start(app: &AppHandle, shared: &Arc<App>, duplicates: bool, force: bool) -> Value {
    let mut d = shared.data();
    if d.scan.running {
        return Value::Null;
    }
    let s = d.model.settings.clone();
    let present: Vec<Folder> = s.folders.iter().filter(|f| std::path::Path::new(&f.path).is_dir()).cloned().collect();
    if present.is_empty() {
        let text = if s.folders.is_empty() {
            l!("Add at least one music folder.", "Aggiungi almeno una cartella di musica.")
        } else {
            l!("Folders not reachable. Check that the disk is connected.", "Cartelle non raggiungibili. Verifica che il disco sia collegato.")
        };
        return alert(l!("No folder to scan", "Nessuna cartella da analizzare"), text);
    }
    player::refresh_path();
    if player::find_ffmpeg().is_none() {
        let how = if cfg!(windows) { "winget install ffmpeg" } else { "sudo apt install ffmpeg" };
        return alert(
            l!("ffmpeg is needed", "Serve ffmpeg"),
            l!(format!("Twintune reads the songs with ffmpeg. Install it with “{how}”, then search again."), format!("Twintune legge i brani con ffmpeg. Installalo con “{how}”, poi ripeti la ricerca.")),
        );
    }
    if duplicates && !s.use_precise && !s.use_content && !s.use_tags {
        let mut v = alert(l!("Enable at least one comparison method", "Attiva almeno un metodo di confronto"), String::new());
        v["open"] = json!("settings");
        return v;
    }
    if !d.model.marks.is_empty() && !force {
        let n = support::files(d.model.marks.len());
        return ask(
            l!("Search again?", "Ripetere la ricerca?"),
            l!(format!("The marks on {n} will be removed."), format!("I segni su {n} andranno persi.")),
            [l!("Search Again", "Ripeti"), cancel_label()],
            false,
        );
    }
    stop_playing(app, shared, &mut d);
    let id = d.scan.id + 1;
    d.scan = Scan { running: true, id, ..Scan::default() };
    d.model.clear();
    if !duplicates && d.model.is_duplicates() {
        d.model.page = "analysis".into();
    }
    d.status.clear();
    d.counts.clear();
    d.play.corrections.clear();
    d.songs_version += 1;
    changed(app, &mut d);
    drop(d);

    let mut o = Engine::default_options();
    o.use_precise = s.use_precise as i32;
    o.use_content = s.use_content as i32;
    o.use_tags = s.use_tags as i32;
    o.use_duration = s.use_duration as i32;
    o.use_speed = (s.use_speed && (s.use_precise || s.use_content)) as i32;
    (o.precise, o.content, o.tags, o.duration_pct, o.threads) = (s.precise as f32, s.content as f32, s.tags as f32, s.duration as f32, s.threads);
    let roots: Vec<(String, i32)> = present.iter().map(|f| (f.path.clone(), f.group)).collect();
    let missing = s.folders.len() - present.len();

    let (a, sh) = (app.clone(), shared.clone());
    std::thread::spawn(move || report(a, sh, id));
    let feed = Feed { app: app.clone(), shared: shared.clone(), id, duplicates };
    std::thread::spawn(move || {
        let result = feed.shared.engine.scan(&roots, &o, duplicates, &feed);
        let mut d = feed.shared.data();
        d.scan.running = false;
        let stopped = result.is_none();
        // When stopped, what was already found stays on screen and can be used.
        if let Some((songs, matches)) = result {
            d.model.receive(songs, matches, duplicates, true);
            count_folders(&mut d);
            d.songs_version += 1;
        }
        let errors = d.model.songs.iter().filter(|s| !s.error.is_empty()).count();
        let mut parts = vec![];
        if stopped {
            let (n, total) = (d.model.analysed, d.model.songs.len());
            parts.push(l!(format!("Stopped at {n} of {total}"), format!("Interrotto a {n} di {total}")));
        }
        if errors > 0 {
            parts.push(l!(format!("{errors} unreadable"), if errors == 1 { "1 illeggibile".into() } else { format!("{errors} illeggibili") }));
        }
        if missing > 0 {
            parts.push(l!(format!("{missing} folders not reachable"), if missing == 1 { "1 cartella non raggiungibile".into() } else { format!("{missing} cartelle non raggiungibili") }));
        }
        d.status = parts.join(" · ");
        changed(&feed.app, &mut d);
        if let Some(w) = feed.app.get_webview_window("main") {
            if !w.is_focused().unwrap_or(true) {
                let _ = w.request_user_attention(Some(tauri::UserAttentionType::Informational));
            }
        }
    });
    Value::Null
}

// MARK: files

/// Asks before files are moved away, saying what would be lost.
fn confirm_files(d: &Data, list: &[usize], verb: String, place: String) -> Value {
    let m = &d.model;
    let mut text = place;
    if m.has_duplicates {
        let lost: Vec<usize> = m.without_counterpart().into_iter().filter(|s| list.contains(s)).collect();
        if !lost.is_empty() {
            let n = lost.len();
            text += &l!(format!("\n\nNo other copy would be left for {n} of them:\n"), format!("\n\nPer {n} di questi non resterebbe nessun'altra copia:\n"));
            text += &lost.iter().take(5).map(|&i| format!("• {}", m.songs[i].name)).collect::<Vec<_>>().join("\n");
        }
    }
    if !m.filter.is_empty() {
        let shown: BTreeSet<usize> = if m.is_duplicates() { m.spots().iter().map(|s| s.song).collect() } else { m.listed().into_iter().collect() };
        let hidden = list.iter().filter(|s| !shown.contains(s)).count();
        if hidden > 0 {
            let f = &m.filter;
            text += &l!(format!("\n\n{hidden} of them are hidden by the filter “{f}”."), format!("\n\nDi questi, {hidden} sono nascosti dal filtro “{f}”."));
        }
    }
    let size = support::size(list.iter().map(|&i| m.songs[i].size).sum());
    let n = support::files(list.len());
    let mut v = ask(format!("{verb}: {n} ({size})?"), text, [verb, cancel_label()], true);
    v["list"] = json!(list);
    v
}

/// Moves the files to `dir`, or to the Trash when `dir` is None.
fn take_away(app: &AppHandle, shared: &Arc<App>, list: &[usize], dir: Option<String>) -> Value {
    let mut d = shared.data();
    stop_playing(app, shared, &mut d);
    let trash = dir.is_none();
    let verb = if trash { l!("Moved to the Trash", "Spostati nel Cestino") } else { l!("Moved", "Spostati") };
    let batch = now().to_string();
    let (mut past, mut problems, mut done) = (Vec::new(), Vec::new(), 0);
    if let Some(dir) = &dir {
        d.model.settings.move_folder = dir.clone();
        save_settings(&d);
    }
    for &i in list {
        let Some(s) = d.model.songs.get(i).cloned() else { continue };
        // The analysis must still describe the file about to be touched.
        let same = if d.model.edited.contains(&i) { std::path::Path::new(&s.path).exists() } else { Engine::unchanged(&s.path, s.size, s.mtime) };
        if !same || d.model.gone.contains(&i) {
            problems.push(s.name.clone() + &l!(": changed or missing since the scan", ": modificato o assente dopo la scansione"));
            continue;
        }
        let result = match &dir {
            None => files::to_trash(&s.path),
            Some(dir) => {
                let from = std::path::Path::new(&s.path);
                let to = files::free_name(std::path::Path::new(dir), from);
                files::move_file(from, &to).map_err(|e| e.to_string()).map(|_| {
                    let to = to.to_string_lossy().into_owned();
                    shared.engine.file_moved(&s.path, &to);
                    to
                })
            }
        };
        match result {
            Ok(to) => {
                past.push(Past { id: format!("{batch}-{i}"), batch: batch.clone(), date: (now() / 1_000_000_000) as i64, trash, from: s.path.clone(), to, size: s.size });
                d.model.gone.insert(i);
                d.model.marks.remove(&i);
                done += 1;
            }
            Err(e) => problems.push(format!("{}: {e}", s.name)),
        }
    }
    let mut saved = Ok(());
    if !past.is_empty() {
        files::identify(&mut past);
        d.undo.push(batch);
        past.append(&mut d.history);
        past.truncate(20000);
        d.history = past;
        saved = save_history(&d);
    }
    d.model.rebuild(false);
    d.status = format!("{verb}: {}", support::files(done));
    changed(app, &mut d);
    if let Err(e) = saved {
        return alert(e, String::new());
    }
    if problems.is_empty() {
        return Value::Null;
    }
    let n = problems.len();
    problems.truncate(12);
    alert(l!(format!("{n} files were left in place"), format!("{n} file non sono stati toccati")), problems.join("\n"))
}

fn restore(app: &AppHandle, shared: &Arc<App>, ids: &[String]) -> Value {
    let mut d = shared.data();
    let list: Vec<Past> = d.history.iter().filter(|p| ids.contains(&p.id)).cloned().collect();
    if list.is_empty() {
        d.status = l!("Already restored", "Già ripristinati");
        changed(app, &mut d);
        return Value::Null;
    }
    let items = if list.iter().any(|p| p.trash) { files::trash_items() } else { vec![] };
    let (mut back, mut problems) = (Vec::new(), Vec::new());
    for p in &list {
        match files::restore(p, &items) {
            Ok(()) => {
                if !p.trash {
                    shared.engine.file_moved(&p.to, &p.from);
                }
                back.push((p.id.clone(), p.from.clone()));
            }
            Err(e) => problems.push(e),
        }
    }
    let songs = &d.model.songs;
    let returned: Vec<usize> = d.model.gone.iter().copied().filter(|&i| back.iter().any(|b| b.1 == songs[i].path)).collect();
    for i in returned {
        d.model.gone.remove(&i);
    }
    d.history.retain(|p| !back.iter().any(|b| b.0 == p.id));
    let saved = save_history(&d);
    d.model.rebuild(false);
    d.status = l!("Restored: ", "Ripristinati: ") + &support::files(back.len());
    changed(app, &mut d);
    if let Err(e) = saved {
        return alert(e, String::new());
    }
    if problems.is_empty() {
        return Value::Null;
    }
    let n = problems.len();
    problems.truncate(12);
    alert(
        l!(format!("{n} files were not restored"), if n == 1 { "1 file non è stato ripristinato".into() } else { format!("{n} file non sono stati ripristinati") }),
        problems.join("\n"),
    )
}

// MARK: player

fn stop_playing(app: &AppHandle, shared: &App, d: &mut Data) {
    shared.player().stop();
    d.play.song = None;
    d.play.compared = None;
    d.play.preparing = false;
    d.play.decoded.clear();
    d.play.request += 1;
    let _ = app.emit("player", json!(null));
}

fn player_state(shared: &App, d: &Data) -> Value {
    let Some(i) = d.play.song.filter(|&i| i < d.model.songs.len()) else { return Value::Null };
    let p = shared.player();
    json!({
        "song": i,
        "compared": d.play.compared,
        "time": p.time(),
        "duration": p.duration(),
        "paused": p.paused,
        "preparing": d.play.preparing,
    })
}

/// Decodes outside the lock and keeps the two songs being compared.
fn samples(shared: &App, i: usize) -> Option<Arc<Vec<i16>>> {
    let path = {
        let d = shared.data();
        if let Some(c) = d.play.decoded.iter().find(|c| c.0 == i) {
            return Some(c.1.clone());
        }
        d.model.songs.get(i)?.path.clone()
    };
    let data = Arc::new(player::decode(&path)?);
    let mut d = shared.data();
    d.play.decoded.truncate(1);
    d.play.decoded.insert(0, (i, data.clone()));
    Some(data)
}

/// The louder of the two songs being compared is turned down: otherwise it always seems the better one.
fn volume(d: &Data, now: usize) -> f32 {
    let Some(c) = d.play.compared else { return 1.0 };
    let other = if now == c.song { c.reference as usize } else { c.song };
    let (mine, theirs) = (d.model.songs[now].abs_mean, d.model.songs.get(other).map(|s| s.abs_mean).unwrap_or(0.0));
    if mine > 0.0 && theirs > 0.0 {
        (theirs / mine).clamp(0.1, 1.0)
    } else {
        1.0
    }
}

/// Plays song `i`; `second` says where to start, given where the song playing now is.
fn open(app: &AppHandle, shared: &App, i: usize, compared: Option<Spot>, second: impl FnOnce(Option<(usize, f64)>) -> f64) -> Value {
    let (request, scan, name) = {
        let mut d = shared.data();
        let Some(s) = d.model.songs.get(i) else { return Value::Null };
        let name = s.name.clone();
        d.play.request += 1;
        d.play.preparing = true;
        (d.play.request, d.scan.id, name)
    };
    let data = samples(shared, i);
    let mut d = shared.data();
    if d.play.request != request || d.scan.id != scan {
        return Value::Null;
    }
    d.play.preparing = false;
    let Some(data) = data else {
        return alert(l!("Cannot play this file", "Impossibile riprodurre questo file"), name);
    };
    let at = second(d.play.song.map(|s| (s, shared.player().time())));
    d.play.compared = compared;
    d.play.song = Some(i);
    let volume = volume(&d, i);
    if !shared.player().play(data, volume, at) {
        stop_playing(app, shared, &mut d);
        return alert(l!("No audio device", "Nessun dispositivo audio"), name);
    }
    let _ = app.emit("player", player_state(shared, &d));
    Value::Null
}

/// Same moment of the other song of the pair, at the same volume.
fn switch_song(app: &AppHandle, shared: &App) -> Value {
    let (compared, now, m, time, correction) = {
        let d = shared.data();
        let (Some(c), Some(now)) = (d.play.compared, d.play.song) else { return Value::Null };
        if d.play.preparing {
            return Value::Null;
        }
        let other = if now == c.song { c.reference as usize } else { c.song };
        let key = pair_key(now, other);
        let m = d.model.matches.iter().find(|m| m.key() == key).copied();
        (c, now, m, shared.player().time(), d.play.corrections.get(&key).copied().unwrap_or(0.0))
    };
    let other = if now == compared.song { compared.reference as usize } else { compared.song };
    let Some(m) = m.filter(Match::aligned) else { return open(app, shared, other, Some(compared), |p| p.map_or(0.0, |p| p.1)) };
    if m.varied() {
        return open(app, shared, other, Some(compared), move |p| m.moment(p.map_or(time, |p| p.1), now));
    }
    let sign = if now < other { 1.0 } else { -1.0 };
    // The song keeps playing while the exact moment is found.
    let (mine, theirs) = (samples(shared, now), samples(shared, other));
    let fine = match (mine, theirs) {
        (Some(a), Some(b)) => player::refine(&a, time, &b, m.moment(time, now)),
        _ => None,
    };
    let fix = match fine {
        Some(f) => {
            shared.data().play.corrections.insert(pair_key(now, other), f * sign);
            f
        }
        None => correction * sign,
    };
    open(app, shared, other, Some(compared), move |p| m.moment(p.map_or(time, |p| p.1), now) + fix)
}

fn play(app: &AppHandle, shared: &App, song: usize, reference: i64) -> Value {
    let compared = (reference >= 0 && reference as usize != song).then_some(Spot { reference, song });
    open(app, shared, song, compared, |_| 0.0)
}

/// Space: listens to the selection, and switches between song and reference.
fn play_selection(app: &AppHandle, shared: &App) -> Value {
    let (selected, playing, compared) = {
        let d = shared.data();
        let one = (d.model.selected.len() == 1).then(|| *d.model.selected.iter().next().unwrap());
        (one, d.play.song, d.play.compared)
    };
    match selected {
        Some(s) if compared.is_some() && (compared == Some(s) || playing == Some(s.song)) => switch_song(app, shared),
        Some(s) if playing != Some(s.song) => play(app, shared, s.song, s.reference),
        _ => {
            if playing.is_some() {
                shared.player().toggle();
            }
            Value::Null
        }
    }
}

// MARK: actions

#[derive(Deserialize)]
#[serde(tag = "type", rename_all = "camelCase", rename_all_fields = "camelCase")]
enum Action {
    Page { page: String, folder: Option<String> },
    Select { spots: Vec<Spot> },
    Filter { text: String },
    Settings { settings: Box<Settings> },
    AddFolders { paths: Vec<String> },
    RemoveFolder { path: String },
    FolderGroup { path: String, group: i32 },
    ResetSettings,
    Start { duplicates: bool, force: bool },
    Stop,
    Resort,
    Mark { songs: Vec<usize>, on: bool },
    Toggle { songs: Vec<usize> },
    UnmarkAll,
    Invert { songs: Vec<usize> },
    Automark,
    Reference { song: usize, old: usize },
    Ignore { pairs: Vec<(usize, usize)> },
    PlanTrash,
    PlanMove { dir: String },
    Trash { list: Vec<usize> },
    Move { list: Vec<usize>, dir: String },
    Restore { ids: Vec<String> },
    Undo,
    ClearHistory,
    Export { path: String, rows: Vec<(usize, Spot)> },
    WriteTags { song: usize, scan: u64, values: Vec<String> },
    PruneCache,
    ClearCache,
    ForgetIgnored,
    Play { song: usize, reference: i64 },
    PlaySelection,
    TogglePlay,
    Seek { fraction: f64 },
    Switch,
    StopPlaying,
}

#[tauri::command(async)]
fn act(app: AppHandle, shared: State<Arc<App>>, action: Action) -> Value {
    let shared: &Arc<App> = &shared;
    use Action::*;
    match action {
        Start { duplicates, force } => return start(&app, shared, duplicates, force),
        Trash { list } => return take_away(&app, shared, &list, None),
        Move { list, dir } => return take_away(&app, shared, &list, Some(dir)),
        Restore { ids } => return restore(&app, shared, &ids),
        Undo => {
            let ids = {
                let mut d = shared.data();
                let Some(batch) = d.undo.pop() else { return Value::Null };
                d.history.iter().filter(|p| p.batch == batch).map(|p| p.id.clone()).collect::<Vec<_>>()
            };
            return restore(&app, shared, &ids);
        }
        Play { song, reference } => return play(&app, shared, song, reference),
        PlaySelection => return play_selection(&app, shared),
        Switch => return switch_song(&app, shared),
        TogglePlay => {
            shared.player().toggle();
            return Value::Null;
        }
        Seek { fraction } => {
            shared.player().seek(fraction);
            return Value::Null;
        }
        _ => {}
    }
    let mut d = shared.data();
    match action {
        Page { page, folder } => {
            let folder = folder.unwrap_or_default();
            if d.model.page != page || d.model.folder != folder {
                d.model.page = page;
                d.model.folder = folder;
                d.model.selected.clear();
            }
        }
        // The interface draws the selection by itself: no need to send everything back.
        Select { spots } => {
            d.model.selected = spots.into_iter().collect();
            return Value::Null;
        }
        Filter { text } => {
            d.model.filter = text;
            d.model.rebuild(false);
        }
        Settings { settings } => {
            let order = d.model.settings.group_sort != settings.group_sort;
            d.model.settings = *settings;
            if order {
                d.model.rebuild(true);
            }
            save_settings(&d);
        }
        AddFolders { paths } => {
            for p in paths {
                if std::path::Path::new(&p).is_dir() && !d.model.settings.folders.iter().any(|f| f.path == p) && !d.scan.running {
                    d.model.settings.folders.push(Folder { path: p, group: 0 });
                }
            }
            save_settings(&d);
        }
        RemoveFolder { path } => {
            if !d.scan.running {
                if d.model.page == "folder" && d.model.folder == path {
                    d.model.page = "duplicates".into();
                }
                d.model.settings.folders.retain(|f| f.path != path);
                save_settings(&d);
            }
        }
        FolderGroup { path, group } => {
            if let Some(f) = d.model.settings.folders.iter_mut().find(|f| f.path == path) {
                f.group = group;
            }
            save_settings(&d);
        }
        ResetSettings => {
            let old = std::mem::take(&mut d.model.settings);
            d.model.settings.folders = old.folders;
            d.model.settings.window = old.window;
            d.model.rebuild(true);
            save_settings(&d);
        }
        Stop => {
            if d.scan.running {
                d.scan.stopping = true;
                shared.engine.cancel();
            }
        }
        Resort => d.model.rebuild(true),
        Mark { songs, on } => d.model.mark(&songs, on),
        Toggle { songs } => d.model.toggle(&songs),
        UnmarkAll => {
            d.model.marks.clear();
            d.model.rebuild(false);
        }
        Invert { songs } => d.model.invert(&songs),
        Automark => {
            if d.model.songs.is_empty() {
                return Value::Null;
            }
            let s = d.model.settings.clone();
            let limit = |on: bool, v: f64| if on { v as f32 } else { -1.0 };
            let limits = [
                limit(s.auto_use_content && s.use_content, s.auto_content),
                limit(s.auto_use_precise && s.use_precise, s.auto_precise),
                limit(s.auto_use_tags, s.auto_tags),
            ];
            let skip: Vec<u8> = (0..d.model.songs.len()).map(|i| d.model.gone.contains(&i) as u8).collect();
            let marks = shared.engine.automark(limits, &s.auto_folders, &s.auto_formats, &s.auto_priorities, &skip);
            d.model.marks = (0..marks.len()).filter(|&i| marks[i] == 1 && !d.model.gone.contains(&i)).collect();
            // The engine does not know about pairs ignored after the scan: keep only marks that still
            // have an unmarked counterpart.
            for i in d.model.without_counterpart() {
                d.model.marks.remove(&i);
            }
            d.status = if d.model.marks.is_empty() { l!("No file to mark with these criteria", "Nessun file da segnare con questi criteri") } else { String::new() };
            d.model.rebuild(false);
        }
        Reference { song, old } => {
            d.model.make_reference(song, old);
            let _ = app.emit("scroll", Spot { reference: song as i64, song });
        }
        Ignore { pairs } => {
            for (a, b) in pairs {
                if let (Some(x), Some(y)) = (d.model.songs.get(a).map(|s| s.id), d.model.songs.get(b).map(|s| s.id)) {
                    shared.engine.ignore(x, y);
                    d.model.ignored.insert(pair_key(a, b));
                }
            }
            d.model.rebuild(false);
        }
        PlanTrash => {
            let list: Vec<usize> = d.model.marks.iter().copied().collect();
            if list.is_empty() {
                return Value::Null;
            }
            let place = l!("Files can be restored from the History window.", "I file si possono ripristinare dalla Cronologia.");
            return confirm_files(&d, &list, l!("Move to Trash", "Sposta nel Cestino"), place);
        }
        PlanMove { dir } => {
            let list: Vec<usize> = d.model.marks.iter().copied().collect();
            if list.is_empty() {
                return Value::Null;
            }
            let place = l!("Destination: ", "Destinazione: ") + &dir;
            return confirm_files(&d, &list, l!("Move", "Sposta"), place);
        }
        ClearHistory => {
            d.history.clear();
            d.undo.clear();
            if let Err(e) = save_history(&d) {
                return alert(e, String::new());
            }
        }
        Export { path, rows } => {
            let rows: Vec<(usize, Spot)> = rows.into_iter().filter(|r| r.1.song < d.model.songs.len()).collect();
            if let Err(e) = std::fs::write(&path, files::csv(&d.model, &rows, files::utc)) {
                return alert(l!("Export failed", "Esportazione non riuscita"), e.to_string());
            }
            return Value::Null;
        }
        WriteTags { song, scan, values } => {
            if scan != d.scan.id || song >= d.model.songs.len() || values.len() != 7 {
                return json!({ "error": l!("The list has changed. Close this window.", "L'elenco è cambiato. Chiudi questa finestra.") });
            }
            let (id, path) = (d.model.songs[song].id, d.model.songs[song].path.clone());
            if let Err(e) = shared.engine.write_tags(id, &path, &values) {
                return json!({ "error": e });
            }
            let s = &mut d.model.songs[song];
            let [artist, title, album, year, track, genre, comment]: [String; 7] = values.try_into().unwrap();
            (s.artist, s.title, s.album, s.year, s.track, s.genre, s.comment) = (artist, title, album, year, track, genre, comment);
            d.model.edited.insert(song);
            d.model.rebuild(false);
            d.songs_version += 1;
        }
        PruneCache => {
            if d.scan.running {
                return Value::Null;
            }
            let n = shared.engine.prune_cache();
            changed(&app, &mut d);
            return json!({ "message": if n == 1 { l!("1 removed", "1 rimosso") } else { l!(format!("{n} removed"), format!("{n} rimossi")) } });
        }
        ClearCache => {
            if !d.scan.running {
                shared.engine.clear_cache();
            }
        }
        ForgetIgnored => {
            if !d.scan.running {
                shared.engine.clear_ignores();
            }
        }
        StopPlaying => {
            stop_playing(&app, shared, &mut d);
            return Value::Null;
        }
        _ => unreachable!("handled above"),
    }
    changed(&app, &mut d);
    Value::Null
}

#[tauri::command(async)]
fn history(shared: State<Arc<App>>) -> Value {
    let list = shared.data().history.clone();
    let items = if list.iter().any(|p| p.trash) { files::trash_items() } else { vec![] };
    let ids: std::collections::HashSet<String> = items.iter().map(|i| i.id.to_string_lossy().into_owned()).collect();
    list.iter()
        .map(|p| {
            let lost = if p.trash { !ids.contains(&p.to) && (!p.to.is_empty() || files::in_trash(p, &items).is_none()) } else { !std::path::Path::new(&p.to).exists() };
            json!({ "id": p.id, "batch": p.batch, "date": p.date, "trash": p.trash, "from": p.from, "to": p.to, "size": p.size, "name": p.name(), "lost": lost })
        })
        .collect()
}

#[tauri::command(async)]
fn spectrogram(shared: State<Arc<App>>, song: usize, fft: i32, log: bool) -> Result<tauri::ipc::Response, String> {
    let path = shared.data().model.songs.get(song).map(|s| s.path.clone()).ok_or("?")?;
    media::spectrogram(&path, fft, log).map(tauri::ipc::Response::new)
}

/// Settings, history, tag editor and spectrogram have a window of their own, as on macOS.
#[tauri::command(async)]
fn open_window(app: AppHandle, kind: String, title: String, query: String, width: f64, height: f64) -> Result<(), String> {
    let single = kind == "settings" || kind == "history";
    let label = if single { kind.clone() } else { format!("{kind}-{}", now()) };
    if let Some(w) = app.get_webview_window(&label) {
        return w.set_focus().map_err(|e| e.to_string());
    }
    let url = format!("index.html?window={kind}{query}");
    let w = window(&app, &label, &url, &title, width, height).map_err(|e| e.to_string())?;
    if kind == "settings" {
        let _ = w.set_resizable(false);
    }
    Ok(())
}

fn window(app: &AppHandle, label: &str, url: &str, title: &str, width: f64, height: f64) -> tauri::Result<tauri::WebviewWindow> {
    // Our own title bar; the page draws the window buttons the way each system does.
    tauri::WebviewWindowBuilder::new(app, label, tauri::WebviewUrl::App(url.into()))
        .title(title)
        .inner_size(width, height)
        .initialization_script(format!("window.TWINTUNE_IT = {};", support::italian()))
        .decorations(false)
        .shadow(true)
        .center()
        .build()
}

fn main() {
    let dir = support::data_dir();
    let Some(_lock) = support::only_one(&dir) else { return };
    player::refresh_path();
    let load = |name: &str| std::fs::read(dir.join(name)).ok();
    let settings: Settings = load("settings.json").and_then(|d| serde_json::from_slice(&d).ok()).unwrap_or_default();
    let past: Vec<Past> = load("history.json").and_then(|d| serde_json::from_slice(&d).ok()).unwrap_or_default();
    let cache = dir.join("cache.db");

    tauri::Builder::default()
        .plugin(tauri_plugin_dialog::init())
        .plugin(tauri_plugin_opener::init())
        .register_asynchronous_uri_scheme_protocol("cover", |ctx, request, responder| {
            let shared = ctx.app_handle().state::<Arc<App>>().inner().clone();
            let index = request.uri().path().trim_start_matches('/').parse::<usize>().ok();
            media::cover(move || index.and_then(|i| shared.data().model.songs.get(i).map(|s| s.path.clone())), responder);
        })
        .invoke_handler(tauri::generate_handler![view, act, history, spectrogram, open_window])
        .setup(move |app| {
            let engine = Engine::open(&cache.to_string_lossy()).map_err(|e| {
                l!("Cannot open the cache", "Impossibile aprire la cache") + &format!(": {e}\n{}", cache.display())
            })?;
            let geometry = settings.window;
            let mut model = Model { settings, page: "duplicates".into(), ..Model::default() };
            let args: Vec<String> = std::env::args().collect();
            let demo = args.iter().position(|a| a == "--demo").and_then(|i| args.get(i + 1)).cloned();
            if let Some(d) = &demo {
                model.settings.folders = d.split(';').map(|p| Folder { path: p.into(), group: 0 }).collect();
            }
            let shared = Arc::new(App {
                data: Mutex::new(Data {
                    model,
                    scan: Scan::default(),
                    play: Playing::default(),
                    history: past,
                    undo: vec![],
                    status: String::new(),
                    version: 0,
                    songs_version: 0,
                    counts: HashMap::new(),
                }),
                engine,
                player: Mutex::new(Player::new()),
            });
            app.manage(shared.clone());

            let w = window(app.handle(), "main", "index.html", "Twintune", 1240.0, 740.0)?;
            w.set_min_size(Some(tauri::LogicalSize::new(980.0, 600.0)))?;
            if let Some((x, y, width, height)) = geometry {
                // Only when that part of the screen is still there.
                let visible = w.available_monitors()?.iter().any(|m| {
                    let (p, s) = (m.position(), m.size());
                    x + 300 > p.x && x < p.x + s.width as i32 - 300 && y >= p.y && y < p.y + s.height as i32 - 200
                });
                if visible {
                    w.set_size(tauri::PhysicalSize::new(width, height))?;
                    w.set_position(tauri::PhysicalPosition::new(x, y))?;
                }
            }

            let handle = app.handle().clone();
            let sh = shared.clone();
            std::thread::spawn(move || loop {
                std::thread::sleep(std::time::Duration::from_millis(200));
                if support::asked_to_show(&dir) {
                    if let Some(w) = handle.get_webview_window("main") {
                        let _ = w.unminimize();
                        let _ = w.set_focus();
                    }
                }
                let mut d = sh.data();
                if d.play.song.is_none() {
                    continue;
                }
                let done = {
                    let p = sh.player();
                    p.ended() && !p.paused && !d.play.preparing
                };
                if done {
                    stop_playing(&handle, &sh, &mut d);
                } else {
                    let _ = handle.emit("player", player_state(&sh, &d));
                }
            });
            if demo.is_some() {
                let handle = app.handle().clone();
                std::thread::spawn(move || start(&handle, &shared, true, true));
            }
            Ok(())
        })
        .on_window_event(|window, event| {
            if let tauri::WindowEvent::CloseRequested { .. } = event {
                if window.label() == "main" {
                    let shared = window.state::<Arc<App>>();
                    let mut d = shared.data();
                    if !window.is_maximized().unwrap_or(false) && !window.is_fullscreen().unwrap_or(false) {
                        if let (Ok(p), Ok(s)) = (window.outer_position(), window.inner_size()) {
                            d.model.settings.window = Some((p.x, p.y, s.width, s.height));
                        }
                    }
                    save_settings(&d);
                    shared.engine.cancel();
                    shared.player().stop();
                    drop(d);
                    window.app_handle().exit(0);
                }
            }
        })
        .run(tauri::generate_context!())
        .expect("Twintune could not start");
}
