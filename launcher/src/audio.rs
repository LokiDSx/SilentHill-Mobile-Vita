//! Audio output: the launcher's soundtrack mixed with the game's own sound
//! (the engine renders 44100 Hz; it is resampled to whatever the sound card uses).
use crate::engine;
use crate::synth::{Sfx, Synth};
use std::sync::{Arc, Mutex};

pub struct Mixer {
    pub synth: Synth,
    sr: f32,
    engine_on: bool,
    engine_gain: f32,
    ebuf: Vec<i16>,
    epos: f64,
    tmp: Vec<f32>,
}

impl Mixer {
    pub fn new(sr: f32) -> Self {
        Mixer { synth: Synth::new(sr), sr, engine_on: false, engine_gain: 0.0, ebuf: vec![0; 2 * 1024], epos: 1024.0, tmp: Vec::new() }
    }
    fn engine_frame(&mut self) -> (f32, f32) {
        let step = 44100.0 / self.sr as f64;
        let n = self.ebuf.len() / 2;
        if self.epos + 1.0 >= n as f64 {
            // keep the last frame for interpolation, refill the rest
            let (l, r) = (self.ebuf[2 * (n - 1)], self.ebuf[2 * (n - 1) + 1]);
            engine::render_sound(&mut self.ebuf[2..]);
            self.ebuf[0] = l; self.ebuf[1] = r;
            self.epos -= (n - 1) as f64;
            if self.epos < 0.0 { self.epos = 0.0; }
        }
        let i = self.epos as usize; let f = (self.epos - i as f64) as f32;
        let a = |k: usize| self.ebuf[k] as f32 / 32768.0;
        let l = a(2 * i) * (1.0 - f) + a(2 * (i + 1)) * f;
        let r = a(2 * i + 1) * (1.0 - f) + a(2 * (i + 1) + 1) * f;
        self.epos += step;
        (l, r)
    }
    /// Fill an interleaved buffer with `ch` channels.
    pub fn render(&mut self, out: &mut [f32], ch: usize) {
        let frames = out.len() / ch.max(1);
        self.tmp.resize(frames * 2, 0.0);
        let mut tmp = std::mem::take(&mut self.tmp);
        self.synth.render(&mut tmp);
        for i in 0..frames {
            let target = if self.engine_on { 1.0 } else { 0.0 };
            self.engine_gain += (target - self.engine_gain) * 0.0005;
            let (mut l, mut r) = (tmp[2 * i], tmp[2 * i + 1]);
            if self.engine_on || self.engine_gain > 0.001 {
                let (el, er) = self.engine_frame();
                l += el * self.engine_gain; r += er * self.engine_gain;
            }
            match ch {
                1 => out[i] = (l + r) * 0.5,
                _ => { out[i * ch] = l; out[i * ch + 1] = r; for c in 2..ch { out[i * ch + c] = 0.0; } }
            }
        }
        self.tmp = tmp;
    }
}

pub struct Audio {
    pub mixer: Arc<Mutex<Mixer>>,
    #[cfg(windows)]
    _stream: Option<cpal::Stream>,
}

impl Audio {
    pub fn sfx(&self, s: Sfx) { if let Ok(mut m) = self.mixer.lock() { m.synth.play(s); } }
    pub fn set_static(&self, v: f32) { if let Ok(mut m) = self.mixer.lock() { m.synth.static_target = v; } }
    /// Game sound on (launcher music fades out) or off (launcher music fades in).
    pub fn set_game(&self, on: bool) {
        if let Ok(mut m) = self.mixer.lock() { m.engine_on = on; m.synth.set_volume(if on { 0.0 } else { 1.0 }); }
    }

    #[cfg(windows)]
    pub fn start() -> Audio {
        use cpal::traits::{DeviceTrait, HostTrait, StreamTrait};
        let host = cpal::default_host();
        let dev = host.default_output_device();
        let cfg = dev.as_ref().and_then(|d| d.default_output_config().ok());
        let sr = cfg.as_ref().map(|c| c.sample_rate() as f32).unwrap_or(48000.0);
        let mixer = Arc::new(Mutex::new(Mixer::new(sr)));
        let stream = (|| {
            let dev = dev?; let cfg = cfg?;
            let ch = cfg.channels() as usize;
            let m = mixer.clone();
            let err = |e| eprintln!("audio: {e}");
            let s = match cfg.sample_format() {
                cpal::SampleFormat::F32 => dev.build_output_stream(cfg.config(), move |o: &mut [f32], _| { if let Ok(mut m) = m.lock() { m.render(o, ch) } }, err, None),
                cpal::SampleFormat::I16 => {
                    let mut buf = Vec::new();
                    dev.build_output_stream(cfg.config(), move |o: &mut [i16], _| {
                        buf.resize(o.len(), 0.0f32);
                        if let Ok(mut m) = m.lock() { m.render(&mut buf, ch) }
                        for (d, s) in o.iter_mut().zip(&buf) { *d = (s.clamp(-1.0, 1.0) * 32767.0) as i16; }
                    }, err, None)
                }
                _ => {
                    let mut buf = Vec::new();
                    dev.build_output_stream(cfg.config(), move |o: &mut [u16], _| {
                        buf.resize(o.len(), 0.0f32);
                        if let Ok(mut m) = m.lock() { m.render(&mut buf, ch) }
                        for (d, s) in o.iter_mut().zip(&buf) { *d = ((s.clamp(-1.0, 1.0) * 32767.0) as i32 + 32768) as u16; }
                    }, err, None)
                }
            }.ok()?;
            s.play().ok()?;
            Some(s)
        })();
        Audio { mixer, _stream: stream }
    }

    #[cfg(not(windows))]
    pub fn start() -> Audio {
        // other systems: no live output in this build (sound can still be rendered to a file for testing)
        Audio { mixer: Arc::new(Mutex::new(Mixer::new(44100.0))) }
    }
}

/// Render the launcher soundtrack (with a few effects) to a WAV file, for testing.
pub fn render_wav(path: &std::path::Path, secs: f32) -> std::io::Result<()> {
    let sr = 44100.0;
    let mut m = Mixer::new(sr);
    let total = (secs * sr) as usize;
    let mut out = vec![0.0f32; total * 2];
    let block = 4410;
    for (k, chunk) in out.chunks_mut(block * 2).enumerate() {
        let t = k as f32 * 0.1;
        if (t - 2.0).abs() < 0.05 { m.synth.play(Sfx::Hover); }
        if (t - 3.0).abs() < 0.05 { m.synth.play(Sfx::Click); }
        if (t - 4.0).abs() < 0.05 { m.synth.play(Sfx::Success); }
        if (t - 6.0).abs() < 0.05 { m.synth.play(Sfx::Error); }
        if (t - 8.0).abs() < 0.05 { m.synth.play(Sfx::Siren); }
        m.render(chunk, 2);
    }
    let mut bytes = Vec::with_capacity(44 + out.len() * 2);
    let data_len = (out.len() * 2) as u32;
    for v in [0x46464952u32, 36 + data_len, 0x45564157, 0x20746d66, 16, 0x0002_0001, 44100, 44100 * 4, 0x0010_0004, 0x61746164, data_len] {
        bytes.extend_from_slice(&v.to_le_bytes());
    }
    for s in out { bytes.extend_from_slice(&((s.clamp(-1.0, 1.0) * 32767.0) as i16).to_le_bytes()); }
    std::fs::write(path, bytes)
}
