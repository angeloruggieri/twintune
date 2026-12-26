//! Trash, moving, restoring and the CSV export (Model.swift and History.swift). Nothing is ever
//! overwritten. SPDX-License-Identifier: MIT
use crate::model::{Model, Song, Spot};
use crate::support::l;
use serde::{Deserialize, Serialize};
use std::path::{Path, PathBuf};

/// One file moved or sent to the Trash. Those of the same operation share `batch`.
/// For the Trash `to` is the identifier of the item inside it.
#[derive(Serialize, Deserialize, Clone, Debug)]
pub struct Past {
    pub id: String,
    pub batch: String,
    pub date: i64,
    pub trash: bool,
    pub from: String,
    pub to: String,
    pub size: i64,
}

impl Past {
    pub fn name(&self) -> String {
        Path::new(&self.from).file_name().map(|s| s.to_string_lossy().into_owned()).unwrap_or_default()
    }
}

pub fn trash_items() -> Vec<trash::TrashItem> {
    trash::os_limited::list().unwrap_or_default()
}

/// Sends a file to the Trash and returns the identifier of the item, empty when it cannot be found again.
pub fn to_trash(path: &str) -> Result<String, String> {
    trash::delete(path).map_err(|e| e.to_string())?;
    Ok(String::new())
}

/// The path as the Trash writes it: symbolic links and junctions in the folders are followed.
fn real(path: &str) -> PathBuf {
    let path = Path::new(path);
    let (Some(dir), Some(name)) = (path.parent().and_then(|d| d.canonicalize().ok()), path.file_name()) else { return path.into() };
    let full = dir.join(name);
    // Windows answers with the extended form, \\?\C:\... or \\?\UNC\server\...
    match full.to_str().and_then(|s| s.strip_prefix(r"\\?\")) {
        Some(s) => s.strip_prefix(r"UNC\").map(|s| PathBuf::from(format!(r"\\{s}"))).unwrap_or_else(|| s.into()),
        None => full,
    }
}

/// The item of a file inside the Trash. Without an identifier (it could not be found when the file was
/// sent there) the item with the same path and the same time is taken.
pub fn in_trash<'a>(p: &Past, items: &'a [trash::TrashItem]) -> Option<&'a trash::TrashItem> {
    if !p.to.is_empty() {
        return items.iter().find(|i| i.id.to_string_lossy() == p.to.as_str());
    }
    let real = real(&p.from);
    items
        .iter()
        .filter(|i| (i.time_deleted - p.date).abs() <= 60)
        .filter(|i| i.original_path() == Path::new(&p.from) || i.original_path() == real)
        .min_by_key(|i| (i.time_deleted - p.date).abs())
}

/// Finds in the Trash the items of the files just sent there: listing it once is enough for all of them.
pub fn identify(past: &mut [Past]) {
    let items = trash_items();
    for p in past.iter_mut().filter(|p| p.trash) {
        if let Some(id) = in_trash(p, &items).map(|i| i.id.to_string_lossy().into_owned()) {
            p.to = id;
        }
    }
}

/// A free name in `dir`: a number is added when the name is taken.
pub fn free_name(dir: &Path, from: &Path) -> PathBuf {
    let name = from.file_name().unwrap_or_default();
    let mut to = dir.join(name);
    let stem = from.file_stem().unwrap_or_default().to_string_lossy();
    let ext = from.extension().map(|e| format!(".{}", e.to_string_lossy())).unwrap_or_default();
    let mut n = 2;
    while to.symlink_metadata().is_ok() {
        to = dir.join(format!("{stem} ({n}){ext}"));
        n += 1;
    }
    to
}

/// Moves a file to a path that must not exist, also across disks.
pub fn move_file(from: &Path, to: &Path) -> std::io::Result<()> {
    if to.symlink_metadata().is_ok() {
        return Err(std::io::Error::from(std::io::ErrorKind::AlreadyExists));
    }
    if std::fs::rename(from, to).is_ok() {
        return Ok(());
    }
    let mut source = std::fs::File::open(from)?;
    let meta = source.metadata()?;
    let mut target = std::fs::File::create_new(to)?;
    let copied = std::io::copy(&mut source, &mut target).and_then(|_| {
        target.sync_all()?;
        // Same date: the cached analysis stays valid.
        target.set_modified(meta.modified()?)
    });
    drop((source, target));
    match copied.and_then(|_| std::fs::remove_file(from)) {
        Ok(()) => Ok(()),
        Err(e) => {
            let _ = std::fs::remove_file(to);
            Err(e)
        }
    }
}

/// Puts one file back where it was. Returns why it could not.
pub fn restore(p: &Past, items: &[trash::TrashItem]) -> Result<(), String> {
    let lost = if p.trash { l!(": no longer in the Trash", ": non è più nel Cestino") } else { l!(": not found in the destination folder", ": non si trova nella cartella di destinazione") };
    let item = if p.trash { in_trash(p, items) } else { None };
    if (p.trash && item.is_none()) || (!p.trash && !Path::new(&p.to).exists()) {
        return Err(p.name() + &lost);
    }
    if Path::new(&p.from).symlink_metadata().is_ok() {
        return Err(p.name() + &l!(": a file with this name already exists in the original folder", ": nella cartella originale esiste già un file con questo nome"));
    }
    if !Path::new(&p.from).parent().is_some_and(Path::is_dir) {
        return Err(p.name() + &l!(": original folder not reachable", ": cartella originale non raggiungibile"));
    }
    match item {
        Some(i) => trash::os_limited::restore_all([i.clone()]).map_err(|e| format!("{}: {e}", p.name())),
        None => move_file(Path::new(&p.to), Path::new(&p.from)).map_err(|e| format!("{}: {e}", p.name())),
    }
}

fn quoted(s: &str) -> String {
    // Neutralise spreadsheet formulas hidden in tags.
    let guard = if s.starts_with(['=', '+', '-', '@']) { "'" } else { "" };
    format!("\"{guard}{}\"", s.replace('"', "\"\""))
}

/// The list on screen as CSV. `stamp` formats the date of a file.
pub fn csv(model: &Model, rows: &[(usize, Spot)], stamp: impl Fn(i64) -> String) -> String {
    let mut out = String::from("group,precise,content,tags,marked,path,artist,title,album,duration,bitrate,format,sample_rate,max_freq,clipping,rating,size,modified,folder_group,pairs,speed,other_key,source_bitrate\n");
    let pct = |v: Option<f32>| v.filter(|v| *v >= 0.0).map(|v| format!("{v:.1}")).unwrap_or_default();
    for &(group, spot) in rows {
        if model.gone.contains(&spot.song) {
            continue;
        }
        let s: &Song = &model.songs[spot.song];
        let m = model.groups.iter().find(|g| g.reference as i64 == spot.reference).and_then(|g| g.items.iter().find(|i| i.song == spot.song)).map(|i| i.m);
        let fields = [
            (group + 1).to_string(),
            pct(m.map(|m| m.precise)),
            pct(m.map(|m| m.content)),
            pct(m.map(|m| m.tags)),
            (model.marks.contains(&spot.song) as u8).to_string(),
            quoted(&s.path),
            quoted(&s.artist),
            quoted(&s.title),
            quoted(&s.album),
            format!("{:.1}", s.duration),
            s.bitrate.to_string(),
            s.format.clone(),
            s.sample_rate.to_string(),
            (s.max_freq as i64).to_string(),
            s.clipping.to_string(),
            s.rating.to_string(),
            s.size.to_string(),
            stamp(s.mtime),
            s.folder_group.to_string(),
            if model.is_duplicates() { model.pair_counts.get(spot.song).map(usize::to_string).unwrap_or_default() } else { String::new() },
            m.map(|m| format!("{:.4}", m.pace(spot.song))).unwrap_or_default(),
            m.map(|m| (m.repitched as u8).to_string()).unwrap_or_default(),
            if s.origin > 0 { s.origin.to_string() } else { String::new() },
        ];
        out.push_str(&fields.join(","));
        out.push('\n');
    }
    out
}

/// "yyyy-MM-dd HH:mm:ss" in UTC, without a time zone database.
pub fn utc(t: i64) -> String {
    let (days, secs) = (t.div_euclid(86400), t.rem_euclid(86400));
    let z = days + 719468;
    let era = z.div_euclid(146097);
    let doe = z - era * 146097;
    let yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    let doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    let mp = (5 * doy + 2) / 153;
    let day = doy - (153 * mp + 2) / 5 + 1;
    let month = if mp < 10 { mp + 3 } else { mp - 9 };
    let year = yoe + era * 400 + (month <= 2) as i64;
    format!("{year:04}-{month:02}-{day:02} {:02}:{:02}:{:02}", secs / 3600, secs / 60 % 60, secs % 60)
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn moving_never_overwrites() {
        let dir = std::env::temp_dir().join(format!("twintune-move-{}", std::process::id()));
        std::fs::create_dir_all(dir.join("to")).unwrap();
        std::fs::write(dir.join("a.mp3"), b"new").unwrap();
        std::fs::write(dir.join("to/a.mp3"), b"old").unwrap();
        assert!(move_file(&dir.join("a.mp3"), &dir.join("to/a.mp3")).is_err());
        let to = free_name(&dir.join("to"), &dir.join("a.mp3"));
        assert_eq!(to.file_name().unwrap(), "a (2).mp3");
        move_file(&dir.join("a.mp3"), &to).unwrap();
        assert_eq!(std::fs::read(dir.join("to/a.mp3")).unwrap(), b"old");
        std::fs::remove_dir_all(dir).unwrap();
    }

    fn link(target: &Path, link: &Path) {
        #[cfg(unix)]
        std::os::unix::fs::symlink(target, link).unwrap();
        // A junction, unlike a symbolic link, needs no privilege.
        #[cfg(windows)]
        assert!(std::process::Command::new("cmd").args(["/c", "mklink", "/J"]).arg(link).arg(target).status().unwrap().success());
    }

    /// Uses the real Trash of the system, with a file of its own.
    #[test]
    fn a_file_reached_through_a_link_comes_back_from_the_trash() {
        let base = std::env::current_exe().unwrap().parent().unwrap().join(format!("trash-{}", std::process::id()));
        std::fs::create_dir_all(base.join("disk")).unwrap();
        link(&base.join("disk"), &base.join("Music"));
        for (folder, known) in [("disk", true), ("Music", true), ("Music", false)] {
            let from = base.join(folder).join("a song.mp3");
            std::fs::write(&from, folder).unwrap();
            let from = from.to_string_lossy().into_owned();
            to_trash(&from).unwrap();
            assert!(!Path::new(&from).exists());
            let date = std::time::SystemTime::now().duration_since(std::time::UNIX_EPOCH).unwrap().as_secs() as i64;
            let mut past = [Past { id: "1".into(), batch: "1".into(), date, trash: true, from: from.clone(), to: String::new(), size: 4 }];
            if known {
                identify(&mut past);
                assert!(!past[0].to.is_empty(), "not found in the Trash: {from}");
            }
            // Without the identifier, as version 1.1.0 left it in the history.
            restore(&past[0], &trash_items()).unwrap();
            assert_eq!(std::fs::read_to_string(&from).unwrap(), folder);
            std::fs::remove_file(&from).unwrap();
        }
        #[cfg(unix)]
        std::fs::remove_file(base.join("Music")).unwrap();
        #[cfg(windows)]
        std::fs::remove_dir(base.join("Music")).unwrap();
        std::fs::remove_dir_all(base).unwrap();
    }

    #[test]
    fn formulas_in_tags_are_neutralised() {
        assert_eq!(quoted("=1+1 \"x\""), "\"'=1+1 \"\"x\"\"\"");
    }

    #[test]
    fn dates_are_written_in_utc() {
        assert_eq!(utc(1_735_689_599), "2024-12-31 23:59:59");
    }
}
