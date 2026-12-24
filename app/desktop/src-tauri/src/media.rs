//! Covers (Artwork.swift) and spectrogram pictures (Windows.swift). SPDX-License-Identifier: MIT
use crate::engine::Engine;
use lofty::file::TaggedFileExt;
use std::sync::mpsc::{channel, Sender};
use std::sync::OnceLock;
use tauri::http::Response;
use tauri::UriSchemeResponder;

type Job = Box<dyn FnOnce() + Send>;

/// Reads covers one at a time, so that a slow disk is never asked for many files at once.
pub fn cover(path: impl FnOnce() -> Option<String> + Send + 'static, responder: UriSchemeResponder) {
    static QUEUE: OnceLock<Sender<Job>> = OnceLock::new();
    let queue = QUEUE.get_or_init(|| {
        let (tx, rx) = channel::<Job>();
        std::thread::spawn(move || rx.into_iter().for_each(|job| job()));
        tx
    });
    let _ = queue.send(Box::new(move || {
        let picture = path().and_then(|p| read(&p));
        let response = match picture {
            Some((mime, data)) => Response::builder().header("Content-Type", mime).header("Cache-Control", "no-store").body(data),
            None => Response::builder().status(404).body(Vec::new()),
        };
        responder.respond(response.expect("valid response"));
    }));
}

fn read(path: &str) -> Option<(String, Vec<u8>)> {
    let file = lofty::read_from_path(path).ok()?;
    let p = file.tags().iter().find_map(|t| t.pictures().first())?;
    let mime = p.mime_type().map(|m| m.as_str().to_string()).unwrap_or_else(|| "image/jpeg".into());
    Some((mime, p.data().to_vec()))
}

/// A header of three little endian u32 (width, height, sample rate), then RGBA pixels.
pub fn spectrogram(path: &str, fft: i32, log: bool) -> Result<Vec<u8>, String> {
    let (d, w, bins, rate) = Engine::spectrogram(path, fft)?;
    Ok(picture(&d, w, bins, rate, log))
}

fn picture(d: &[f32], w: usize, bins: usize, rate: i32, log: bool) -> Vec<u8> {
    const H: usize = 512;
    let top = rate as f64 / 2.0;
    let bin = |f: f64| (((if log { 40.0 * (top / 40.0).powf(f) / top } else { f }) * bins as f64) as usize).min(bins - 1);
    let mut out = Vec::with_capacity(12 + w * H * 4);
    for v in [w as u32, H as u32, rate as u32] {
        out.extend(v.to_le_bytes());
    }
    for y in 0..H {
        let lo = bin((H - 1 - y) as f64 / H as f64);
        let hi = lo.max(bin((H - y) as f64 / H as f64).saturating_sub(1));
        for x in 0..w {
            let v = d[x * bins + lo..=x * bins + hi].iter().fold(-200f32, |a, &b| a.max(b));
            let t = ((v + 115.0) / 100.0).clamp(0.0, 1.0);
            let blue = if t < 0.45 { t * 1.5 } else { (0.68 - (t - 0.45) * 1.6).max(0.0) + ((t - 0.85) * 4.0).max(0.0) };
            for c in [2.2 * t - 0.5, 2.4 * t - 1.25, blue] {
                out.push((255.0 * c.clamp(0.0, 1.0)) as u8);
            }
            out.push(255);
        }
    }
    out
}
