//! What is on screen: songs, matches, marks and the groups of similar songs
//! (Model.swift and Groups.swift). No file or engine access here. SPDX-License-Identifier: MIT
use crate::support::Settings;
use serde::{Deserialize, Serialize};
use std::collections::{BTreeSet, HashMap, HashSet};
use std::path::Path;

#[derive(Serialize, Clone, Default)]
#[serde(rename_all = "camelCase")]
pub struct Song {
    pub id: i64,
    pub path: String,
    pub name: String,
    pub folder: String,
    pub ext: String,
    pub size: i64,
    pub mtime: i64,
    pub format: String,
    pub error: String,
    pub artist: String,
    pub title: String,
    pub album: String,
    pub year: String,
    pub track: String,
    pub genre: String,
    pub comment: String,
    pub duration: f64,
    pub folder_group: i32,
    pub sample_rate: i32,
    pub channels: i32,
    pub bitrate: i32,
    pub bits: i32,
    pub clicks: i32,
    pub origin: i32,
    pub clipping: f32,
    pub silence: f32,
    pub abs_mean: f32,
    pub abs_max: f32,
    pub max_freq: f32,
    pub rating: f32,
    pub transcode: bool,
    pub ready: bool,
    pub spectrum: Vec<u8>,
}

impl Song {
    pub fn inside(&self, root: &str) -> bool {
        Path::new(&self.path).starts_with(root)
    }
    pub fn shown(&self) -> String {
        if self.title.is_empty() {
            Path::new(&self.name).file_stem().map(|s| s.to_string_lossy().into_owned()).unwrap_or_default()
        } else {
            self.title.clone()
        }
    }
}

/// `best` ranks the match and only counts the methods chosen for the search.
#[derive(Serialize, Clone, Copy, Debug)]
pub struct Match {
    pub a: usize,
    pub b: usize,
    pub content: f32,
    pub precise: f32,
    pub tags: f32,
    pub best: f32,
    pub speed: f32,
    pub offset: f32,
    pub repitched: bool,
}

impl Match {
    pub fn key(&self) -> PairKey {
        pair_key(self.a, self.b)
    }
    /// The same recording at another speed or in another key.
    pub fn varied(&self) -> bool {
        self.speed != 1.0 || self.repitched
    }
    /// Where the moments of one song are in the other is known.
    pub fn aligned(&self) -> bool {
        self.varied() || self.precise > 0.0
    }
    /// Speed of `song` compared with the other one.
    pub fn pace(&self, song: usize) -> f32 {
        if song == self.b {
            self.speed
        } else {
            1.0 / self.speed
        }
    }
    /// The moment of the other song where `song` is at `t`.
    pub fn moment(&self, t: f64, song: usize) -> f64 {
        if !self.aligned() {
            t
        } else if song == self.b {
            self.offset as f64 + t * self.speed as f64
        } else {
            (t - self.offset as f64) / self.speed as f64
        }
    }
}

/// Two songs, whatever the order.
pub type PairKey = (usize, usize);
pub fn pair_key(x: usize, y: usize) -> PairKey {
    (x.min(y), x.max(y))
}

/// One similar song inside one group. `reference` is -1 in the list of all songs.
#[derive(Serialize, Deserialize, Clone, Copy, PartialEq, Eq, Hash, PartialOrd, Ord, Debug)]
pub struct Spot {
    #[serde(rename = "ref")]
    pub reference: i64,
    pub song: usize,
}

#[derive(Serialize, Clone, Debug)]
#[serde(rename_all = "camelCase")]
pub struct Similar {
    pub song: usize,
    pub m: Match,
    pub score: f32,
    pub duplicate: bool,
}

#[derive(Serialize, Clone, Debug)]
pub struct Group {
    #[serde(rename = "ref")]
    pub reference: usize,
    /// Most similar first.
    pub items: Vec<Similar>,
}

impl Group {
    pub fn top(&self) -> f32 {
        self.items[0].score
    }
}

#[derive(Default)]
pub struct Model {
    pub settings: Settings,
    pub songs: Vec<Song>,
    pub matches: Vec<Match>,
    pub groups: Vec<Group>,
    pub marks: BTreeSet<usize>,
    pub gone: BTreeSet<usize>,
    pub edited: BTreeSet<usize>,
    pub ignored: HashSet<PairKey>,
    pub selected: BTreeSet<Spot>,
    /// References chosen by the user, latest first.
    pub pinned: Vec<usize>,
    pub hubs: HashSet<usize>,
    /// Per song, without ignored pairs and removed files.
    pub pair_counts: Vec<usize>,
    /// Position of each reference, to keep the list still.
    pub placed: HashMap<usize, usize>,
    pub filter: String,
    /// "duplicates", "analysis" or "folder"; `folder` says which one.
    pub page: String,
    pub folder: String,
    pub has_duplicates: bool,
    /// Results arrived while the user was working: order kept, new ones at the end.
    pub unsorted: bool,
    pub analysed: usize,
}

impl Model {
    pub fn is_duplicates(&self) -> bool {
        self.page == "duplicates"
    }

    /// Empties the results before a new scan.
    pub fn clear(&mut self) {
        let keep = Model {
            settings: std::mem::take(&mut self.settings),
            filter: std::mem::take(&mut self.filter),
            page: std::mem::take(&mut self.page),
            folder: std::mem::take(&mut self.folder),
            ..Model::default()
        };
        *self = keep;
    }

    pub fn receive(&mut self, mut songs: Vec<Song>, matches: Vec<Match>, duplicates: bool, last: bool) {
        let touched = !self.marks.is_empty() || !self.selected.is_empty() || !self.gone.is_empty() || !self.ignored.is_empty();
        let before = self.groups.len();
        // Tags written and files moved since.
        for &i in self.edited.union(&self.gone) {
            if i < songs.len() && i < self.songs.len() {
                songs[i] = self.songs[i].clone();
            }
        }
        self.songs = songs;
        self.matches = matches;
        self.has_duplicates = duplicates;
        self.analysed = self.songs.iter().filter(|s| s.ready).count();
        self.rebuild(before == 0 || (last && !touched));
        if last && touched && before > 0 {
            self.unsorted = true;
        }
    }

    pub fn matches_filter(&self, s: &Song) -> bool {
        let t = format!("{} {} {} {}", s.path, s.artist, s.title, s.album).to_lowercase();
        self.filter.to_lowercase().split_whitespace().all(|w| t.contains(w))
    }

    /// Songs of the page on screen: all of them or one folder.
    pub fn listed(&self) -> Vec<usize> {
        let root = (self.page == "folder").then_some(self.folder.as_str());
        (0..self.songs.len())
            .filter(|&i| {
                let s = &self.songs[i];
                s.ready && !self.gone.contains(&i) && root.is_none_or(|r| s.inside(r)) && (self.filter.is_empty() || self.matches_filter(s))
            })
            .collect()
    }

    pub fn live_matches(&self) -> impl Iterator<Item = &Match> {
        self.matches.iter().filter(|m| !self.ignored.contains(&m.key()) && !self.gone.contains(&m.a) && !self.gone.contains(&m.b))
    }

    /// Groups the matches. Every group lists all the songs directly similar to its reference. A song
    /// gets a group of its own only for a match that no other group already shows side by side.
    /// Unless `resort` is set, groups already on screen stay where they are and new ones go to the end.
    pub fn rebuild(&mut self, resort: bool) {
        // Groups the user is working on keep their reference.
        let busy: HashSet<usize> = if resort {
            HashSet::new()
        } else {
            self.groups
                .iter()
                .filter(|g| {
                    g.items.iter().any(|i| self.marks.contains(&i.song)) || self.selected.iter().any(|s| s.reference == g.reference as i64)
                })
                .map(|g| g.reference)
                .collect()
        };
        let mut near: Vec<Vec<Similar>> = vec![Vec::new(); self.songs.len()];
        for m in self.live_matches() {
            if m.a >= near.len() || m.b >= near.len() {
                continue;
            }
            let duplicate = m.precise >= self.settings.precise as f32 && !m.varied();
            near[m.a].push(Similar { song: m.b, m: *m, score: m.best, duplicate });
            near[m.b].push(Similar { song: m.a, m: *m, score: m.best, duplicate });
        }
        self.pair_counts = near.iter().map(Vec::len).collect();

        // Who is offered as reference: the user's choice, then songs that stay, then the best copy.
        let mut ranks: Vec<(usize, usize, i64, i64, i64, usize)> = (0..self.songs.len())
            .filter(|&i| !near[i].is_empty())
            .map(|i| {
                let s = &self.songs[i];
                let pin = self.pinned.iter().position(|&p| p == i).unwrap_or(if busy.contains(&i) { self.pinned.len() } else { usize::MAX });
                let tags = [&s.artist, &s.title, &s.album, &s.year, &s.track, &s.genre].iter().filter(|t| !t.is_empty()).count();
                (self.marks.contains(&i) as usize, pin, -((s.rating * 5.0).round() as i64), -(tags as i64), -s.size, i)
            })
            .collect();
        ranks.sort();

        const SLACK: f32 = 5.0; // points a hidden match may exceed the shown ones by
        let mut seen: Vec<HashMap<usize, f32>> = vec![HashMap::new(); self.songs.len()];
        let mut out: Vec<Group> = Vec::new();
        self.hubs.clear();
        for r in ranks {
            let i = r.5;
            let needed = near[i].iter().any(|n| {
                !self.hubs.contains(&n.song)
                    && !seen[i]
                        .iter()
                        .any(|(hub, v)| !self.marks.contains(hub) && n.score <= v.min(*seen[n.song].get(hub).unwrap_or(&-100.0)) + SLACK)
            });
            if !needed {
                continue;
            }
            self.hubs.insert(i);
            for n in &near[i] {
                seen[n.song].insert(i, n.score);
            }
            let mut items = near[i].clone();
            items.sort_by(|a, b| b.score.total_cmp(&a.score).then(a.song.cmp(&b.song)));
            out.push(Group { reference: i, items });
        }

        self.order(&mut out);
        if resort {
            self.unsorted = false;
        } else if !self.placed.is_empty() {
            let place = |g: &Group| {
                self.placed.get(&g.reference).copied().or_else(|| g.items.iter().filter_map(|i| self.placed.get(&i.song).copied()).min()).unwrap_or(usize::MAX)
            };
            out.sort_by_cached_key(place); // stable
        }
        self.placed = out.iter().enumerate().map(|(n, g)| (g.reference, n)).collect();
        if !self.filter.is_empty() {
            out.retain(|g| self.matches_filter(&self.songs[g.reference]) || g.items.iter().any(|i| self.matches_filter(&self.songs[i.song])));
        }
        self.groups = out;
        if self.is_duplicates() && !self.selected.is_empty() {
            let there: HashSet<Spot> = self.spots().into_iter().collect();
            self.selected.retain(|s| there.contains(s));
        }
    }

    /// Largest key first, then most similar.
    fn order(&self, out: &mut [Group]) {
        let songs = &self.songs;
        let tie = |a: &Group, b: &Group| b.top().total_cmp(&a.top()).then(a.reference.cmp(&b.reference));
        match self.settings.group_sort.as_str() {
            "count" => out.sort_by(|a, b| b.items.len().cmp(&a.items.len()).then_with(|| tie(a, b))),
            "space" => {
                let space = |g: &Group| g.items.iter().filter(|i| i.duplicate).map(|i| songs[i.song].size).sum::<i64>();
                out.sort_by(|a, b| space(b).cmp(&space(a)).then_with(|| tie(a, b)))
            }
            "quality" => {
                let gap = |g: &Group| songs[g.reference].rating - g.items.iter().map(|i| songs[i.song].rating).fold(f32::MAX, f32::min);
                out.sort_by(|a, b| gap(b).total_cmp(&gap(a)).then_with(|| tie(a, b)))
            }
            "title" => {
                out.sort_by(tie);
                out.sort_by_cached_key(|g| natural(&songs[g.reference].shown()));
            }
            _ => out.sort_by(tie),
        }
    }

    pub fn spots(&self) -> Vec<Spot> {
        self.groups
            .iter()
            .flat_map(|g| {
                let r = g.reference as i64;
                std::iter::once(Spot { reference: r, song: g.reference }).chain(g.items.iter().map(move |i| Spot { reference: r, song: i.song }))
            })
            .collect()
    }

    /// The list is rebuilt only when a reference changes, so that rows do not move under the pointer.
    pub fn mark(&mut self, list: &[usize], on: bool) {
        for &s in list.iter().filter(|&&s| s < self.songs.len()) {
            if on {
                self.marks.insert(s);
            } else {
                self.marks.remove(&s);
            }
        }
        if list.iter().any(|s| self.hubs.contains(s)) {
            self.rebuild(false);
        }
    }

    pub fn toggle(&mut self, list: &[usize]) {
        let on = !list.iter().all(|s| self.marks.contains(s));
        self.mark(list, on);
    }

    pub fn invert(&mut self, visible: &[usize]) {
        for s in visible.iter().copied().collect::<BTreeSet<_>>() {
            if s < self.songs.len() && !self.marks.remove(&s) {
                self.marks.insert(s);
            }
        }
        self.rebuild(false);
    }

    /// `song` takes the place of `old` at the head of the group and is no longer to be trashed.
    pub fn make_reference(&mut self, song: usize, old: usize) {
        if song >= self.songs.len() {
            return;
        }
        self.pinned.retain(|&p| p != song && p != old);
        self.pinned.insert(0, song);
        self.marks.remove(&song);
        self.rebuild(false);
        self.selected = [Spot { reference: song as i64, song }].into();
    }

    /// Marked songs whose similar songs are all marked as well: removing them loses the song.
    pub fn without_counterpart(&self) -> BTreeSet<usize> {
        let mut safe = HashSet::new();
        for m in self.live_matches() {
            if !self.marks.contains(&m.a) {
                safe.insert(m.b);
            }
            if !self.marks.contains(&m.b) {
                safe.insert(m.a);
            }
        }
        self.marks.iter().copied().filter(|s| !safe.contains(s)).collect()
    }

    pub fn marked_size(&self) -> i64 {
        self.marks.iter().filter_map(|&s| self.songs.get(s)).map(|s| s.size).sum()
    }
}

/// Sort key that compares runs of digits as numbers, ignoring case.
pub fn natural(s: &str) -> Vec<(u8, u128, char)> {
    let mut out = Vec::new();
    let mut chars = s.chars().flat_map(char::to_lowercase).peekable();
    while let Some(c) = chars.next() {
        if let Some(d) = c.to_digit(10) {
            let mut n = d as u128;
            while let Some(d) = chars.peek().and_then(|c| c.to_digit(10)) {
                n = n.saturating_mul(10).saturating_add(d as u128);
                chars.next();
            }
            out.push((1, n, '0'));
        } else {
            out.push((if c.is_alphabetic() { 2 } else { 0 }, 0, c));
        }
    }
    out
}

#[cfg(test)]
mod tests {
    use super::*;

    fn song(i: usize, rating: f32) -> Song {
        Song { id: i as i64, name: format!("s{i}.mp3"), path: format!("/m/s{i}.mp3"), rating, size: 100 + i as i64, ready: true, ..Song::default() }
    }
    fn matched(a: usize, b: usize, score: f32) -> Match {
        Match { a, b, content: score, precise: score, tags: -1.0, best: score, speed: 1.0, offset: 0.0, repitched: false }
    }
    fn model(ratings: &[f32], matches: Vec<Match>) -> Model {
        let mut m = Model { page: "duplicates".into(), ..Model::default() };
        let songs = ratings.iter().enumerate().map(|(i, &r)| song(i, r)).collect();
        m.receive(songs, matches, true, true);
        m
    }

    #[test]
    fn best_copy_is_the_reference_and_one_group_shows_a_complete_set() {
        let m = model(&[5.0, 9.0, 5.0], vec![matched(0, 1, 99.0), matched(1, 2, 98.0), matched(0, 2, 98.0)]);
        assert_eq!(m.groups.len(), 1);
        assert_eq!(m.groups[0].reference, 1);
        assert_eq!(m.groups[0].items.iter().map(|i| i.song).collect::<Vec<_>>(), [0, 2]);
    }

    #[test]
    fn a_match_not_shown_side_by_side_gets_its_own_group() {
        let m = model(&[9.0, 5.0, 5.0], vec![matched(0, 1, 70.0), matched(1, 2, 99.0)]);
        assert_eq!(m.groups.len(), 2);
        assert_eq!(m.groups[0].top(), 99.0, "most similar first");
    }

    #[test]
    fn choosing_a_reference_unmarks_it_and_puts_it_at_the_head() {
        let mut m = model(&[9.0, 5.0], vec![matched(0, 1, 99.0)]);
        m.mark(&[1], true);
        m.make_reference(1, 0);
        assert!(m.marks.is_empty());
        assert_eq!(m.groups[0].reference, 1);
    }

    #[test]
    fn marking_every_copy_is_reported_as_losing_the_song() {
        let mut m = model(&[9.0, 5.0], vec![matched(0, 1, 99.0)]);
        m.mark(&[1], true);
        assert!(m.without_counterpart().is_empty());
        m.mark(&[0], true);
        assert_eq!(m.without_counterpart().len(), 2);
    }

    #[test]
    fn ignored_and_removed_songs_leave_the_list() {
        let mut m = model(&[9.0, 5.0, 4.0], vec![matched(0, 1, 99.0), matched(0, 2, 90.0)]);
        m.ignored.insert((0, 1));
        m.gone.insert(2);
        m.rebuild(false);
        assert!(m.groups.is_empty());
    }

    #[test]
    fn titles_sort_numbers_by_value() {
        assert!(natural("Track 2") < natural("track 10"));
    }

    #[test]
    fn moments_follow_speed_and_offset() {
        let m = Match { speed: 2.0, offset: 1.0, ..matched(0, 1, 99.0) };
        assert_eq!(m.moment(3.0, 1), 7.0);
        assert_eq!(m.moment(7.0, 0), 3.0);
    }
}
