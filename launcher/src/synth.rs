//! The launcher's own soundtrack and sound effects, generated in code (nothing sampled):
//! a slow drone, a detuned music box wandering through a minor scale, radio static,
//! distant metal clangs, interface clicks, a chime, an error buzz and an air-raid siren.
use std::f32::consts::TAU;

#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub enum Sfx { Hover, Click, Success, Error, Siren }

struct Rng(u32);
impl Rng {
    fn next(&mut self) -> f32 { self.0 = self.0.wrapping_mul(1664525).wrapping_add(1013904223); ((self.0 >> 9) & 0xFFFF) as f32 / 32768.0 - 1.0 }
    fn unit(&mut self) -> f32 { (self.next() + 1.0) * 0.5 }
}

/// A decaying set of sine partials (bells, clangs, music box, chime).
struct Partial { f: f32, ph: f32, amp: f32, decay: f32 }
struct Strike { parts: Vec<Partial>, t: f32, gain: f32, lp: f32, lp_k: f32 }

struct Reverb { combs: Vec<(Vec<f32>, usize, f32)>, aps: Vec<(Vec<f32>, usize)> }
impl Reverb {
    fn new(sr: f32, spread: usize) -> Self {
        let k = sr / 44100.0;
        let cl = [1557, 1617, 1491, 1422, 1277, 1356];
        let al = [225, 556, 441];
        Reverb {
            combs: cl.iter().map(|&l| (vec![0.0; ((l + spread) as f32 * k) as usize], 0, 0.0)).collect(),
            aps: al.iter().map(|&l| (vec![0.0; ((l + spread / 2) as f32 * k) as usize], 0)).collect(),
        }
    }
    fn tick(&mut self, x: f32) -> f32 {
        let mut out = 0.0;
        for (buf, i, lp) in self.combs.iter_mut() {
            let y = buf[*i];
            *lp = y * 0.6 + *lp * 0.4;
            buf[*i] = x + *lp * 0.84;
            *i = (*i + 1) % buf.len();
            out += y;
        }
        out /= self.combs.len() as f32;
        for (buf, i) in self.aps.iter_mut() {
            let b = buf[*i];
            let y = -out + b;
            buf[*i] = out + b * 0.5;
            *i = (*i + 1) % buf.len();
            out = y;
        }
        out
    }
}

pub struct Synth {
    sr: f32,
    rng: Rng,
    t: f64,
    // drone
    dph: [f32; 4], dlp: f32,
    // music box
    next_note: f32, step: i32, strikes: Vec<Strike>,
    // static
    pub static_target: f32, static_lvl: f32, crackle: f32, sbp: f32, shp: f32,
    // clangs
    next_clang: f32,
    // siren
    siren_t: f32, siren_on: bool, siren_ph: f32,
    // error buzz
    buzz_t: f32, buzz_ph: f32,
    rev_l: Reverb, rev_r: Reverb,
    pub master: f32, master_target: f32,
}

const SCALE: [f32; 8] = [0.0, 2.0, 3.0, 5.0, 7.0, 8.0, 11.0, 12.0]; // harmonic minor

impl Synth {
    pub fn new(sr: f32) -> Self {
        Synth {
            sr, rng: Rng(0x5117_0F09), t: 0.0,
            dph: [0.0; 4], dlp: 0.0,
            next_note: 1.5, step: 4, strikes: Vec::new(),
            static_target: 0.06, static_lvl: 0.0, crackle: 0.0, sbp: 0.0, shp: 0.0,
            next_clang: 6.0,
            siren_t: 0.0, siren_on: false, siren_ph: 0.0,
            buzz_t: 99.0, buzz_ph: 0.0,
            rev_l: Reverb::new(sr, 0), rev_r: Reverb::new(sr, 23),
            master: 0.0, master_target: 1.0,
        }
    }

    /// 0 = silent (while the game is playing), 1 = full.
    pub fn set_volume(&mut self, v: f32) { self.master_target = v; }

    pub fn play(&mut self, s: Sfx) {
        match s {
            Sfx::Hover => { self.static_lvl = self.static_lvl.max(0.35); self.crackle = 1.0; }
            Sfx::Click => {
                let f = 240.0 + self.rng.unit() * 40.0;
                self.strike(f, &[(1.0, 1.0, 0.18), (2.32, 0.6, 0.12), (4.25, 0.45, 0.08), (6.63, 0.3, 0.06)], 0.45, 0.5);
                self.static_lvl = self.static_lvl.max(0.5);
            }
            Sfx::Success => {
                self.strike(110.0, &[(1.0, 1.0, 3.5), (1.5, 0.5, 3.0), (2.0, 0.35, 2.4), (2.76, 0.25, 1.6)], 0.6, 0.12);
                self.strike(220.0 * 1.0595, &[(1.0, 0.5, 2.5), (2.0, 0.2, 1.5)], 0.25, 0.2);
            }
            Sfx::Error => { self.buzz_t = 0.0; self.static_lvl = 0.8; }
            Sfx::Siren => { self.siren_on = true; self.siren_t = 0.0; }
        }
    }

    fn strike(&mut self, f: f32, parts: &[(f32, f32, f32)], gain: f32, brightness: f32) {
        if self.strikes.len() > 24 { self.strikes.remove(0); }
        let parts = parts.iter().map(|&(r, a, d)| Partial { f: f * r, ph: 0.0, amp: a, decay: d }).collect();
        self.strikes.push(Strike { parts, t: 0.0, gain, lp: 0.0, lp_k: brightness });
    }

    fn music_box(&mut self) {
        // a wandering melody: mostly steps, sometimes a leap, sometimes a tritone shiver
        let r = self.rng.unit();
        self.step += if r < 0.35 { -1 } else if r < 0.7 { 1 } else if r < 0.85 { 2 } else { -2 };
        self.step = self.step.clamp(0, 14);
        let oct = self.step / 7; let deg = (self.step % 7) as usize;
        let semis = SCALE[deg] + 12.0 * oct as f32;
        let f = 440.0 * 2f32.powf((semis - 0.17) / 12.0); // a little flat: an old, tired music box
        self.strike(f, &[(1.0, 1.0, 2.2), (2.0, 0.12, 0.9), (4.03, 0.18, 0.5), (5.93, 0.05, 0.3)], 0.13, 0.35);
        if self.rng.unit() < 0.12 {
            let g = f * 2f32.powf(6.0 / 12.0);
            self.strike(g, &[(1.0, 0.6, 1.8), (4.03, 0.1, 0.4)], 0.08, 0.35);
        }
        self.next_note = 1.1 + self.rng.unit() * 2.4;
    }

    fn clang(&mut self) {
        let f = 150.0 + self.rng.unit() * 160.0;
        self.strike(f, &[(1.0, 1.0, 3.2), (2.32, 0.7, 2.6), (4.25, 0.5, 1.8), (6.63, 0.35, 1.2), (9.38, 0.2, 0.8)], 0.22, 0.06);
        self.next_clang = 9.0 + self.rng.unit() * 14.0;
    }

    /// Render interleaved stereo f32.
    pub fn render(&mut self, out: &mut [f32]) {
        let dt = 1.0 / self.sr;
        for fr in out.chunks_mut(2) {
            self.t += dt as f64;
            let t = self.t as f32;
            self.master += (self.master_target - self.master) * 0.00008;
            self.next_note -= dt; if self.next_note <= 0.0 { self.music_box(); }
            self.next_clang -= dt; if self.next_clang <= 0.0 { self.clang(); }

            // drone: A1, E2 and a quiet B-flat for unease, slowly breathing through a low-pass
            let freqs = [55.0, 82.41, 58.27, 110.2];
            let amps = [0.5, 0.32, 0.12, 0.1];
            let mut d = 0.0;
            for i in 0..4 {
                self.dph[i] += freqs[i] * (1.0 + 0.002 * (t * 0.13 + i as f32).sin()) * dt;
                if self.dph[i] >= 1.0 { self.dph[i] -= 1.0; }
                let saw = 2.0 * self.dph[i] - 1.0;
                d += saw * amps[i];
            }
            let cut = 0.004 + 0.003 * (0.5 + 0.5 * (t * 0.05 * TAU).sin());
            self.dlp += cut * (d - self.dlp);
            let drone = self.dlp * (0.55 + 0.45 * (0.5 + 0.5 * (t * 0.07 * TAU).sin())) * 1.6;

            // radio static
            self.static_lvl += (self.static_target - self.static_lvl) * 0.00012;
            let n = self.rng.next();
            self.sbp += 0.35 * (n - self.sbp - self.shp); self.shp += 0.35 * self.sbp;
            if self.rng.unit() > 0.9993 { self.crackle = 1.0; }
            self.crackle *= 0.9975;
            let stat = self.sbp * (self.static_lvl * 0.5 + self.crackle * 0.35 * self.static_lvl.max(0.15));

            // bells, clangs, music box, chime
            let mut bells = 0.0;
            for s in self.strikes.iter_mut() {
                let mut v = 0.0;
                for p in s.parts.iter_mut() {
                    p.ph += p.f * dt; if p.ph >= 1.0 { p.ph -= 1.0; }
                    v += (p.ph * TAU).sin() * p.amp * (-s.t / p.decay).exp();
                }
                s.lp += s.lp_k * (v - s.lp);
                let attack = (s.t * 400.0).min(1.0);
                bells += s.lp * s.gain * attack;
                s.t += dt;
            }
            self.strikes.retain(|s| s.t < 6.0);

            // siren: a slow rise and fall, far away
            let mut siren = 0.0;
            if self.siren_on {
                self.siren_t += dt;
                let st = self.siren_t;
                let up = 3.2; let hold = 1.0; let down = 3.6;
                let f = if st < up { 180.0 + 440.0 * (st / up).powf(0.7) }
                        else if st < up + hold { 620.0 }
                        else { 620.0 - 470.0 * ((st - up - hold) / down).min(1.0) };
                self.siren_ph += f * (1.0 + 0.006 * (st * 5.0 * TAU).sin()) * dt;
                if self.siren_ph >= 1.0 { self.siren_ph -= 1.0; }
                let w = (self.siren_ph * TAU).sin() + 0.35 * (self.siren_ph * 2.0 * TAU).sin() + 0.15 * (self.siren_ph * 3.0 * TAU).sin();
                let env = (st / 0.8).min(1.0) * if st > up + hold + down { (1.0 - (st - up - hold - down) / 1.5).max(0.0) } else { 1.0 };
                siren = w * env * 0.15;
                if st > up + hold + down + 1.5 { self.siren_on = false; }
            }

            // error buzz
            let mut buzz = 0.0;
            if self.buzz_t < 0.6 {
                self.buzz_ph += 61.0 * dt; if self.buzz_ph >= 1.0 { self.buzz_ph -= 1.0; }
                let sq = if self.buzz_ph < 0.5 { 1.0 } else { -1.0 };
                buzz = (sq * 0.5 + self.rng.next() * 0.2) * (1.0 - self.buzz_t / 0.6) * 0.25;
                self.buzz_t += dt;
            }

            let dry = drone * 0.30 + stat * 0.5 + bells + buzz;
            let send = drone * 0.05 + bells * 0.9 + siren * 1.2 + stat * 0.1;
            let l = dry + self.rev_l.tick(send) * 0.55 + siren * 0.35;
            let r = dry + self.rev_r.tick(send) * 0.55 + siren * 0.3;
            let m = self.master;
            fr[0] = (l * m).tanh() * 0.8;
            if fr.len() > 1 { fr[1] = (r * m).tanh() * 0.8; }
        }
    }
}
