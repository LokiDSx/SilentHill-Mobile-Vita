//! Bindings to the game engine (engine/src): the same C code that runs on the PSP.
use std::ffi::{c_char, c_int, CString};
use std::path::Path;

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
    fn sound_init();
    fn sound_render(out: *mut i16, frames: c_int);
}

/// The running game. Only one may exist per process (the engine keeps global state).
pub struct Engine {
    fb: Vec<u32>,
}

static STARTED: std::sync::atomic::AtomicBool = std::sync::atomic::AtomicBool::new(false);

impl Engine {
    /// `dir` is a game folder built by `data::build_data` (same layout as on the memory stick).
    pub fn start(dir: &Path) -> Result<Engine, String> {
        if STARTED.swap(true, std::sync::atomic::Ordering::SeqCst) {
            return Err("the game is already running".into());
        }
        let c = CString::new(dir.to_string_lossy().as_bytes()).map_err(|e| e.to_string())?;
        unsafe { sound_init() };
        let r = unsafe { ui_init(c.as_ptr()) };
        if r != 0 {
            return Err(format!("the game data could not be loaded (code {r})"));
        }
        Ok(Engine { fb: vec![0xFF000000; W * H] })
    }

    /// Run one frame. Returns the frame as RGBA bytes (480x272).
    pub fn frame(&mut self, pad: &Pad, ms: u32) -> &[u8] {
        unsafe { ui_frame(self.fb.as_mut_ptr(), W as c_int, pad, ms) };
        // the engine writes 0xAABBGGRR words, which are R,G,B,A bytes in memory on little-endian CPUs
        unsafe { std::slice::from_raw_parts(self.fb.as_ptr() as *const u8, W * H * 4) }
    }
}

/// Fill `out` (interleaved stereo, 44100 Hz) with the game's sound. Safe to call from the audio thread.
pub fn render_sound(out: &mut [i16]) {
    if STARTED.load(std::sync::atomic::Ordering::SeqCst) {
        unsafe { sound_render(out.as_mut_ptr(), (out.len() / 2) as c_int) };
    } else {
        out.fill(0);
    }
}
