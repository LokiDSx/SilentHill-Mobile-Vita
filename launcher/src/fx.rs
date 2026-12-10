//! Generated textures for the launcher's look: drifting fog, film grain, vignette, rusted metal.
use eframe::egui::{self, Color32, ColorImage, TextureHandle, TextureOptions, TextureWrapMode};

pub struct Fx {
    pub fog: TextureHandle,
    pub grain: Vec<TextureHandle>,
    pub vignette: TextureHandle,
    pub rust: TextureHandle,
}

fn hash(x: i32, y: i32, s: u32) -> f32 {
    let mut h = (x as u32).wrapping_mul(374761393) ^ (y as u32).wrapping_mul(668265263) ^ s.wrapping_mul(2246822519);
    h = (h ^ (h >> 13)).wrapping_mul(1274126177);
    ((h ^ (h >> 16)) & 0xFFFF) as f32 / 65535.0
}
/// tileable value noise with period `p`
fn vnoise(x: f32, y: f32, p: i32, s: u32) -> f32 {
    let (xi, yi) = (x.floor() as i32, y.floor() as i32);
    let (fx, fy) = (x - xi as f32, y - yi as f32);
    let sm = |t: f32| t * t * (3.0 - 2.0 * t);
    let g = |a: i32, b: i32| hash(a.rem_euclid(p), b.rem_euclid(p), s);
    let (a, b, c, d) = (g(xi, yi), g(xi + 1, yi), g(xi, yi + 1), g(xi + 1, yi + 1));
    let (u, v) = (sm(fx), sm(fy));
    a + (b - a) * u + (c - a) * v + (a - b - c + d) * u * v
}

impl Fx {
    pub fn new(ctx: &egui::Context) -> Self {
        let repeat = TextureOptions { wrap_mode: TextureWrapMode::Repeat, ..TextureOptions::LINEAR };
        // fog: soft fractal noise, white with varying transparency
        let n = 256usize;
        let mut fog = Vec::with_capacity(n * n * 4);
        for y in 0..n { for x in 0..n {
            let (fx, fy) = (x as f32 / n as f32, y as f32 / n as f32);
            let mut v = 0.0; let mut amp = 0.55; let mut per = 4;
            for o in 0..5 { v += vnoise(fx * per as f32, fy * per as f32, per, 11 + o) * amp; amp *= 0.5; per *= 2; }
            let a = ((v - 0.38) * 2.2).clamp(0.0, 1.0);
            fog.extend_from_slice(&[255, 255, 255, (a * 255.0) as u8]);
        } }
        let fog = ctx.load_texture("fog", ColorImage::from_rgba_unmultiplied([n, n], &fog), repeat);
        // film grain: a few frames of random specks
        let g = 160usize;
        let grain = (0..6).map(|k| {
            let mut px = Vec::with_capacity(g * g * 4);
            for y in 0..g { for x in 0..g {
                let h = hash(x as i32, y as i32, 900 + k);
                let v = if h > 0.5 { 255 } else { 0 };
                let a = ((h - 0.5).abs() * 2.0).powf(3.0) * 255.0;
                px.extend_from_slice(&[v, v, v, a as u8]);
            } }
            ctx.load_texture(format!("grain{k}"), ColorImage::from_rgba_unmultiplied([g, g], &px), repeat)
        }).collect();
        // vignette
        let v = 256usize;
        let mut vg = Vec::with_capacity(v * v * 4);
        for y in 0..v { for x in 0..v {
            let (dx, dy) = (x as f32 / v as f32 - 0.5, y as f32 / v as f32 - 0.5);
            let r = (dx * dx + dy * dy).sqrt() / 0.7071;
            let a = (r.powf(2.2) * 1.15).clamp(0.0, 1.0);
            vg.extend_from_slice(&[0, 0, 0, (a * 255.0) as u8]);
        } }
        let vignette = ctx.load_texture("vignette", ColorImage::from_rgba_unmultiplied([v, v], &vg), TextureOptions::LINEAR);
        // rusted metal plate
        let r = 128usize;
        let mut rs = Vec::with_capacity(r * r * 4);
        for y in 0..r { for x in 0..r {
            let (fx, fy) = (x as f32 / r as f32, y as f32 / r as f32);
            let base = vnoise(fx * 16.0, fy * 16.0, 16, 31) * 0.5 + vnoise(fx * 64.0, fy * 64.0, 64, 37) * 0.5;
            let streak = vnoise(fx * 4.0, fy * 64.0, 64, 41);
            let rust = ((vnoise(fx * 8.0, fy * 8.0, 8, 53) * 0.6 + vnoise(fx * 32.0, fy * 32.0, 32, 59) * 0.4 - 0.52) * 2.2).clamp(0.0, 1.0);
            let spot = if hash(x as i32, y as i32, 77) > 0.99 { 0.35 } else { 0.0 };
            let l = 0.075 + base * 0.07 + streak * 0.035;
            let (cr, cg, cb) = (l + rust * 0.11 + spot * 0.06, l * 0.93 + rust * 0.035, l * 0.88 + rust * 0.01);
            rs.extend_from_slice(&[(cr * 255.0) as u8, (cg * 255.0) as u8, (cb * 255.0) as u8, 255]);
        } }
        let rust = ctx.load_texture("rust", ColorImage::from_rgba_unmultiplied([r, r], &rs), repeat);
        Fx { fog, grain, vignette, rust }
    }
}

pub const INK: Color32 = Color32::from_rgb(214, 206, 190);       // ash white
pub const DIM: Color32 = Color32::from_rgb(120, 112, 100);
pub const BLOOD: Color32 = Color32::from_rgb(150, 24, 16);
pub const BLOOD_HI: Color32 = Color32::from_rgb(196, 44, 30);
pub const BG: Color32 = Color32::from_rgb(9, 8, 8);
