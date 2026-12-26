//! Settings, data folder, localisation and formatting (Support.swift). SPDX-License-Identifier: MIT
use serde::{Deserialize, Serialize};
use std::path::{Path, PathBuf};
use std::sync::OnceLock;

pub fn italian() -> bool {
    static IT: OnceLock<bool> = OnceLock::new();
    *IT.get_or_init(|| {
        std::env::var("TWINTUNE_LANG").ok().or_else(sys_locale::get_locale).is_some_and(|l| l.starts_with("it"))
    })
}

/// Minimal in-code localisation: English and Italian.
macro_rules! l {
    ($en:expr, $it:expr) => {
        if $crate::support::italian() {
            String::from($it)
        } else {
            String::from($en)
        }
    };
}
pub(crate) use l;

#[derive(Serialize, Deserialize, Clone, PartialEq, Debug)]
pub struct Folder {
    pub path: String,
    #[serde(default)]
    pub group: i32,
}

#[derive(Serialize, Deserialize, Clone, PartialEq, Debug)]
#[serde(rename_all = "camelCase", default)]
pub struct Settings {
    pub folders: Vec<Folder>,
    pub use_precise: bool,
    pub use_content: bool,
    pub use_tags: bool,
    pub use_duration: bool,
    pub use_speed: bool,
    pub precise: f64,
    pub content: f64,
    pub tags: f64,
    pub duration: f64,
    pub threads: i32,
    pub move_folder: String,
    pub group_sort: String,
    pub table_view: bool,
    pub window: Option<(i32, i32, u32, u32)>,
    pub inspector: bool,
    pub sidebar: bool,
    pub hidden_columns: Vec<String>,
    pub auto_priorities: Vec<i32>,
    pub auto_formats: Vec<String>,
    pub auto_folders: Vec<String>,
    pub auto_use_precise: bool,
    pub auto_use_content: bool,
    pub auto_use_tags: bool,
    pub auto_precise: f64,
    pub auto_content: f64,
    pub auto_tags: f64,
}

impl Default for Settings {
    fn default() -> Self {
        let list = |s: &str| s.split(' ').map(String::from).collect();
        Settings {
            folders: vec![],
            use_precise: true,
            use_content: true,
            use_tags: false,
            use_duration: true,
            use_speed: true,
            precise: 65.0,
            content: 85.0,
            tags: 90.0,
            duration: 20.0,
            threads: 0,
            move_folder: String::new(),
            group_sort: "similarity".into(),
            table_view: false,
            window: None,
            inspector: true,
            sidebar: true,
            hidden_columns: list("pairs album bits step group samplerate channels clicks silence absmean absmax"),
            auto_priorities: vec![2, 9, 1, 3, 4, 6],
            auto_formats: list("flac m4a wav aiff ape wv opus ogg mp3 wma"),
            auto_folders: vec![],
            auto_use_precise: true,
            auto_use_content: false,
            auto_use_tags: false,
            auto_precise: 75.0,
            auto_content: 95.0,
            auto_tags: 95.0,
        }
    }
}

/// Portable by design: data sits next to the app. Only an installed app uses the user's data folder.
pub fn data_dir() -> PathBuf {
    let args: Vec<String> = std::env::args().collect();
    let chosen = args.iter().position(|a| a == "--data").and_then(|i| args.get(i + 1)).map(PathBuf::from);
    let dir = chosen.unwrap_or_else(|| {
        // An AppImage runs from a mount point: what counts is where the file is.
        let exe = std::env::var_os("APPIMAGE").map(PathBuf::from).or_else(|| std::env::current_exe().ok()).unwrap_or_default();
        let parent = exe.parent().unwrap_or(Path::new(".")).to_path_buf();
        let local = std::env::var_os("LOCALAPPDATA").map(PathBuf::from);
        let installed = parent.starts_with("/usr") || parent.starts_with("/opt")
            || local.as_ref().is_some_and(|l| parent.starts_with(l.join("Programs")) || parent == l.join("Twintune"))
            || std::env::var_os("ProgramFiles").is_some_and(|p| parent.starts_with(p));
        if !installed && writable(&parent) {
            return parent.join("Twintune Data");
        }
        let base = if cfg!(windows) {
            local.unwrap_or_else(|| parent.clone()).join("Twintune Data")
        } else {
            let home = PathBuf::from(std::env::var_os("HOME").unwrap_or_default());
            std::env::var_os("XDG_DATA_HOME").map(PathBuf::from).unwrap_or_else(|| home.join(".local/share")).join("twintune")
        };
        base
    });
    let _ = std::fs::create_dir_all(&dir);
    dir
}

/// Two copies of the app on the same data would overwrite each other's history. The lock lasts as long as
/// the app; when another one holds it, that one is asked to show its window and the answer is None.
/// Where files cannot be locked (some network disks) the app opens anyway.
pub fn only_one(dir: &Path) -> Option<Option<std::fs::File>> {
    let Ok(file) = std::fs::File::options().create(true).truncate(false).write(true).open(dir.join("lock")) else { return Some(None) };
    match file.try_lock() {
        Ok(()) => {
            asked_to_show(dir);
            Some(Some(file))
        }
        Err(std::fs::TryLockError::WouldBlock) => {
            let _ = std::fs::write(dir.join("show"), b"");
            None
        }
        Err(std::fs::TryLockError::Error(_)) => Some(None),
    }
}

/// Whether the app was opened again since the last call.
pub fn asked_to_show(dir: &Path) -> bool {
    let request = dir.join("show");
    request.exists() && std::fs::remove_file(request).is_ok()
}

fn writable(dir: &Path) -> bool {
    let probe = dir.join(".twintune-probe");
    let ok = std::fs::write(&probe, b"").is_ok();
    let _ = std::fs::remove_file(probe);
    ok
}

/// Replaces a file in one step, so that a crash never leaves half of it.
pub fn save_json<T: Serialize>(path: &Path, value: &T) -> std::io::Result<()> {
    let tmp = path.with_extension("tmp");
    std::fs::write(&tmp, serde_json::to_vec_pretty(value)?)?;
    std::fs::rename(tmp, path)
}

/// Decimal units, as the Finder shows sizes.
pub fn size(bytes: i64) -> String {
    let b = bytes as f64;
    if b < 1000.0 {
        return format!("{bytes} byte");
    }
    if b < 999_500.0 {
        return format!("{:.0} KB", b / 1e3);
    }
    let (v, unit, digits) = if b < 999_950_000.0 { (b / 1e6, "MB", 1) } else { (b / 1e9, "GB", 2) };
    let mut s = format!("{v:.digits$}");
    if s.contains('.') {
        s = s.trim_end_matches('0').trim_end_matches('.').to_string();
    }
    if italian() {
        s = s.replace('.', ",");
    }
    format!("{s} {unit}")
}

pub fn files(n: usize) -> String {
    if n == 1 {
        l!("1 file", "1 file")
    } else {
        l!(format!("{n} files"), format!("{n} file"))
    }
}

/// Time left of an analysis. Songs already in the cache cost nothing: only the new ones count.
#[derive(Default)]
pub struct TimeLeft {
    first: Option<(f64, i64)>,
    seen: Vec<(f64, i64)>,
    pub seconds: Option<f64>,
}

impl TimeLeft {
    pub fn update(&mut self, done: i64, cached: i64, total: i64, now: f64) {
        let first = *self.first.get_or_insert((now, cached));
        if total <= cached {
            self.seconds = None;
            return;
        }
        if self.seen.last().is_some_and(|l| now - l.0 < 1.0) {
            return;
        }
        self.seen.push((now, done));
        while self.seen.len() > 2 && now - self.seen[1].0 > 45.0 {
            self.seen.remove(0);
        }
        let from = if self.seen.len() > 40 { self.seen[0] } else { first };
        let (t, n) = (now - from.0, (done - from.1) as f64);
        if t < 3.0 || n < 8.0 {
            return;
        }
        let left = (total - done) as f64 * t / n + 1.0 + total as f64 * 0.0007; // and the final comparison
        // Follows the measure without jumping back and forth.
        self.seconds = Some(match self.seconds {
            Some(s) => {
                let expected = (s - 1.0).max(0.0);
                expected + (left - expected) * 0.15
            }
            None => left,
        });
    }

    pub fn text(&self) -> String {
        let Some(s) = self.seconds else { return l!("Estimating the time left…", "Calcolo del tempo rimanente…") };
        if s < 10.0 {
            return l!("A few seconds left", "Pochi secondi rimasti");
        }
        if s < 55.0 {
            return l!("Less than a minute left", "Meno di un minuto rimasto");
        }
        let m = (s / 60.0).round() as i64;
        if m < 60 {
            return if m <= 1 {
                l!("About a minute left", "Circa un minuto rimasto")
            } else {
                l!(format!("About {m} min left"), format!("Circa {m} min rimasti"))
            };
        }
        let q = (s / 300.0).round() as i64 * 5;
        let rest = if q % 60 > 0 { format!(" {} min", q % 60) } else { String::new() };
        l!(format!("About {} h{rest} left", q / 60), format!("Circa {} h{rest} rimaste", q / 60))
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn settings_with_missing_or_unknown_keys_keep_the_rest() {
        let s: Settings = serde_json::from_str(r#"{"useTags":true,"future":1}"#).unwrap();
        assert!(s.use_tags && s.use_precise);
        assert_eq!(s.precise, 65.0);
    }

    #[test]
    fn only_one_app_uses_the_data() {
        let dir = std::env::temp_dir().join(format!("twintune-one-{}", std::process::id()));
        std::fs::create_dir_all(&dir).unwrap();
        let first = only_one(&dir).expect("nobody else is here");
        assert!(first.is_some() && !asked_to_show(&dir));
        assert!(only_one(&dir).is_none());
        assert!(asked_to_show(&dir) && !asked_to_show(&dir));
        drop(first);
        assert!(only_one(&dir).is_some());
        std::fs::remove_dir_all(dir).unwrap();
    }

    #[test]
    fn time_left_needs_some_measure_first() {
        let mut t = TimeLeft::default();
        t.update(0, 0, 100, 0.0);
        assert!(t.seconds.is_none());
        t.update(10, 0, 100, 10.0);
        let s = t.seconds.unwrap();
        assert!((s - 91.07).abs() < 0.1, "{s}");
    }
}
