//! Reads the user's own .jar and builds the game folder from it (the same layout as
//! PSP/GAME/SilentHillOrphan on the memory stick). Mirrors engine/tools/make_data.py.
use crate::{art, pbp};
use crate::engine::Game;
use image::DynamicImage;
use std::collections::BTreeMap;
use std::fs;
use std::io::Read;
use std::path::{Path, PathBuf};

pub struct Jar {
    pub path: PathBuf,
    pub game: Game,
    /// The Escape runs the whole .jar as it is (its own code in a small Java VM)
    raw: Vec<u8>,
    files: BTreeMap<String, Vec<u8>>,
    pub info: JarInfo,
}

#[derive(Default, Clone)]
pub struct JarInfo {
    pub classes: usize,
    pub levels: usize,
    pub rooms: usize,
    pub scripts: usize,
    pub images: usize,
    pub sounds: usize,
    pub english: bool,
    pub chunks: usize,
}

fn has_cjk(b: &[u8]) -> bool {
    String::from_utf8_lossy(b).chars().any(|c| ('\u{3000}'..='\u{9fff}').contains(&c) || ('\u{ff00}'..='\u{ffef}').contains(&c))
}

impl Jar {
    pub fn open(path: &Path) -> Result<Jar, String> {
        let raw = fs::read(path).map_err(|e| format!("can't open the file: {e}"))?;
        let mut z = zip::ZipArchive::new(std::io::Cursor::new(&raw)).map_err(|_| "this isn't a .jar (zip) file".to_string())?;
        let names: Vec<String> = z.file_names().filter_map(|s| s.ok().map(|s| s.to_string())).collect();
        let has = |n: &str| names.iter().any(|x| x == n);
        if has("MainGame.class") && has("b.class") && has("1.map") && has("title0.png") {
            // Silent Hill: The Escape
            let mut info = JarInfo::default();
            info.classes = names.iter().filter(|n| n.ends_with(".class")).count();
            info.levels = names.iter().filter(|n| n.ends_with(".map")).count();
            info.images = names.iter().filter(|n| n.ends_with(".png")).count();
            info.sounds = names.iter().filter(|n| n.to_lowercase().ends_with(".mid")).count();
            info.english = true;
            let mut files = BTreeMap::new();
            let mut t = Vec::new();
            z.by_name("title0.png").map_err(|e| e.to_string())?.read_to_end(&mut t).map_err(|e| e.to_string())?;
            files.insert("title0.png".to_string(), t);
            return Ok(Jar { path: path.to_path_buf(), game: Game::Escape, raw, files, info });
        }
        let mut files = BTreeMap::new();
        for i in 0..z.len() {
            let mut e = z.by_index(i).map_err(|e| e.to_string())?;
            let name = e.name().map_err(|e| e.to_string())?.to_string();
            if name.ends_with('/') { continue; }
            let wanted = (name.starts_with("chunks/") && name.ends_with(".bin"))
                || (name.starts_with("sh/lan/") && name.ends_with(".lan"))
                || name == "gfx/konami_logo.png" || name == "gfx/menu_logo.png" || name == "gfx/splash.png";
            if !wanted { continue; }
            let mut buf = Vec::with_capacity(e.size() as usize);
            e.read_to_end(&mut buf).map_err(|e| e.to_string())?;
            files.insert(name, buf);
        }
        if !files.contains_key("chunks/0.bin") {
            return Err("this .jar isn't one of the supported games (Silent Hill: Orphan or Silent Hill: The Escape)".into());
        }
        let mut info = JarInfo::default();
        let mut has_setup = false;
        for (name, data) in &files {
            if !name.starts_with("chunks/") { continue; }
            info.chunks += 1;
            // chunk format: u8 count, then entries of u8 name length, name, u16 data length, data
            let mut p = 1usize;
            let n = *data.first().unwrap_or(&0) as usize;
            for _ in 0..n {
                if p >= data.len() { break; }
                let nl = data[p] as usize; p += 1;
                if p + nl + 2 > data.len() { break; }
                let ename = String::from_utf8_lossy(&data[p..p + nl]).to_string(); p += nl;
                let dl = ((data[p] as usize) << 8) | data[p + 1] as usize; p += 2 + dl;
                if ename.starts_with("sh/rom/") { info.rooms += 1; }
                if ename.starts_with("sh/scr/") { info.scripts += 1; }
                if ename.starts_with("sh/gfx/") { info.images += 1; }
                if ename.starts_with("sh/sfx/") { info.sounds += 1; }
                if ename == "sh/rom/setup.bin" { has_setup = true; }
            }
        }
        if !has_setup {
            return Err("this .jar doesn't look like Silent Hill: Orphan (no setup room found)".into());
        }
        if !files.keys().any(|k| k.starts_with("sh/lan/")) {
            return Err("the game text (sh/lan) is missing from this .jar".into());
        }
        info.english = files.iter().any(|(k, v)| k.starts_with("sh/lan/") && !has_cjk(v));
        Ok(Jar { path: path.to_path_buf(), game: Game::Orphan, raw: Vec::new(), files, info })
    }

    /// Folder name under PSP/GAME (and under the PC data folder).
    pub fn folder(&self) -> &'static str { match self.game { Game::Orphan => "SilentHillOrphan", Game::Escape => "SilentHillEscape" } }

    fn get(&self, name: &str) -> Option<&[u8]> { self.files.get(name).map(|v| v.as_slice()) }

    /// Title, icon and background: from the user's cover picture if given, else from the game's own art.
    pub fn pictures(&self, cover: Option<&DynamicImage>) -> (Vec<u8>, Vec<u8>, Vec<u8>) {
        if self.game == Game::Escape {
            let own = self.get("title0.png").and_then(|b| image::load_from_memory(b).ok());
            if let Some(pic) = cover.or(own.as_ref()) {
                let (i, b) = art::escape_pictures(pic);
                return (Vec::new(), art::png(&i), art::png(&b));
            }
        }
        match cover {
            Some(c) => { let (t, i, b) = art::from_cover(c); (art::png(&t), art::png(&i), art::png(&b)) }
            None => {
                let t = art::default_title(self.get("gfx/splash.png"), self.get("gfx/menu_logo.png"));
                let i = art::default_icon(self.get("gfx/menu_logo.png"));
                let b = art::default_background(&t);
                (art::png(&t), art::png(&i), art::png(&b))
            }
        }
    }

    /// Write the game folder (chunks, text, font, logo crops, title). Existing saves are kept.
    pub fn build_data(&self, out: &Path, cover: Option<&DynamicImage>) -> Result<(), String> {
        let w = |rel: &str, data: &[u8]| -> Result<(), String> {
            let p = out.join(rel);
            if let Some(d) = p.parent() { fs::create_dir_all(d).map_err(|e| format!("{}: {e}", d.display()))?; }
            fs::write(&p, data).map_err(|e| format!("{}: {e}", p.display()))
        };
        if self.game == Game::Escape {
            w("game.jar", &self.raw)?;
            w("esc_font.bin", art::ESC_FONT)?;
            return Ok(());
        }
        for (name, data) in &self.files {
            if name.starts_with("chunks/") { w(name, data)?; }
        }
        // text: the English language file becomes en.lan (the one the game shows), the other one zh.lan
        let lans: Vec<(&String, &Vec<u8>)> = self.files.iter().filter(|(k, _)| k.starts_with("sh/lan/")).collect();
        let eng = lans.iter().find(|(_, v)| !has_cjk(v));
        let other = lans.iter().find(|(_, v)| has_cjk(v));
        match (eng, other) {
            (Some(e), o) => { w("sh/lan/en.lan", e.1)?; if let Some(o) = o { w("sh/lan/zh.lan", o.1)?; } }
            (None, Some(o)) => { w("sh/lan/en.lan", o.1)?; w("sh/lan/zh.lan", o.1)?; }
            _ => {}
        }
        w("font.bin", art::FONT)?;
        if let Some(k) = self.get("gfx/konami_logo.png").and_then(art::konami_badge) { w("konami.png", &art::png(&k))?; }
        if let Some(m) = self.get("gfx/menu_logo.png").and_then(art::wordmark) { w("wordmark.png", &art::png(&m))?; }
        let (title, _, _) = self.pictures(cover);
        w("title.png", &title)?;
        Ok(())
    }

    /// Install to a memory stick (or any folder): <root>/PSP/GAME/<game folder> with EBOOT.PBP.
    pub fn install_psp(&self, root: &Path, cover: Option<&DynamicImage>) -> Result<PathBuf, String> {
        let dir = root.join("PSP").join("GAME").join(self.folder());
        self.build_data(&dir, cover)?;
        let (_, icon, pic1) = self.pictures(cover);
        fs::write(dir.join("EBOOT.PBP"), pbp::build(self.game, &icon, &pic1)).map_err(|e| format!("EBOOT.PBP: {e}"))?;
        Ok(dir)
    }
}

/// Folder where the PC version keeps its game data and saves.
pub fn pc_data_dir(game: Game) -> PathBuf {
    let base = std::env::var_os("LOCALAPPDATA").map(PathBuf::from)
        .or_else(|| std::env::var_os("XDG_DATA_HOME").map(PathBuf::from))
        .or_else(|| std::env::var_os("HOME").map(|h| PathBuf::from(h).join(".local/share")))
        .unwrap_or_else(|| PathBuf::from("."));
    match game {
        Game::Orphan => base.join("OrphanLauncher").join("game"),
        Game::Escape => base.join("OrphanLauncher").join("escape"),
    }
}

/// Memory sticks: drives with a PSP folder on them (Windows).
pub fn find_psp_drives() -> Vec<PathBuf> {
    let mut v = Vec::new();
    if cfg!(windows) {
        for l in b'D'..=b'Z' {
            let root = PathBuf::from(format!("{}:\\", l as char));
            if root.join("PSP").is_dir() { v.push(root); }
        }
    }
    v
}

/// The launcher remembers where each game's .jar was, so both stay listed next time.
fn memo_path(game: Game) -> PathBuf {
    pc_data_dir(Game::Orphan).parent().map(|p| p.to_path_buf()).unwrap_or_default()
        .join(match game { Game::Orphan => "orphan_jar.txt", Game::Escape => "escape_jar.txt" })
}
pub fn remember(game: Game, jar: &Path) {
    let p = memo_path(game);
    if let Some(d) = p.parent() { let _ = fs::create_dir_all(d); }
    let _ = fs::write(p, jar.to_string_lossy().as_bytes());
}
pub fn remembered(game: Game) -> Option<PathBuf> {
    let s = fs::read_to_string(memo_path(game)).ok()?;
    let p = PathBuf::from(s.trim());
    p.is_file().then_some(p)
}
