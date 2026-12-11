//! Orphan launcher: play Silent Hill: Orphan (2007 mobile) on PC, or install it to a PSP,
//! from your own copy of the game's .jar. Unofficial fan project; not affiliated with Konami.
#![cfg_attr(all(windows, not(debug_assertions)), windows_subsystem = "windows")]

mod app;
mod art;
mod audio;
mod data;
mod engine;
mod fx;
mod pbp;
mod synth;

use std::path::{Path, PathBuf};

fn usage() -> ! {
    eprintln!("orphan-launcher                         open the launcher
orphan-launcher <game.jar>              open the launcher with this .jar
orphan-launcher --install-psp <game.jar> <memory stick or folder> [--cover picture]
orphan-launcher --build-data <game.jar> <folder> [--cover picture]
orphan-launcher --render-audio <out.wav> [seconds]
orphan-launcher --screenshot <out.png> <frames> [--jar game.jar] [--play]");
    std::process::exit(2)
}

fn window_icon() -> eframe::egui::IconData {
    // an original mark: a rust-red ring in the fog
    let n = 64u32;
    let mut rgba = Vec::with_capacity((n * n * 4) as usize);
    for y in 0..n { for x in 0..n {
        let (dx, dy) = (x as f32 - 31.5, y as f32 - 31.5);
        let r = (dx * dx + dy * dy).sqrt();
        let ring = (1.0 - ((r - 21.0).abs() / 5.0)).clamp(0.0, 1.0);
        let fog = (1.0 - r / 32.0).clamp(0.0, 1.0) * 0.35;
        let a = (ring.max(fog) * 255.0) as u8;
        let (cr, cg, cb) = if ring > fog { (170u8, 30u8, 20u8) } else { (200, 196, 188) };
        rgba.extend_from_slice(&[cr, cg, cb, a]);
    } }
    eframe::egui::IconData { rgba, width: n, height: n }
}

fn main() {
    let a: Vec<String> = std::env::args().collect();
    let cover_arg = |a: &[String]| a.iter().position(|s| s == "--cover").and_then(|i| a.get(i + 1)).and_then(|p| image::open(p).ok());
    let open = |p: &str| data::Jar::open(Path::new(p)).unwrap_or_else(|e| { eprintln!("{e}"); std::process::exit(1) });
    let mut opt = app::Options { jar: None, screenshot: None, autoplay: false, cover: None };
    match a.get(1).map(|s| s.as_str()) {
        Some("--install-psp") if a.len() >= 4 => {
            match open(&a[2]).install_psp(Path::new(&a[3]), cover_arg(&a).as_ref()) {
                Ok(d) => { println!("installed to {}", d.display()); return; }
                Err(e) => { eprintln!("{e}"); std::process::exit(1) }
            }
        }
        Some("--build-data") if a.len() >= 4 => {
            match open(&a[2]).build_data(Path::new(&a[3]), cover_arg(&a).as_ref()) {
                Ok(()) => { println!("game folder written to {}", a[3]); return; }
                Err(e) => { eprintln!("{e}"); std::process::exit(1) }
            }
        }
        Some("--render-audio") if a.len() >= 3 => {
            let secs = a.get(3).and_then(|s| s.parse().ok()).unwrap_or(20.0);
            audio::render_wav(Path::new(&a[2]), secs).unwrap_or_else(|e| { eprintln!("{e}"); std::process::exit(1) });
            return;
        }
        Some("--screenshot") if a.len() >= 4 => {
            opt.screenshot = Some((PathBuf::from(&a[2]), a[3].parse().unwrap_or(60)));
            if let Some(i) = a.iter().position(|s| s == "--jar") { opt.jar = a.get(i + 1).map(PathBuf::from); }
            if let Some(i) = a.iter().position(|s| s == "--cover") { opt.cover = a.get(i + 1).map(PathBuf::from); }
            opt.autoplay = a.iter().any(|s| s == "--play");
        }
        Some(s) if s.starts_with("--") => usage(),
        Some(p) => opt.jar = Some(PathBuf::from(p)),
        None => {}
    }
    let native = eframe::NativeOptions {
        viewport: eframe::egui::ViewportBuilder::default()
            .with_title("Silent Hill — unofficial PC & PSP launcher (Orphan, The Escape)")
            .with_inner_size([1000.0, 660.0])
            .with_min_inner_size([860.0, 580.0])
            .with_icon(window_icon())
            .with_drag_and_drop(true),
        ..Default::default()
    };
    if let Err(e) = eframe::run_native("orphan-launcher", native, Box::new(move |cc| Ok(Box::new(app::App::new(cc, opt))))) {
        eprintln!("{e}");
    }
}
