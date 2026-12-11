//! Bindings to the game engines: the same C code that runs on the PSP.
//! Orphan: engine/src. The Escape: escape/src (a small Java VM that runs the game's own code).
use std::ffi::{c_char, c_int, CString};
use std::path::Path;
use std::sync::atomic::{AtomicBool, Ordering};

pub const W: usize = 480;
pub const H: usize = 272;

pub const B_UP: u32 = 1;
pub const B_DOWN: u32 = 2;
pub const B_LEFT: u32 = 4;
pub const B_RIGHT: u32 = 8;
pub const B_CROSS: u32 = 16;
pub const B_CIRCLE: u32 = 32;
pub const B_TRI: u32 = 64;
pub const B_SQUARE: u32 = 128;
pub const B_START: u32 = 256;
pub const B_SELECT: u32 = 512;
pub const B_L: u32 = 1024;
pub const B_R: u32 = 2048;

#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub enum Game { Orphan, Escape }

impl Game {
    pub fn idx(self) -> usize { match self { Game::Orphan => 0, Game::Escape => 1 } }
    pub fn title(self) -> &'static str { match self { Game::Orphan => "Silent Hill: Orphan", Game::Escape => "Silent Hill: The Escape" } }
}

#[repr(C)]
#[derive(Clone, Copy, Default)]
pub struct Pad {
    pub pressed: u32,
    pub held: u32,
    pub lx: c_int,
    pub ly: c_int,
}

unsafe extern "C" {
    fn ui_init(dir: *const c_char) -> c_int;
    fn ui_frame(fb: *mut u32, stride: c_int, pad: *const Pad, ms: u32);
    fn esc_init(dir: *const c_char) -> c_int;
    fn esc_frame(fb: *mut u32, stride: c_int, pad: *const Pad, ms: u32);
    fn esc_finished() -> c_int;
    fn esc_sound_reset();
    fn esc_shutdown();
    fn sound_init();
    fn sound_stop();
    fn sound_enable(on: c_int);
    fn sound_render(out: *mut i16, frames: c_int);
}

/// A running game. Each engine keeps global state, so each game can be started once per process.
pub struct Engine {
    game: Game,
    fb: Vec<u32>,
}

static SOUND: AtomicBool = AtomicBool::new(false);
static STARTED: [AtomicBool; 2] = [AtomicBool::new(false), AtomicBool::new(false)];

impl Engine {
    /// `dir` is a game folder built by `data::build_data` (same layout as on the memory stick).
    pub fn start(game: Game, dir: &Path) -> Result<Engine, String> {
        if STARTED[game.idx()].swap(true, Ordering::SeqCst) {
            return Err("the game is already running".into());
        }
        let c = CString::new(dir.to_string_lossy().as_bytes()).map_err(|e| e.to_string())?;
        if !SOUND.swap(true, Ordering::SeqCst) { unsafe { sound_init() }; }
        let r = unsafe { match game { Game::Orphan => ui_init(c.as_ptr()), Game::Escape => esc_init(c.as_ptr()) } };
        if r != 0 {
            STARTED[game.idx()].store(false, Ordering::SeqCst);
            return Err(format!("the game data could not be loaded (code {r})"));
        }
        Ok(Engine { game, fb: vec![0xFF000000; W * H] })
    }

    /// Called when switching back to this game: the other game may have used the sound engine.
    pub fn resume(&mut self, dir: &Path) {
        unsafe { sound_stop() };
        let on = match self.game {
            Game::Escape => { unsafe { esc_sound_reset() }; true }
            // Orphan keeps its Sound option in settings.dat ("<screen> <sound>")
            Game::Orphan => std::fs::read_to_string(dir.join("settings.dat")).ok()
                .and_then(|s| s.split_whitespace().nth(1).map(|v| v != "0")).unwrap_or(true),
        };
        unsafe { sound_enable(on as c_int) };
    }

    /// The game asked to quit (The Escape's Exit menu item).
    pub fn finished(&self) -> bool { self.game == Game::Escape && unsafe { esc_finished() } != 0 }

    /// Stop the game and free it so it can be started again (The Escape only; Orphan keeps running).
    pub fn shutdown(self) {
        if self.game == Game::Escape {
            unsafe { esc_shutdown() };
            STARTED[Game::Escape.idx()].store(false, Ordering::SeqCst);
        }
    }

    /// Run one frame. Returns the frame as RGBA bytes (480x272).
    pub fn frame(&mut self, pad: &Pad, ms: u32) -> &[u8] {
        unsafe { match self.game {
            Game::Orphan => ui_frame(self.fb.as_mut_ptr(), W as c_int, pad, ms),
            Game::Escape => esc_frame(self.fb.as_mut_ptr(), W as c_int, pad, ms),
        } };
        // the engines write 0xAABBGGRR words, which are R,G,B,A bytes in memory on little-endian CPUs
        unsafe { std::slice::from_raw_parts(self.fb.as_ptr() as *const u8, W * H * 4) }
    }
}

/// Fill `out` (interleaved stereo, 44100 Hz) with the game's sound. Safe to call from the audio thread.
pub fn render_sound(out: &mut [i16]) {
    if SOUND.load(Ordering::SeqCst) {
        unsafe { sound_render(out.as_mut_ptr(), (out.len() / 2) as c_int) };
    } else {
        out.fill(0);
    }
}
