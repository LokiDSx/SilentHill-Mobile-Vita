//! The launcher window: import a .jar, play on PC, or install to a PSP.
use crate::data::{self, Jar};
use crate::engine::{self, Engine, Game, Pad};
use crate::fx::{self, Fx};
use crate::synth::Sfx;
use crate::audio::Audio;
use eframe::egui::{self, pos2, vec2, Align2, Color32, FontId, Id, Key, Pos2, Rect, Sense, Stroke, StrokeKind};
use image::DynamicImage;
use std::path::PathBuf;
use std::sync::{Arc, Mutex};
use std::time::Instant;

enum Done { Imported(Jar), Prepared(Game, PathBuf), Installed(PathBuf) }
type Job = Arc<Mutex<Option<Result<Done, String>>>>;

#[derive(PartialEq, Clone, Copy)]
enum Screen { Main, Transition, Playing }
#[derive(PartialEq, Clone, Copy)]
enum Tone { Info, Good, Bad }

pub struct Options { pub jar: Option<PathBuf>, pub screenshot: Option<(PathBuf, u32)>, pub autoplay: bool, pub cover: Option<PathBuf> }

pub struct App {
    fx: Fx,
    audio: Audio,
    jars: [Option<Arc<Jar>>; 2],
    sel: Game,
    last_played: Option<Game>,
    cover: Option<(String, Arc<DynamicImage>)>,
    targets: Vec<PathBuf>,
    target: Option<PathBuf>,
    status: String,
    tone: Tone,
    status_t: f64,
    job: Option<(Job, &'static str)>,
    screen: Screen,
    trans_t: f64,
    engines: [Option<Engine>; 2],
    game_dirs: [Option<PathBuf>; 2],
    playing: Game,
    exit_t: Option<f64>,
    game_tex: Option<egui::TextureHandle>,
    held_prev: u32,
    clock: Instant,
    show_help: bool,
    play_since: f64,
    hovered: Option<Id>,
    fullscreen: bool,
    frames: u32,
    shot: Option<(PathBuf, u32)>,
    autoplay: bool,
    #[cfg(windows)]
    pads: Option<gilrs::Gilrs>,
}

impl App {
    pub fn new(cc: &eframe::CreationContext<'_>, opt: Options) -> Self {
        let ctx = &cc.egui_ctx;
        ctx.set_visuals(egui::Visuals::dark());
        let targets = data::find_psp_drives();
        let mut app = App {
            fx: Fx::new(ctx),
            audio: Audio::start(),
            jars: [None, None],
            sel: Game::Orphan,
            last_played: None,
            cover: None,
            target: targets.first().cloned(),
            targets,
            status: "Tuning in…  drop your Silent Hill .jar (Orphan or The Escape) to begin.".into(),
            tone: Tone::Info,
            status_t: 0.0,
            job: None,
            screen: Screen::Main,
            trans_t: 0.0,
            engines: [None, None],
            game_dirs: [None, None],
            playing: Game::Orphan,
            exit_t: None,
            game_tex: None,
            held_prev: 0,
            clock: Instant::now(),
            show_help: false,
            play_since: 0.0,
            hovered: None,
            fullscreen: false,
            frames: 0,
            shot: opt.screenshot,
            autoplay: opt.autoplay,
            #[cfg(windows)]
            pads: gilrs::Gilrs::new().ok(),
        };
        if let Some(c) = opt.cover.and_then(|p| image::open(&p).ok().map(|i| (p, i))) {
            app.cover = Some((c.0.file_name().map(|n| n.to_string_lossy().to_string()).unwrap_or_default(), Arc::new(c.1)));
        }
        // games imported before are listed again
        for g in [Game::Escape, Game::Orphan] {
            if let Some(p) = data::remembered(g) {
                if let Ok(j) = Jar::open(&p) { if j.game == g { app.jars[g.idx()] = Some(Arc::new(j)); app.sel = g; } }
            }
        }
        if app.jars.iter().any(|j| j.is_some()) { app.say("Your games are waiting. Pick one above, or drop another .jar.", Tone::Info); }
        if let Some(p) = opt.jar {
            match Jar::open(&p) { Ok(j) => app.imported(j), Err(e) => app.say(&e, Tone::Bad) }
        }
        app
    }

    fn say(&mut self, s: &str, tone: Tone) { self.status = s.to_string(); self.tone = tone; self.status_t = 0.0; }

    fn imported(&mut self, j: Jar) {
        let g = j.game;
        data::remember(g, &j.path);
        self.jars[g.idx()] = Some(Arc::new(j));
        self.sel = g;
        self.say(&format!("{} — the town remembers you. Choose how to enter.", g.title()), Tone::Good);
    }

    fn run_job(&mut self, what: &'static str, f: impl FnOnce() -> Result<Done, String> + Send + 'static) {
        if self.job.is_some() { return; }
        let slot: Job = Arc::new(Mutex::new(None));
        let s2 = slot.clone();
        std::thread::spawn(move || { let r = f(); *s2.lock().unwrap() = Some(r); });
        self.job = Some((slot, what));
    }

    fn poll_job(&mut self) {
        let Some((slot, _)) = &self.job else { return };
        let Some(r) = slot.lock().unwrap().take() else { return };
        self.job = None;
        match r {
            Ok(Done::Imported(j)) => { self.audio.sfx(Sfx::Success); self.imported(j); }
            Ok(Done::Prepared(g, dir)) => {
                self.game_dirs[g.idx()] = Some(dir);
                self.playing = g;
                self.audio.sfx(Sfx::Siren);
                self.audio.set_static(0.55);
                self.screen = Screen::Transition; self.trans_t = 0.0;
                self.say("Something is waiting in the fog…", Tone::Info);
            }
            Ok(Done::Installed(dir)) => {
                self.audio.sfx(Sfx::Success);
                self.say(&format!("Installed to {} — eject the memory stick and look under Game.", dir.display()), Tone::Good);
            }
            Err(e) => { self.audio.sfx(Sfx::Error); self.say(&e, Tone::Bad); }
        }
    }

    fn import_path(&mut self, p: PathBuf) {
        self.say("Listening to the static…", Tone::Info);
        self.run_job("import", move || Jar::open(&p).map(Done::Imported));
    }

    fn pick_jar(&mut self) {
        #[cfg(windows)]
        if let Some(p) = rfd::FileDialog::new().add_filter("Silent Hill: Orphan or The Escape (.jar)", &["jar"]).set_title("Choose your .jar").pick_file() {
            self.import_path(p);
        }
        #[cfg(not(windows))]
        self.say("Drop the .jar onto this window.", Tone::Info);
    }

    fn pick_cover(&mut self) {
        #[cfg(windows)]
        if let Some(p) = rfd::FileDialog::new().add_filter("Pictures", &["png", "jpg", "jpeg", "webp"]).set_title("Choose a cover picture").pick_file() {
            match image::open(&p) {
                Ok(i) => { self.cover = Some((p.file_name().map(|n| n.to_string_lossy().to_string()).unwrap_or_default(), Arc::new(i))); self.say("Cover picture set.", Tone::Good); }
                Err(e) => { self.audio.sfx(Sfx::Error); self.say(&format!("That picture can't be opened: {e}"), Tone::Bad); }
            }
        }
    }

    fn pick_target(&mut self) {
        self.targets = data::find_psp_drives();
        #[cfg(windows)]
        if let Some(p) = rfd::FileDialog::new().set_title("Choose your memory stick (the drive with the PSP folder)").pick_folder() {
            self.target = Some(p);
        }
    }

    fn jar(&self) -> Option<Arc<Jar>> { self.jars[self.sel.idx()].clone() }

    fn play(&mut self) {
        let Some(jar) = self.jar() else { self.audio.sfx(Sfx::Error); self.say("First, bring the .jar.", Tone::Bad); return };
        let g = self.sel;
        if self.engines[g.idx()].is_some() {
            self.playing = g;
            self.audio.sfx(Sfx::Siren); self.audio.set_static(0.55);
            self.screen = Screen::Transition; self.trans_t = 0.0;
            return;
        }
        let cover = self.cover.as_ref().map(|c| c.1.clone());
        self.say("Preparing the town…", Tone::Info);
        self.run_job("play", move || {
            let dir = data::pc_data_dir(g);
            jar.build_data(&dir, cover.as_deref())?;
            Ok(Done::Prepared(g, dir))
        });
    }

    fn install(&mut self) {
        let Some(jar) = self.jar() else { self.audio.sfx(Sfx::Error); self.say("First, bring the .jar.", Tone::Bad); return };
        if self.target.is_none() { self.pick_target(); }
        let Some(root) = self.target.clone() else { self.audio.sfx(Sfx::Error); self.say("Connect your PSP (USB mode) or choose a folder.", Tone::Bad); return };
        let cover = self.cover.as_ref().map(|c| c.1.clone());
        self.say("Writing to the memory stick…", Tone::Info);
        self.run_job("install", move || jar.install_psp(&root, cover.as_deref()).map(Done::Installed));
    }

    /* -------------------------------------------------------------- drawing */
    fn background(&self, p: &egui::Painter, r: Rect, t: f32, fog_alpha: f32) {
        p.rect_filled(r, 0.0, fx::BG);
        let size = 700.0;
        for (k, (sx, sy, a)) in [(0.010f32, 0.004f32, 0.20f32), (-0.007, 0.002, 0.14), (0.004, -0.003, 0.10)].iter().enumerate() {
            let s = size * (1.0 + k as f32 * 0.45);
            let uv = Rect::from_min_size(pos2(t * sx + k as f32 * 0.37, t * sy + k as f32 * 0.21), vec2(r.width() / s, r.height() / s));
            let breathe = 0.8 + 0.2 * (t * 0.11 + k as f32).sin();
            p.image(self.fx.fog.id(), r, uv, Color32::from_white_alpha((a * fog_alpha * breathe * 255.0) as u8));
        }
    }

    fn overlay(&self, p: &egui::Painter, r: Rect, t: f32, grain: f32) {
        let k = ((t * 24.0) as usize) % self.fx.grain.len();
        let uv = Rect::from_min_size(pos2((t * 7.3).fract(), (t * 5.1).fract()), vec2(r.width() / 160.0, r.height() / 160.0));
        p.image(self.fx.grain[k].id(), r, uv, Color32::from_white_alpha((grain * 255.0) as u8));
        let mut y = r.top();
        while y < r.bottom() {
            p.line_segment([pos2(r.left(), y), pos2(r.right(), y)], Stroke::new(1.0, Color32::from_black_alpha(26)));
            y += 3.0;
        }
        p.image(self.fx.vignette.id(), r, Rect::from_min_max(pos2(0.0, 0.0), pos2(1.0, 1.0)), Color32::WHITE);
    }

    fn plate(&self, p: &egui::Painter, r: Rect, hot: f32) {
        let uv = Rect::from_min_size(pos2(r.left() / 128.0, r.top() / 128.0), vec2(r.width() / 128.0, r.height() / 128.0));
        p.image(self.fx.rust.id(), r, uv, Color32::from_gray(200));
        p.rect_filled(r, 2.0, Color32::from_black_alpha(90));
        p.rect_stroke(r, 2.0, Stroke::new(1.0, Color32::from_rgb(40, 30, 26)), StrokeKind::Outside);
        p.line_segment([r.left_top() + vec2(2.0, 1.0), r.right_top() + vec2(-2.0, 1.0)], Stroke::new(1.0, Color32::from_white_alpha(18)));
        if hot > 0.0 {
            p.rect_stroke(r.expand(1.0), 2.0, Stroke::new(1.5, fx::BLOOD_HI.gamma_multiply(hot)), StrokeKind::Outside);
        }
        for c in [r.left_top() + vec2(9.0, 9.0), r.right_top() + vec2(-9.0, 9.0), r.left_bottom() + vec2(9.0, -9.0), r.right_bottom() + vec2(-9.0, -9.0)] {
            p.circle_filled(c, 3.2, Color32::from_rgb(28, 22, 20));
            p.circle_filled(c + vec2(-0.8, -0.8), 1.2, Color32::from_rgb(96, 80, 70));
        }
    }

    fn spaced(&self, p: &egui::Painter, center: Pos2, text: &str, size: f32, spacing: f32, color: Color32) -> f32 {
        let font = FontId::proportional(size);
        let galleys: Vec<_> = text.chars().map(|c| p.layout_no_wrap(c.to_string(), font.clone(), color)).collect();
        let total: f32 = galleys.iter().map(|g| g.size().x).sum::<f32>() + spacing * (galleys.len().saturating_sub(1)) as f32;
        let mut x = center.x - total / 2.0;
        for g in galleys {
            let w = g.size().x; let h = g.size().y;
            p.galley(pos2(x, center.y - h / 2.0), g, color);
            x += w + spacing;
        }
        total
    }

    fn button(&mut self, ui: &mut egui::Ui, p: &egui::Painter, r: Rect, id: &str, label: &str, sub: &str, enabled: bool, t: f32) -> bool {
        let id = Id::unique(id);
        let resp = ui.interact(r, id, if enabled { Sense::click() } else { Sense::hover() });
        let hot = if enabled && resp.hovered() { 1.0 } else { 0.0 };
        if resp.hovered() && enabled && self.hovered != Some(id) { self.hovered = Some(id); self.audio.sfx(Sfx::Hover); }
        if !resp.hovered() && self.hovered == Some(id) { self.hovered = None; }
        self.plate(p, r, hot);
        let jitter = if hot > 0.0 && ((t * 13.0).sin() > 0.93) { 1.5 } else { 0.0 };
        let col = if !enabled { fx::DIM } else if hot > 0.0 { Color32::from_rgb(236, 226, 206) } else { fx::INK };
        let cy = if sub.is_empty() { r.center().y } else { r.center().y - 8.0 };
        if hot > 0.0 { self.spaced(p, pos2(r.center().x + 2.0 + jitter, cy + 1.0), label, 24.0, 6.0, fx::BLOOD.gamma_multiply(0.8)); }
        self.spaced(p, pos2(r.center().x + jitter, cy), label, 24.0, 6.0, col);
        if !sub.is_empty() {
            p.text(pos2(r.center().x, r.center().y + 16.0), Align2::CENTER_CENTER, sub, FontId::proportional(12.5), if enabled { fx::DIM } else { Color32::from_gray(70) });
        }
        if enabled && resp.clicked() { self.audio.sfx(Sfx::Click); return true; }
        false
    }

    fn small_link(&mut self, ui: &mut egui::Ui, p: &egui::Painter, pos: Pos2, id: &str, text: &str) -> bool {
        let g = p.layout_no_wrap(text.to_string(), FontId::proportional(13.0), fx::BLOOD_HI);
        let r = Rect::from_min_size(pos, g.size());
        let resp = ui.interact(r.expand(3.0), Id::unique(id), Sense::click());
        let col = if resp.hovered() { Color32::from_rgb(236, 90, 70) } else { fx::BLOOD_HI };
        p.text(pos, Align2::LEFT_TOP, text, FontId::proportional(13.0), col);
        if resp.hovered() { p.line_segment([r.left_bottom(), r.right_bottom()], Stroke::new(1.0, col)); }
        if resp.clicked() { self.audio.sfx(Sfx::Click); }
        resp.clicked()
    }

    fn main_screen(&mut self, ui: &mut egui::Ui, t: f32) {
        let r = ui.max_rect();
        let p = ui.painter().clone();
        self.background(&p, r, t, 1.0);

        // title: flickering, with a red ghost
        let ty = r.top() + r.height() * 0.15;
        let flick = ((t * 3.1).sin() * (t * 7.7).sin()).abs();
        let drop = if (t * 0.9).fract() > 0.97 { 0.35 } else { 1.0 };
        let gx = if (t * 2.3).fract() > 0.9 { (t * 91.0).sin() * 5.0 } else { 2.5 };
        let (big, size, sp, sub) = match self.sel {
            Game::Orphan => ("ORPHAN", 84.0, 18.0, "UNOFFICIAL  PC  &  PSP  PORT  OF  SILENT HILL: ORPHAN  (2007)"),
            Game::Escape => ("THE ESCAPE", 70.0, 10.0, "UNOFFICIAL  PC  &  PSP  PORT  OF  SILENT HILL: THE ESCAPE  (MOBILE)"),
        };
        self.spaced(&p, pos2(r.center().x + gx, ty + 2.0), big, size, sp, fx::BLOOD.gamma_multiply(0.55 + 0.3 * flick));
        self.spaced(&p, pos2(r.center().x, ty), big, size, sp, fx::INK.gamma_multiply(drop * (0.82 + 0.18 * flick)));
        self.spaced(&p, pos2(r.center().x, ty + 58.0), sub, 12.0, 1.5, fx::DIM);
        // game tabs
        let tabs = [(Game::Orphan, "ORPHAN"), (Game::Escape, "THE ESCAPE")];
        let tw = 150.0;
        for (k, (g, name)) in tabs.iter().enumerate() {
            let c = pos2(r.center().x + (k as f32 - 0.5) * (tw + 20.0), r.top() + 22.0);
            let tr = Rect::from_center_size(c, vec2(tw, 26.0));
            let id = Id::unique(("tab", k));
            let resp = ui.interact(tr, id, Sense::click());
            let on = self.sel == *g;
            let have = self.jars[g.idx()].is_some();
            if resp.hovered() && self.hovered != Some(id) { self.hovered = Some(id); self.audio.sfx(Sfx::Hover); }
            if !resp.hovered() && self.hovered == Some(id) { self.hovered = None; }
            let col = if on { fx::BLOOD_HI } else if resp.hovered() { fx::INK } else { fx::DIM };
            p.text(c, Align2::CENTER_CENTER, if have { name.to_string() } else { format!("{name}  ·  no .jar") }, FontId::proportional(13.0), col);
            if on { p.line_segment([pos2(tr.left() + 20.0, tr.bottom()), pos2(tr.right() - 20.0, tr.bottom())], Stroke::new(1.5, fx::BLOOD)); }
            if resp.clicked() && !on && self.job.is_none() { self.audio.sfx(Sfx::Click); self.sel = *g; self.say(&format!("{}{}", g.title(), if have { " — choose how to enter." } else { ": drop its .jar here." }), Tone::Info); }
        }
        p.line_segment([pos2(r.center().x - 170.0, ty + 76.0), pos2(r.center().x + 170.0, ty + 76.0)], Stroke::new(1.0, fx::BLOOD.gamma_multiply(0.8)));

        // plates
        let top = ty + 104.0;
        let bottom = r.bottom() - 92.0;
        let gap = 24.0;
        let left = Rect::from_min_max(pos2(r.left() + 40.0, top), pos2(r.center().x - gap / 2.0, bottom));
        let right = Rect::from_min_max(pos2(r.center().x + gap / 2.0, top), pos2(r.right() - 40.0, bottom));

        // I. THE GAME
        let dragging = ui.input(|i| !i.raw.hovered_files.is_empty());
        let resp = ui.interact(left, Id::unique("drop"), Sense::click());
        if resp.hovered() && self.hovered != Some(Id::unique("drop")) { self.hovered = Some(Id::unique("drop")); self.audio.sfx(Sfx::Hover); }
        if !resp.hovered() && self.hovered == Some(Id::unique("drop")) { self.hovered = None; }
        self.plate(&p, left, if dragging { 1.0 } else if resp.hovered() { 0.6 } else { 0.0 });
        p.text(left.left_top() + vec2(24.0, 22.0), Align2::LEFT_TOP, "I.   YOUR GAME", FontId::proportional(15.0), fx::BLOOD_HI);
        let zone = Rect::from_min_max(left.left_top() + vec2(24.0, 52.0), left.right_bottom() - vec2(24.0, 24.0));
        // dashed border
        let dash = |a: Pos2, b: Pos2| {
            let len = a.distance(b); let n = (len / 10.0) as i32; let d = (b - a) / len;
            for k in 0..n { if k % 2 == 0 { p.line_segment([a + d * (k as f32 * 10.0), a + d * ((k as f32 * 10.0 + 6.0).min(len))], Stroke::new(1.0, Color32::from_rgb(110, 60, 50))); } }
        };
        dash(zone.left_top(), zone.right_top()); dash(zone.right_top(), zone.right_bottom());
        dash(zone.right_bottom(), zone.left_bottom()); dash(zone.left_bottom(), zone.left_top());
        if let Some(j) = self.jar() {
            let name = j.path.file_name().map(|n| n.to_string_lossy().to_string()).unwrap_or_default();
            let i = &j.info;
            let c = zone.center();
            p.text(pos2(c.x, zone.top() + 26.0), Align2::CENTER_CENTER, &name, FontId::proportional(16.0), fx::INK);
            let lines = match j.game {
                Game::Orphan => [
                    format!("{} rooms   ·   {} scripts", i.rooms, i.scripts),
                    format!("{} pictures   ·   {} sound cues", i.images, i.sounds),
                    format!("text: {}", if i.english { "English" } else { "no English file found (original text will be shown)" }),
                ],
                Game::Escape => [
                    format!("{} mazes   ·   {} classes of game code", i.levels, i.classes),
                    format!("{} pictures   ·   {} music track", i.images, i.sounds),
                    "text: English   ·   shop items free".to_string(),
                ],
            };
            for (k, l) in lines.iter().enumerate() {
                p.text(pos2(c.x, zone.top() + 62.0 + k as f32 * 22.0), Align2::CENTER_CENTER, l, FontId::proportional(13.5), fx::DIM);
            }
            p.text(pos2(c.x, zone.bottom() - 22.0), Align2::CENTER_CENTER, "drop or click to choose another", FontId::proportional(12.0), Color32::from_gray(80));
        } else {
            let c = zone.center();
            let pulse = 0.6 + 0.4 * (t * 1.7).sin().abs();
            p.text(c - vec2(0.0, 16.0), Align2::CENTER_CENTER, "Drop your .jar here", FontId::proportional(20.0), fx::INK.gamma_multiply(pulse));
            p.text(c + vec2(0.0, 14.0), Align2::CENTER_CENTER, "or click to choose it", FontId::proportional(13.5), fx::DIM);
        }
        if resp.clicked() && self.job.is_none() { self.audio.sfx(Sfx::Click); self.pick_jar(); }

        // II. ENTER
        self.plate(&p, right, 0.0);
        p.text(right.left_top() + vec2(24.0, 22.0), Align2::LEFT_TOP, "II.   ENTER", FontId::proportional(15.0), fx::BLOOD_HI);
        let have = self.jar().is_some() && self.job.is_none();
        let bw = right.width() - 48.0;
        let b1 = Rect::from_min_size(right.left_top() + vec2(24.0, 52.0), vec2(bw, 62.0));
        let b2 = Rect::from_min_size(b1.left_bottom() + vec2(0.0, 14.0), vec2(bw, 62.0));
        let resume = self.engines[self.sel.idx()].is_some();
        if self.button(ui, &p, b1, "play", if resume { "RETURN" } else { "PLAY ON PC" }, if resume { "back to where you were" } else { "in this window" }, have, t) { self.play(); }
        let tname = self.target.as_ref().map(|t| t.display().to_string()).unwrap_or_else(|| "no PSP found".into());
        if self.button(ui, &p, b2, "install", "INSTALL TO PSP", &format!("memory stick: {tname}"), have, t) { self.install(); }
        let mut y = b2.bottom() + 18.0;
        let x = right.left() + 26.0;
        let vx = x + 118.0;
        p.text(pos2(x, y), Align2::LEFT_TOP, "Memory stick", FontId::proportional(13.0), fx::DIM);
        p.text(pos2(vx, y), Align2::LEFT_TOP, &tname, FontId::proportional(13.0), fx::INK);
        if self.small_link(ui, &p, pos2(right.right() - 90.0, y), "target", "change…") { self.pick_target(); }
        y += 24.0;
        let cname = self.cover.as_ref().map(|c| c.0.clone()).unwrap_or_else(|| "made from your game".into());
        p.text(pos2(x, y), Align2::LEFT_TOP, "Cover picture", FontId::proportional(13.0), fx::DIM);
        p.text(pos2(vx, y), Align2::LEFT_TOP, &cname, FontId::proportional(13.0), fx::INK);
        if self.cover.is_some() {
            if self.small_link(ui, &p, pos2(right.right() - 150.0, y), "uncover", "reset") { self.cover = None; }
        }
        if self.small_link(ui, &p, pos2(right.right() - 90.0, y), "cover", "choose…") { self.pick_cover(); }

        let st = if self.hovered.is_some() { 0.22 } else { 0.06 };
        if self.screen == Screen::Main { self.audio.set_static(st); }
        self.overlay(&p, r, t, if self.hovered.is_some() { 0.16 } else { 0.10 });

        // status line, like a radio dial
        let sy = r.bottom() - 62.0;
        let dot = 0.5 + 0.5 * (t * 4.0).sin();
        p.circle_filled(pos2(r.left() + 48.0, sy), 4.0, fx::BLOOD_HI.gamma_multiply(0.4 + 0.6 * dot));
        let col = match self.tone { Tone::Info => fx::INK, Tone::Good => Color32::from_rgb(170, 190, 150), Tone::Bad => Color32::from_rgb(220, 90, 70) };
        let busy = if self.job.is_some() { ["   ·", "   · ·", "   · · ·"][((t * 3.0) as usize) % 3] } else { "" };
        let glitch = if (t * 1.3).fract() > 0.985 { 3.0 } else { 0.0 };
        p.text(pos2(r.left() + 62.0 + glitch, sy), Align2::LEFT_CENTER, format!("{}{}", self.status, busy), FontId::proportional(14.0), col);
        p.text(pos2(r.right() - 40.0, sy), Align2::RIGHT_CENTER, "F1  controls", FontId::proportional(12.5), fx::DIM);
        p.text(pos2(r.center().x, r.bottom() - 26.0), Align2::CENTER_CENTER,
               "Unofficial fan project. Not made by, affiliated with, or endorsed by Konami. You need your own copy of the game.",
               FontId::proportional(11.5), Color32::from_gray(105));

    }

    fn help(&self, p: &egui::Painter, r: Rect) {
        let game = if self.screen == Screen::Playing { self.playing } else { self.sel };
        let escape = [
            ("Arrow keys / left stick", "move  (menus: left / right)"),
            ("Enter, Space or Z  (A)", "use item / OK  (PSP X)"),
            ("Backspace or X  (B)", "back, right on-screen button  (PSP O)"),
            ("Esc  (Start)", "menu, shop, left on-screen button"),
            ("Tab  (Back)", "turn the view sideways"),
            ("F11 / F10", "fullscreen / back to launcher"),
        ];
        let orphan = [
            ("Arrow keys / left stick", "move the cursor"),
            ("Enter, Space or Z  (A)", "act / continue  (PSP X)"),
            ("Backspace or X  (B)", "back / cancel  (PSP O)"),
            ("Shift  (X button)", "fast cursor  (PSP Square)"),
            ("I  (Y button)", "items, map  (PSP Triangle)"),
            ("Q  (LB)", "draw / holster gun  (PSP L)"),
            ("E  (RB)", "health drink  (PSP R)"),
            ("Esc  (Start)", "options: save, screen, sound"),
            ("Tab  (Back)", "screen size"),
            ("F11 / F10", "fullscreen / back to launcher"),
        ];
        let rows: &[(&str, &str)] = if game == Game::Escape { &escape } else { &orphan };
        let w = 560.0; let h = 52.0 + rows.len() as f32 * 24.0;
        let b = Rect::from_center_size(r.center(), vec2(w, h));
        p.rect_filled(b, 3.0, Color32::from_black_alpha(225));
        p.rect_stroke(b, 3.0, Stroke::new(1.0, fx::BLOOD), StrokeKind::Outside);
        p.text(b.center_top() + vec2(0.0, 22.0), Align2::CENTER_CENTER, "CONTROLS", FontId::proportional(16.0), fx::BLOOD_HI);
        for (k, (a, d)) in rows.iter().enumerate() {
            let y = b.top() + 52.0 + k as f32 * 24.0;
            p.text(pos2(b.left() + 24.0, y), Align2::LEFT_CENTER, *a, FontId::proportional(14.0), fx::INK);
            p.text(pos2(b.left() + 290.0, y), Align2::LEFT_CENTER, *d, FontId::proportional(14.0), fx::DIM);
        }
    }

    /* ---------------------------------------------------------------- game */
    fn pad(&mut self, ui: &egui::Ui) -> Pad {
        let mut held = 0u32;
        #[allow(unused_mut)]
        let (mut lx, mut ly) = (0i32, 0i32);
        ui.input(|i| {
            let k = |keys: &[Key]| keys.iter().any(|k| i.key_down(*k));
            if k(&[Key::ArrowUp]) { held |= engine::B_UP; }
            if k(&[Key::ArrowDown]) { held |= engine::B_DOWN; }
            if k(&[Key::ArrowLeft]) { held |= engine::B_LEFT; }
            if k(&[Key::ArrowRight]) { held |= engine::B_RIGHT; }
            if k(&[Key::Enter, Key::Space, Key::Z]) { held |= engine::B_CROSS; }
            if k(&[Key::Backspace, Key::X]) { held |= engine::B_CIRCLE; }
            if k(&[Key::I, Key::C]) { held |= engine::B_TRI; }
            if i.modifiers.shift { held |= engine::B_SQUARE; }
            if k(&[Key::Q]) { held |= engine::B_L; }
            if k(&[Key::E, Key::W]) { held |= engine::B_R; }
            if k(&[Key::Escape]) { held |= engine::B_START; }
            if k(&[Key::Tab]) { held |= engine::B_SELECT; }
        });
        #[cfg(windows)]
        if let Some(g) = self.pads.as_mut() {
            use gilrs::{Axis, Button};
            while g.next_event().is_some() {}
            for (_, gp) in g.gamepads() {
                let b = |x: Button| gp.is_pressed(x);
                if b(Button::DPadUp) { held |= engine::B_UP; }
                if b(Button::DPadDown) { held |= engine::B_DOWN; }
                if b(Button::DPadLeft) { held |= engine::B_LEFT; }
                if b(Button::DPadRight) { held |= engine::B_RIGHT; }
                if b(Button::South) { held |= engine::B_CROSS; }
                if b(Button::East) { held |= engine::B_CIRCLE; }
                if b(Button::West) { held |= engine::B_SQUARE; }
                if b(Button::North) { held |= engine::B_TRI; }
                if b(Button::LeftTrigger) { held |= engine::B_L; }
                if b(Button::RightTrigger) { held |= engine::B_R; }
                if b(Button::Start) { held |= engine::B_START; }
                if b(Button::Select) { held |= engine::B_SELECT; }
                let ax = gp.value(Axis::LeftStickX); let ay = gp.value(Axis::LeftStickY);
                if ax.abs() > 0.15 { lx = (ax * 127.0) as i32; }
                if ay.abs() > 0.15 { ly = (-ay * 127.0) as i32; }
            }
        }
        let pad = Pad { pressed: held & !self.held_prev, held, lx, ly };
        self.held_prev = held;
        pad
    }

    fn game_screen(&mut self, ui: &mut egui::Ui, t: f32) {
        let r = ui.max_rect();
        let p = ui.painter().clone();
        p.rect_filled(r, 0.0, Color32::BLACK);
        let pad = self.pad(ui);
        let ms = self.clock.elapsed().as_millis() as u32;
        let Some(eng) = self.engines[self.playing.idx()].as_mut() else { return };
        let rgba = eng.frame(&pad, ms);
        let img = egui::ColorImage::from_rgba_unmultiplied([engine::W, engine::H], rgba);
        match &mut self.game_tex {
            Some(tex) => tex.set(img, egui::TextureOptions::LINEAR),
            None => self.game_tex = Some(ui.ctx().load_texture("game", img, egui::TextureOptions::LINEAR)),
        }
        let s = (r.width() / engine::W as f32).min(r.height() / engine::H as f32);
        let dst = Rect::from_center_size(r.center(), vec2(engine::W as f32 * s, engine::H as f32 * s));
        if let Some(tex) = &self.game_tex {
            p.image(tex.id(), dst, Rect::from_min_max(pos2(0.0, 0.0), pos2(1.0, 1.0)), Color32::WHITE);
        }
        let since = t - self.play_since as f32;
        if since < 7.0 {
            let a = if since < 6.0 { 1.0 } else { 7.0 - since };
            let msg = "F1  controls      ·      F11  fullscreen      ·      F10  back to launcher";
            p.text(pos2(r.center().x, r.bottom() - 18.0), Align2::CENTER_CENTER, msg, FontId::proportional(13.0), fx::DIM.gamma_multiply(a));
        }
        if self.show_help { self.help(&p, r); }
    }

    fn enter_game(&mut self, t: f64) {
        let g = self.playing;
        let Some(dir) = self.game_dirs[g.idx()].clone() else { self.screen = Screen::Main; return };
        if self.engines[g.idx()].is_none() {
            match Engine::start(g, &dir) {
                Ok(e) => self.engines[g.idx()] = Some(e),
                Err(e) => { self.audio.sfx(Sfx::Error); self.say(&e, Tone::Bad); self.screen = Screen::Main; return; }
            }
        }
        if self.last_played != Some(g) {
            if let Some(e) = self.engines[g.idx()].as_mut() { e.resume(&dir); }
            self.last_played = Some(g);
        }
        self.screen = Screen::Playing;
        self.play_since = t;
        self.held_prev = u32::MAX;           // keys still held from the launcher don't count as presses
        self.audio.set_static(0.0);
        self.audio.set_game(true);
        self.say("Welcome back.", Tone::Info);
    }
}

impl eframe::App for App {
    fn ui(&mut self, ui: &mut egui::Ui, _frame: &mut eframe::Frame) {
        let ctx = ui.ctx().clone();
        let now = ctx.input(|i| i.time);
        let t = now as f32;
        self.frames += 1;
        self.status_t += ctx.input(|i| i.stable_dt) as f64;
        self.poll_job();

        // dropped files
        let dropped: Vec<PathBuf> = ctx.input(|i| i.raw.dropped_files.iter().map(|f| f.path().to_path_buf()).filter(|p| !p.as_os_str().is_empty()).collect());
        if let Some(p) = dropped.into_iter().next() {
            if self.screen == Screen::Main {
                let is_img = p.extension().map(|e| ["png", "jpg", "jpeg", "webp"].contains(&e.to_string_lossy().to_lowercase().as_str())).unwrap_or(false);
                if is_img {
                    match image::open(&p) {
                        Ok(i) => { self.cover = Some((p.file_name().map(|n| n.to_string_lossy().to_string()).unwrap_or_default(), Arc::new(i))); self.audio.sfx(Sfx::Success); self.say("Cover picture set.", Tone::Good); }
                        Err(_) => { self.audio.sfx(Sfx::Error); self.say("That picture can't be opened.", Tone::Bad); }
                    }
                } else { self.import_path(p); }
            }
        }
        if ctx.input(|i| i.key_pressed(Key::F1)) { self.show_help = !self.show_help; }
        if ctx.input(|i| i.key_pressed(Key::F11)) { self.fullscreen = !self.fullscreen; ctx.send_viewport_cmd(egui::ViewportCommand::Fullscreen(self.fullscreen)); }
        if self.screen == Screen::Playing && ctx.input(|i| i.key_pressed(Key::F10)) {
            self.screen = Screen::Main; self.audio.set_game(false); self.say("You stepped out of the fog. Choose RETURN to go back.", Tone::Info);
        }
        if self.screen == Screen::Playing && self.engines[self.playing.idx()].as_ref().map(|e| e.finished()).unwrap_or(false) {
            // The Escape's Exit item: show its goodbye for a moment, then back to the launcher
            let since = *self.exit_t.get_or_insert(now);
            if now - since > 2.0 {
                self.exit_t = None;
                if let Some(e) = self.engines[self.playing.idx()].take() { e.shutdown(); }
                self.last_played = None;
                self.screen = Screen::Main; self.audio.set_game(false);
                self.say("You escaped. For now.", Tone::Info);
            }
        }
        if self.autoplay && self.jar().is_some() && self.screen == Screen::Main && self.job.is_none() && self.engines[self.sel.idx()].is_none() && self.game_dirs[self.sel.idx()].is_none() {
            self.autoplay = false; self.play();
        }

        match self.screen {
            Screen::Main => { self.main_screen(ui, t); if self.show_help { let r = ui.max_rect(); let p = ui.painter().clone(); self.help(&p, r); } }
            Screen::Transition => {
                self.main_screen(ui, t);
                self.trans_t += ctx.input(|i| i.stable_dt) as f64;
                let a = (self.trans_t / 2.4).min(1.0) as f32;
                let r = ui.max_rect();
                let p = ui.painter().clone();
                p.rect_filled(r, 0.0, Color32::from_black_alpha((a * 255.0) as u8));
                if self.trans_t > 2.6 { self.enter_game(now); }
            }
            Screen::Playing => self.game_screen(ui, t),
        }

        if let Some((path, at)) = self.shot.clone() {
            if self.frames == at {
                ctx.request_screenshot(move |img| {
                    let [w, h] = img.resolution();
                    let mut buf = Vec::with_capacity(w * h * 4);
                    for c in img.pixels() { buf.extend_from_slice(&c.to_array()); }
                    if let Some(im) = image::RgbaImage::from_raw(w as u32, h as u32, buf) { let _ = im.save(&path); }
                    std::process::exit(0);
                });
            }
        }
        ctx.request_repaint();
    }
}
