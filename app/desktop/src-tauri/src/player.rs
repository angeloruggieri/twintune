//! Plays songs decoded by ffmpeg, so every format works the same on every system, and finds the same
//! moment in two copies (Compare.swift). SPDX-License-Identifier: MIT
use rodio::{OutputStream, Sink, Source};
use std::path::PathBuf;
use std::process::{Command, Stdio};
use std::sync::atomic::{AtomicUsize, Ordering};
use std::sync::mpsc::{channel, Sender};
use std::sync::Arc;
use std::time::Duration;

pub const RATE: u32 = 44100;

pub fn find_ffmpeg() -> Option<PathBuf> {
    if let Some(p) = std::env::var_os("TWINTUNE_FFMPEG").map(PathBuf::from).filter(|p| p.is_file()) {
        return Some(p);
    }
    let name = if cfg!(windows) { "ffmpeg.exe" } else { "ffmpeg" };
    let beside = std::env::current_exe().ok().and_then(|e| e.parent().map(|d| d.join(name)));
    beside.into_iter().chain(std::env::split_paths(&std::env::var_os("PATH")?).map(|d| d.join(name))).find(|p| p.is_file())
}

/// An FFmpeg installed while we, or the installer that started us, were already running is in the
/// user's PATH but not in ours: take it from the registry.
#[cfg(windows)]
pub fn refresh_path() {
    if find_ffmpeg().is_some() {
        return;
    }
    let mut c = Command::new("reg");
    c.args(["query", r"HKCU\Environment", "/v", "Path"]);
    std::os::windows::process::CommandExt::creation_flags(&mut c, 0x0800_0000); // no console window
    let Ok(out) = c.output() else { return };
    let text = String::from_utf8_lossy(&out.stdout);
    let Some(user) = text.lines().find_map(|l| l.split_once("_SZ").map(|(_, v)| v.trim().to_string())) else { return };
    let mut dirs: Vec<PathBuf> = std::env::var_os("PATH").map(|p| std::env::split_paths(&p).collect()).unwrap_or_default();
    dirs.extend(std::env::split_paths(&user));
    if let Some(local) = std::env::var_os("LOCALAPPDATA") {
        dirs.push(PathBuf::from(local).join(r"Microsoft\WinGet\Links"));
    }
    if let Ok(path) = std::env::join_paths(dirs) {
        std::env::set_var("PATH", path);
    }
}
#[cfg(not(windows))]
pub fn refresh_path() {}

/// The whole song as 16 bit stereo.
pub fn decode(path: &str) -> Option<Vec<i16>> {
    let mut c = Command::new(find_ffmpeg()?);
    c.args(["-nostdin", "-v", "error", "-i"]).arg(format!("file:{path}"));
    c.args(["-map", "0:a:0", "-t", "1800", "-f", "s16le", "-ac", "2", "-ar", "44100", "-"]).stderr(Stdio::null());
    #[cfg(windows)]
    std::os::windows::process::CommandExt::creation_flags(&mut c, 0x0800_0000); // no console window
    let out = c.output().ok()?.stdout;
    (out.len() >= 4).then(|| out.chunks_exact(2).map(|b| i16::from_le_bytes([b[0], b[1]])).collect())
}

struct Samples {
    data: Arc<Vec<i16>>,
    at: Arc<AtomicUsize>,
}
impl Iterator for Samples {
    type Item = i16;
    fn next(&mut self) -> Option<i16> {
        let i = self.at.fetch_add(1, Ordering::Relaxed);
        self.data.get(i).copied()
    }
}
impl Source for Samples {
    fn current_frame_len(&self) -> Option<usize> {
        None
    }
    fn channels(&self) -> u16 {
        2
    }
    fn sample_rate(&self) -> u32 {
        RATE
    }
    fn total_duration(&self) -> Option<Duration> {
        None
    }
}

enum Cmd {
    Play(Arc<Vec<i16>>, f32, Arc<AtomicUsize>, Sender<bool>),
    Pause(bool),
    Stop,
}

/// What is playing. The audio device lives on its own thread.
pub struct Player {
    tx: Sender<Cmd>,
    data: Arc<Vec<i16>>,
    at: Arc<AtomicUsize>,
    volume: f32,
    pub paused: bool,
}

impl Player {
    pub fn new() -> Player {
        let (tx, rx) = channel::<Cmd>();
        std::thread::spawn(move || {
            let mut device: Option<(OutputStream, rodio::OutputStreamHandle)> = None;
            let mut sink: Option<Sink> = None;
            for cmd in rx {
                match cmd {
                    Cmd::Play(data, volume, at, done) => {
                        drop(sink.take());
                        if device.is_none() {
                            device = OutputStream::try_default().ok();
                        }
                        sink = device.as_ref().and_then(|d| Sink::try_new(&d.1).ok());
                        if let Some(s) = &sink {
                            s.set_volume(volume);
                            s.append(Samples { data, at });
                        }
                        let _ = done.send(sink.is_some());
                    }
                    Cmd::Pause(p) => {
                        if let Some(s) = &sink {
                            if p {
                                s.pause()
                            } else {
                                s.play()
                            }
                        }
                    }
                    Cmd::Stop => sink = None,
                }
            }
        });
        Player { tx, data: Arc::default(), at: Arc::default(), volume: 1.0, paused: false }
    }

    /// False when there is no audio device.
    pub fn play(&mut self, data: Arc<Vec<i16>>, volume: f32, second: f64) -> bool {
        let start = if second > 0.0 && second < seconds(&data) - 1.0 { (second * RATE as f64) as usize * 2 } else { 0 };
        self.data = data;
        self.volume = volume;
        self.paused = false;
        self.start(start)
    }

    fn start(&mut self, at: usize) -> bool {
        self.at = Arc::new(AtomicUsize::new(at));
        let (tx, rx) = channel();
        let _ = self.tx.send(Cmd::Play(self.data.clone(), self.volume, self.at.clone(), tx));
        let ok = rx.recv().unwrap_or(false);
        if self.paused {
            let _ = self.tx.send(Cmd::Pause(true));
        }
        ok
    }

    pub fn toggle(&mut self) {
        self.paused = !self.paused;
        let _ = self.tx.send(Cmd::Pause(self.paused));
    }
    pub fn seek(&mut self, fraction: f64) {
        let frames = self.data.len() / 2;
        self.start((fraction.clamp(0.0, 1.0) * frames as f64) as usize * 2);
    }
    pub fn stop(&mut self) {
        let _ = self.tx.send(Cmd::Stop);
        self.data = Arc::default();
    }
    pub fn time(&self) -> f64 {
        (self.at.load(Ordering::Relaxed).min(self.data.len()) / 2) as f64 / RATE as f64
    }
    pub fn duration(&self) -> f64 {
        seconds(&self.data)
    }
    pub fn ended(&self) -> bool {
        self.at.load(Ordering::Relaxed) >= self.data.len()
    }
}

fn seconds(data: &[i16]) -> f64 {
    (data.len() / 2) as f64 / RATE as f64
}

/// Mono, low rate, with the bass turned down: what is left has sharper edges. Silence before the start.
fn passage(data: &[i16], from: f64, length: f64) -> Option<Vec<f32>> {
    const LOW: f64 = 11025.0;
    let step = RATE as f64 / LOW;
    let count = (length * LOW) as usize + 1;
    let lead = ((-from).max(0.0) * LOW) as usize;
    let start = from.max(0.0) * RATE as f64;
    let frames = data.len() / 2;
    if lead >= count || start + ((count - lead + 1) as f64) * step >= frames as f64 {
        return None;
    }
    let mut out = vec![0f32; count];
    for (k, v) in out.iter_mut().enumerate().skip(lead) {
        let i = (start + (k - lead) as f64 * step) as usize;
        let j = ((start + (k - lead + 1) as f64 * step) as usize).min(frames);
        if i >= j {
            break;
        }
        let sum: f32 = data[i * 2..j * 2].iter().map(|&s| s as f32 / 32768.0).sum();
        *v = sum / ((j - i) * 2) as f32;
    }
    Some(out.windows(2).map(|w| w[1] - 0.95 * w[0]).collect())
}

/// The fingerprint places a moment within a couple of tenths of a second: the waveforms do the rest.
/// Returns the seconds to add to `guess`, or None when the two passages are not the same sound.
pub fn refine(now: &[i16], t: f64, other: &[i16], guess: f64) -> Option<f64> {
    const LONG: f64 = 1.5;
    const REACH: f64 = 0.45;
    if t < 0.0 {
        return None;
    }
    let x = passage(now, t, LONG)?;
    let y = passage(other, guess - REACH, LONG + 2.0 * REACH)?;
    let n = x.len();
    if y.len() <= n {
        return None;
    }
    let energy = |v: &[f32]| v.iter().map(|&a| (a * a) as f64).sum::<f64>();
    let ex = energy(&x);
    if ex <= 1e-4 {
        return None;
    }
    let (mut ey, mut best, mut at) = (energy(&y[..n]), 0.0, 0);
    for k in 0..=y.len() - n {
        let c: f32 = x.iter().zip(&y[k..k + n]).map(|(a, b)| a * b).sum();
        let v = c as f64 / (ex * ey.max(1e-6)).sqrt();
        if v > best {
            best = v;
            at = k;
        }
        if k + n < y.len() {
            ey += (y[k + n] * y[k + n]) as f64 - (y[k] * y[k]) as f64;
        }
    }
    (best > 0.5).then(|| at as f64 / 11025.0 - REACH)
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn alignment_finds_the_shift_between_two_copies() {
        let mut seed = 1u32;
        let noise: Vec<i16> = (0..RATE as usize * 6)
            .flat_map(|_| {
                seed = seed.wrapping_mul(1664525).wrapping_add(1013904223);
                let v = (seed >> 18) as i16 - 8192;
                [v, v]
            })
            .collect();
        // The other copy starts 0.2 s late.
        let mut late = vec![0i16; (0.2 * RATE as f64) as usize * 2];
        late.extend(&noise);
        let shift = refine(&noise, 2.0, &late, 2.0).expect("same sound");
        assert!((shift - 0.2).abs() < 0.001, "{shift}");
    }
}
