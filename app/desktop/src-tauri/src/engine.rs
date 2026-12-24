//! Safe wrapper around the C API of the engine (core/include/twintune.h). SPDX-License-Identifier: MIT
use crate::model::{Match, Song};
use std::ffi::{c_char, c_void, CStr, CString};
use std::sync::Mutex;

#[repr(C)]
pub struct TtTrack {
    id: i64,
    size: i64,
    mtime: i64,
    path: *const c_char,
    format: *const c_char,
    error: *const c_char,
    artist: *const c_char,
    title: *const c_char,
    album: *const c_char,
    year: *const c_char,
    track: *const c_char,
    genre: *const c_char,
    comment: *const c_char,
    duration: f64,
    sample_rate: i32,
    channels: i32,
    bitrate: i32,
    bits: i32,
    clicks: i32,
    group: i32,
    origin: i32,
    clipping: f32,
    silence: f32,
    abs_mean: f32,
    abs_max: f32,
    max_freq: f32,
    rating: f32,
    lossless: u8,
    transcode: u8,
    ready: u8,
    spectrum: [u8; 48],
}

#[repr(C)]
pub struct TtPair {
    a: i32,
    b: i32,
    content: f32,
    precise: f32,
    tags: f32,
    speed: f32,
    offset: f32,
    repitched: i32,
}

#[repr(C)]
pub struct Options {
    pub use_content: i32,
    pub use_precise: i32,
    pub use_tags: i32,
    pub use_duration: i32,
    pub use_speed: i32,
    pub content: f32,
    pub precise: f32,
    pub tags: f32,
    pub duration_pct: f32,
    pub threads: i32,
}

#[repr(C)]
struct TtRoot {
    path: *const c_char,
    group: i32,
}

#[repr(C)]
struct TtAutomark {
    content: f32,
    precise: f32,
    tags: f32,
    folders: *const *const c_char,
    folder_count: i32,
    formats: *const *const c_char,
    format_count: i32,
    priorities: *const i32,
    priority_count: i32,
}

type ProgressFn = extern "C" fn(*mut c_void, i32, i64, i64, *const c_char);
type PartialFn = extern "C" fn(*mut c_void, *const TtTrack, i32, *const TtPair, i32);

enum Raw {}

extern "C" {
    fn tt_open(cache: *const c_char, error: *mut c_char, size: i32) -> *mut Raw;
    fn tt_close(e: *mut Raw);
    fn tt_default_options(o: *mut Options);
    fn tt_set_partial(e: *mut Raw, f: Option<PartialFn>, ctx: *mut c_void);
    fn tt_scan(e: *mut Raw, roots: *const TtRoot, n: i32, o: *const Options, p: ProgressFn, ctx: *mut c_void) -> i32;
    fn tt_analyse(e: *mut Raw, roots: *const TtRoot, n: i32, o: *const Options, p: ProgressFn, ctx: *mut c_void) -> i32;
    fn tt_cancel(e: *mut Raw);
    fn tt_track_count(e: *const Raw) -> i32;
    fn tt_tracks(e: *const Raw) -> *const TtTrack;
    fn tt_pair_count(e: *const Raw) -> i32;
    fn tt_pairs(e: *const Raw) -> *const TtPair;
    fn tt_ignore(e: *mut Raw, a: i64, b: i64);
    fn tt_ignore_count(e: *mut Raw) -> i64;
    fn tt_clear_ignores(e: *mut Raw);
    fn tt_cache_count(e: *mut Raw) -> i64;
    fn tt_cache_bytes(e: *mut Raw) -> i64;
    fn tt_clear_cache(e: *mut Raw);
    fn tt_prune_cache(e: *mut Raw) -> i64;
    fn tt_file_moved(e: *mut Raw, old: *const c_char, new: *const c_char);
    fn tt_unchanged(t: *const TtTrack) -> i32;
    fn tt_automark(e: *mut Raw, o: *const TtAutomark, skip: *const u8, marks: *mut u8, n: i32) -> i32;
    fn tt_write_tags(e: *mut Raw, id: i64, path: *const c_char, tags: *const *const c_char, error: *mut c_char, size: i32) -> i32;
    fn tt_spectrogram(path: *const c_char, fft: i32, width: i32, w: *mut i32, h: *mut i32, rate: *mut i32, duration: *mut f64, error: *mut c_char, size: i32) -> *mut f32;
    fn tt_free(p: *mut c_void);
}

fn text(p: *const c_char) -> String {
    if p.is_null() {
        String::new()
    } else {
        unsafe { CStr::from_ptr(p) }.to_string_lossy().into_owned()
    }
}

fn c(s: &str) -> CString {
    CString::new(s.replace('\0', "")).unwrap()
}

fn song(t: &TtTrack) -> Song {
    let path = text(t.path);
    let p = std::path::Path::new(&path);
    let part = |s: Option<&std::ffi::OsStr>| s.map(|x| x.to_string_lossy().into_owned()).unwrap_or_default();
    Song {
        id: t.id,
        name: part(p.file_name()),
        folder: p.parent().map(|x| x.to_string_lossy().into_owned()).unwrap_or_default(),
        ext: part(p.extension()).to_lowercase(),
        path,
        size: t.size,
        mtime: t.mtime,
        format: text(t.format),
        error: text(t.error),
        artist: text(t.artist),
        title: text(t.title),
        album: text(t.album),
        year: text(t.year),
        track: text(t.track),
        genre: text(t.genre),
        comment: text(t.comment),
        duration: t.duration,
        folder_group: t.group,
        sample_rate: t.sample_rate,
        channels: t.channels,
        bitrate: t.bitrate,
        bits: t.bits,
        clicks: t.clicks,
        origin: t.origin,
        clipping: t.clipping,
        silence: t.silence,
        abs_mean: t.abs_mean,
        abs_max: t.abs_max,
        max_freq: t.max_freq,
        rating: t.rating,
        transcode: t.transcode != 0,
        ready: t.ready != 0,
        spectrum: t.spectrum.to_vec(),
    }
}

fn pair(p: &TtPair, use_tags: bool) -> Match {
    Match {
        a: p.a as usize,
        b: p.b as usize,
        content: p.content,
        precise: p.precise,
        tags: p.tags,
        best: p.content.max(p.precise).max(if use_tags { p.tags } else { -1.0 }),
        speed: p.speed,
        offset: p.offset,
        repitched: p.repitched != 0,
    }
}

unsafe fn results(tracks: *const TtTrack, n: i32, pairs: *const TtPair, m: i32, use_tags: bool) -> (Vec<Song>, Vec<Match>) {
    let songs = (0..n.max(0) as usize).map(|i| song(&*tracks.add(i))).collect();
    let matches = (0..m.max(0) as usize).map(|i| pair(&*pairs.add(i), use_tags)).collect();
    (songs, matches)
}

/// What a running scan reports.
pub trait Listener: Sync {
    fn progress(&self, stage: i32, done: i64, total: i64, file: String);
    fn partial(&self, songs: Vec<Song>, matches: Vec<Match>);
}

struct Ctx<'a> {
    listener: &'a dyn Listener,
    use_tags: bool,
}

extern "C" fn on_progress(ctx: *mut c_void, stage: i32, done: i64, total: i64, file: *const c_char) {
    let ctx = unsafe { &*(ctx as *const Ctx) };
    ctx.listener.progress(stage, done, total, text(file));
}

extern "C" fn on_partial(ctx: *mut c_void, t: *const TtTrack, n: i32, p: *const TtPair, m: i32) {
    let ctx = unsafe { &*(ctx as *const Ctx) };
    let (songs, matches) = unsafe { results(t, n, p, m, ctx.use_tags) };
    ctx.listener.partial(songs, matches);
}

pub struct Engine {
    raw: *mut Raw,
    scanning: Mutex<()>,
}

// The header lists what may be called from other threads while a scan runs; the app sticks to that.
unsafe impl Send for Engine {}
unsafe impl Sync for Engine {}

impl Engine {
    pub fn open(cache: &str) -> Result<Engine, String> {
        let mut err = [0 as c_char; 512];
        let raw = unsafe { tt_open(c(cache).as_ptr(), err.as_mut_ptr(), 512) };
        if raw.is_null() {
            Err(text(err.as_ptr()))
        } else {
            Ok(Engine { raw, scanning: Mutex::new(()) })
        }
    }

    pub fn default_options() -> Options {
        let mut o = std::mem::MaybeUninit::<Options>::uninit();
        unsafe {
            tt_default_options(o.as_mut_ptr());
            o.assume_init()
        }
    }

    /// Returns the results, or None when the scan was cancelled.
    pub fn scan(&self, roots: &[(String, i32)], o: &Options, duplicates: bool, listener: &dyn Listener) -> Option<(Vec<Song>, Vec<Match>)> {
        let _one = self.scanning.lock().unwrap();
        let names: Vec<CString> = roots.iter().map(|r| c(&r.0)).collect();
        let list: Vec<TtRoot> = names.iter().zip(roots).map(|(n, r)| TtRoot { path: n.as_ptr(), group: r.1 }).collect();
        let ctx = Ctx { listener, use_tags: o.use_tags != 0 };
        let p = &ctx as *const Ctx as *mut c_void;
        unsafe {
            tt_set_partial(self.raw, Some(on_partial), p);
            let run = if duplicates { tt_scan } else { tt_analyse };
            let ok = run(self.raw, list.as_ptr(), list.len() as i32, o, on_progress, p);
            tt_set_partial(self.raw, None, std::ptr::null_mut());
            (ok != 0).then(|| results(tt_tracks(self.raw), tt_track_count(self.raw), tt_pairs(self.raw), tt_pair_count(self.raw), ctx.use_tags))
        }
    }

    pub fn cancel(&self) {
        unsafe { tt_cancel(self.raw) }
    }
    pub fn ignore(&self, a: i64, b: i64) {
        unsafe { tt_ignore(self.raw, a, b) }
    }
    pub fn ignore_count(&self) -> i64 {
        unsafe { tt_ignore_count(self.raw) }
    }
    pub fn clear_ignores(&self) {
        unsafe { tt_clear_ignores(self.raw) }
    }
    pub fn cache_count(&self) -> i64 {
        unsafe { tt_cache_count(self.raw) }
    }
    pub fn cache_bytes(&self) -> i64 {
        unsafe { tt_cache_bytes(self.raw) }
    }
    pub fn clear_cache(&self) {
        unsafe { tt_clear_cache(self.raw) }
    }
    pub fn prune_cache(&self) -> i64 {
        unsafe { tt_prune_cache(self.raw) }
    }
    pub fn file_moved(&self, old: &str, new: &str) {
        unsafe { tt_file_moved(self.raw, c(old).as_ptr(), c(new).as_ptr()) }
    }

    /// The file on disk is still the one that was analysed.
    pub fn unchanged(path: &str, size: i64, mtime: i64) -> bool {
        let path = c(path);
        // Only path, size and date are read.
        let mut t: TtTrack = unsafe { std::mem::zeroed() };
        t.path = path.as_ptr();
        t.size = size;
        t.mtime = mtime;
        unsafe { tt_unchanged(&t) != 0 }
    }

    /// `limits` are content, precise and tags; a negative one disables the method.
    pub fn automark(&self, limits: [f32; 3], folders: &[String], formats: &[String], priorities: &[i32], skip: &[u8]) -> Vec<u8> {
        let folders: Vec<CString> = folders.iter().map(|s| c(s)).collect();
        let formats: Vec<CString> = formats.iter().map(|s| c(s)).collect();
        let fp: Vec<*const c_char> = folders.iter().map(|s| s.as_ptr()).collect();
        let xp: Vec<*const c_char> = formats.iter().map(|s| s.as_ptr()).collect();
        let o = TtAutomark {
            content: limits[0],
            precise: limits[1],
            tags: limits[2],
            folders: fp.as_ptr(),
            folder_count: fp.len() as i32,
            formats: xp.as_ptr(),
            format_count: xp.len() as i32,
            priorities: priorities.as_ptr(),
            priority_count: priorities.len() as i32,
        };
        let mut marks = vec![0u8; skip.len()];
        unsafe { tt_automark(self.raw, &o, skip.as_ptr(), marks.as_mut_ptr(), skip.len() as i32) };
        marks
    }

    pub fn write_tags(&self, id: i64, path: &str, tags: &[String]) -> Result<(), String> {
        let values: Vec<CString> = (0..7).map(|i| c(tags.get(i).map(String::as_str).unwrap_or(""))).collect();
        let p: Vec<*const c_char> = values.iter().map(|s| s.as_ptr()).collect();
        let mut err = [0 as c_char; 512];
        let ok = unsafe { tt_write_tags(self.raw, id, c(path).as_ptr(), p.as_ptr(), err.as_mut_ptr(), 512) };
        if ok != 0 {
            Ok(())
        } else {
            Err(text(err.as_ptr()))
        }
    }

    /// dB values, column major, with width, height and sample rate.
    pub fn spectrogram(path: &str, fft: i32) -> Result<(Vec<f32>, usize, usize, i32), String> {
        let (mut w, mut h, mut rate, mut duration) = (0, 0, 0, 0.0);
        let mut err = [0 as c_char; 256];
        let d = unsafe { tt_spectrogram(c(path).as_ptr(), fft, 1000, &mut w, &mut h, &mut rate, &mut duration, err.as_mut_ptr(), 256) };
        if d.is_null() {
            return Err(text(err.as_ptr()));
        }
        let data = unsafe { std::slice::from_raw_parts(d, w as usize * h as usize) }.to_vec();
        unsafe { tt_free(d as *mut c_void) };
        Ok((data, w as usize, h as usize, rate))
    }
}

impl Drop for Engine {
    fn drop(&mut self) {
        unsafe { tt_close(self.raw) }
    }
}
