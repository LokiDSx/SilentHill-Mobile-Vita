//! Pictures the game folder needs, made on the user's machine from their own .jar
//! (or from a cover picture they choose). Nothing here ships with the launcher.
use image::{imageops, DynamicImage, ImageFormat, Rgba, RgbaImage};
use std::io::Cursor;

pub const FONT: &[u8] = include_bytes!("../assets/font.bin");
pub const ESC_FONT: &[u8] = include_bytes!("../assets/esc_font.bin");

pub fn png(img: &RgbaImage) -> Vec<u8> {
    let mut out = Vec::new();
    DynamicImage::ImageRgba8(img.clone()).write_to(&mut Cursor::new(&mut out), ImageFormat::Png).expect("png encode");
    out
}

/// The red KONAMI badge from the game's own logo file, doubled, with the white corner
/// to the right of its slanted edge removed (same steps as engine/tools/make_data.py).
pub fn konami_badge(logo_png: &[u8]) -> Option<RgbaImage> {
    let src = image::load_from_memory(logo_png).ok()?.to_rgba8();
    if src.width() < 122 || src.height() < 50 { return None; }
    let crop = imageops::crop_imm(&src, 0, 25, 122, 25).to_image();
    let mut im = imageops::resize(&crop, 244, 50, imageops::FilterType::Nearest);
    let (w, h) = im.dimensions();
    let is_red = |p: &Rgba<u8>| p[0] > 150 && p[1] < 60;
    let reds: Vec<Rgba<u8>> = im.pixels().filter(|p| is_red(p)).cloned().collect();
    let n = reds.len().max(1) as u32;
    let rr = reds.iter().map(|p| p[0] as u32).sum::<u32>() / n;
    let rg = reds.iter().map(|p| p[1] as u32).sum::<u32>() / n;
    let rb = reds.iter().map(|p| p[2] as u32).sum::<u32>() / n;
    for y in 0..h {
        let mut x = w as i32 - 1;
        while x >= 0 && !is_red(im.get_pixel(x as u32, y)) {
            let g = im.get_pixel(x as u32, y)[1] as f64;
            let wht = ((g - rg as f64) / (255.0 - rg as f64).max(1.0)).clamp(0.0, 1.0);
            let k = 1.0 - wht;
            im.put_pixel(x as u32, y, Rgba([(rr as f64 * k) as u8, (rg as f64 * k) as u8, (rb as f64 * k) as u8, 255]));
            x -= 1;
        }
    }
    Some(im)
}

/// The "SILENT HILL" wordmark from the game's menu logo (without the translators' subtitle).
pub fn wordmark(menu_logo_png: &[u8]) -> Option<RgbaImage> {
    let src = image::load_from_memory(menu_logo_png).ok()?.to_rgba8();
    if src.width() < 188 || src.height() < 24 { return None; }
    Some(imageops::crop_imm(&src, 0, 0, 188, 24).to_image())
}

/* ------------------------------------------------------------------ text */
/// Draws ASCII with the 16px bitmap font the game uses (font.bin).
fn draw_text(img: &mut RgbaImage, x: i32, y: i32, text: &str, scale: u32, spacing: i32, col: [u8; 3]) {
    let n = u16::from_le_bytes([FONT[0], FONT[1]]) as usize;
    let cps: Vec<u16> = (0..n).map(|i| u16::from_le_bytes([FONT[2 + i * 2], FONT[3 + i * 2]])).collect();
    let bits = &FONT[2 + n * 2..];
    let mut cx = x;
    for ch in text.chars() {
        if ch == ' ' { cx += 5 * scale as i32 + spacing; continue; }
        let Ok(gi) = cps.binary_search(&(ch as u16)) else { cx += 8 * scale as i32 + spacing; continue; };
        let g = &bits[gi * 32..gi * 32 + 32];
        let mut right = 0;
        for r in 0..16 {
            let row = ((g[r * 2] as u32) << 8) | g[r * 2 + 1] as u32;
            for c in 0..16 {
                if row & (0x8000 >> c) != 0 {
                    right = right.max(c as i32);
                    for sy in 0..scale { for sx in 0..scale {
                        let px = cx + c as i32 * scale as i32 + sx as i32;
                        let py = y + r as i32 * scale as i32 + sy as i32;
                        if px >= 0 && py >= 0 && (px as u32) < img.width() && (py as u32) < img.height() {
                            img.put_pixel(px as u32, py as u32, Rgba([col[0], col[1], col[2], 255]));
                        }
                    } }
                }
            }
        }
        cx += (right + 2) * scale as i32 + spacing;
    }
}
fn text_width(text: &str, scale: u32, spacing: i32) -> i32 {
    let mut tmp = RgbaImage::new(1, 1);
    let _ = &mut tmp;
    let n = u16::from_le_bytes([FONT[0], FONT[1]]) as usize;
    let cps: Vec<u16> = (0..n).map(|i| u16::from_le_bytes([FONT[2 + i * 2], FONT[3 + i * 2]])).collect();
    let bits = &FONT[2 + n * 2..];
    let mut w = 0;
    for ch in text.chars() {
        if ch == ' ' { w += 5 * scale as i32 + spacing; continue; }
        let Ok(gi) = cps.binary_search(&(ch as u16)) else { w += 8 * scale as i32 + spacing; continue; };
        let g = &bits[gi * 32..gi * 32 + 32];
        let mut right = 0;
        for r in 0..16 { let row = ((g[r * 2] as u32) << 8) | g[r * 2 + 1] as u32; for c in 0..16 { if row & (0x8000 >> c) != 0 { right = right.max(c as i32); } } }
        w += (right + 2) * scale as i32 + spacing;
    }
    w - spacing
}

fn blend_over(dst: &mut RgbaImage, src: &RgbaImage, x: i32, y: i32, alpha: f32) {
    for (sx, sy, p) in src.enumerate_pixels() {
        let dx = x + sx as i32; let dy = y + sy as i32;
        if dx < 0 || dy < 0 || dx as u32 >= dst.width() || dy as u32 >= dst.height() { continue; }
        let a = p[3] as f32 / 255.0 * alpha;
        if a <= 0.0 { continue; }
        let d = dst.get_pixel_mut(dx as u32, dy as u32);
        for c in 0..3 { d[c] = (p[c] as f32 * a + d[c] as f32 * (1.0 - a)) as u8; }
        d[3] = 255;
    }
}

/* -------------------------------------------- pictures from the user's game */
/// Title screen (480x272) built from the game's own splash picture and wordmark.
pub fn default_title(splash_png: Option<&[u8]>, menu_logo_png: Option<&[u8]>) -> RgbaImage {
    let mut img = RgbaImage::from_pixel(480, 272, Rgba([0, 0, 0, 255]));
    if let Some(s) = splash_png.and_then(|b| image::load_from_memory(b).ok()) {
        let s = s.to_rgba8();
        let h = 250u32; let w = s.width() * h / s.height().max(1);
        let s = imageops::resize(&s, w, h, imageops::FilterType::Lanczos3);
        blend_over(&mut img, &s, 352 - w as i32 / 2, 272 - h as i32, 1.0);
    }
    if let Some(wm) = menu_logo_png.and_then(wordmark) {
        let wm = imageops::resize(&wm, 188 * 5 / 4, 30, imageops::FilterType::Nearest);
        blend_over(&mut img, &wm, 140 - wm.width() as i32 / 2, 100, 1.0);
    }
    let t = "O R P H A N";
    let tw = text_width(t, 1, 3);
    draw_text(&mut img, 140 - tw / 2, 138, t, 1, 3, [150, 150, 150]);
    img
}

/// PSP menu icon (144x80) from the game's wordmark.
pub fn default_icon(menu_logo_png: Option<&[u8]>) -> RgbaImage {
    let mut img = RgbaImage::from_pixel(144, 80, Rgba([12, 10, 10, 255]));
    if let Some(wm) = menu_logo_png.and_then(wordmark) {
        let wm = imageops::resize(&wm, 136, 17, imageops::FilterType::Lanczos3);
        blend_over(&mut img, &wm, 4, 22, 1.0);
    }
    let t = "O R P H A N";
    let tw = text_width(t, 1, 1);
    draw_text(&mut img, 72 - tw / 2, 44, t, 1, 1, [180, 50, 40]);
    img
}

/// PSP menu background (480x272): the title picture, dimmed so the menu text stays readable.
pub fn default_background(title: &RgbaImage) -> RgbaImage {
    let mut img = title.clone();
    for p in img.pixels_mut() { for c in 0..3 { p[c] = (p[c] as u32 * 55 / 100) as u8; } }
    img
}

/// Title, icon and background from a cover picture the user picked (same crops as before).
pub fn from_cover(cover: &DynamicImage) -> (RgbaImage, RgbaImage, RgbaImage) {
    let src = cover.to_rgba8();
    let (w, h) = src.dimensions();
    let ch = ((w as f32 / 1.8) as u32).min(h.saturating_sub(6)).max(1);
    let icon = imageops::resize(&imageops::crop_imm(&src, 0, 6.min(h - 1), w, ch).to_image(), 144, 80, imageops::FilterType::Lanczos3);
    let sw = (w as f32 * 272.0 / h as f32) as u32;
    let sc = imageops::resize(&src, sw.max(1), 272, imageops::FilterType::Lanczos3);
    let mut pic1 = RgbaImage::from_pixel(480, 272, Rgba([0, 0, 0, 255]));
    let x0 = 480 - sc.width() as i32 - 24;
    for (x, y, p) in sc.enumerate_pixels() {
        let a = if x < 40 { x as f32 / 40.0 } else { 1.0 };
        let dx = x0 + x as i32;
        if dx < 0 || dx >= 480 { continue; }
        let d = pic1.get_pixel_mut(dx as u32, y);
        for c in 0..3 { d[c] = (p[c] as f32 * a + d[c] as f32 * (1.0 - a)) as u8; }
    }
    let mut title = RgbaImage::from_pixel(480, 272, Rgba([0, 0, 0, 255]));
    imageops::overlay(&mut title, &sc, ((480 - sc.width() as i64) / 2).max(0), 0);
    (title, icon, pic1)
}

/// The Escape: icon and background from the game's own title picture (240x320):
/// the icon is the logo band, the background a blurred, darkened fill with the picture on the right.
pub fn escape_pictures(title: &DynamicImage) -> (RgbaImage, RgbaImage) {
    let src = imageops::resize(&title.to_rgba8(), 240, 320, imageops::FilterType::Lanczos3);
    let icon = imageops::resize(&imageops::crop_imm(&src, 0, 84, 240, 133).to_image(), 144, 80, imageops::FilterType::Lanczos3);
    let big = imageops::resize(&src, 480, 640, imageops::FilterType::Triangle);
    let mut bg = imageops::blur(&imageops::crop_imm(&big, 0, 184, 480, 272).to_image(), 10.0);
    for p in bg.pixels_mut() { for c in 0..3 { p[c] = (p[c] as f32 * 0.45) as u8; } p[3] = 255; }
    let sc = imageops::resize(&src, 204, 272, imageops::FilterType::Lanczos3);
    imageops::overlay(&mut bg, &sc, 276, 0);
    (icon, bg)
}
