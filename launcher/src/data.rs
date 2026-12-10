//! Reads the user's own .jar and builds the game folder from it (the same layout as
//! PSP/GAME/SilentHillOrphan on the memory stick). Mirrors engine/tools/make_data.py.
use crate::{art, pbp};
use image::DynamicImage;
use std::collections::BTreeMap;
use std::fs;
use std::io::Read;
use std::path::{Path, PathBuf};

pub struct Jar {
    pub path: PathBuf,
    files: BTreeMap<String, Vec<u8>>,
    pub info: JarInfo,
}

#[derive(Default, Clone)]
pub struct JarInfo {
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
        let f = fs::File::open(path).map_err(|e| format!("can't open the file: {e}"))?;
        let mut z = zip::ZipArchive::new(f).map_err(|_| "this isn't a .jar (zip) file".to_string())?;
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
            return Err("no game data found (chunks/0.bin is missing). Is this the Silent Hill: Orphan .jar?".into());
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
        Ok(Jar { path: path.to_path_buf(), files, info })
    }

    fn get(&self, name: &str) -> Option<&[u8]> { self.files.get(name).map(|v| v.as_slice()) }

    /// Title, icon and background: from the user's cover picture if given, else from the game's own art.
    pub fn pictures(&self, cover: Option<&DynamicImage>) -> (Vec<u8>, Vec<u8>, Vec<u8>) {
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

    /// Install to a memory stick (or any folder): <root>/PSP/GAME/SilentHillOrphan with EBOOT.PBP.
    pub fn install_psp(&self, root: &Path, cover: Option<&DynamicImage>) -> Result<PathBuf, String> {
        let dir = root.join("PSP").join("GAME").join("SilentHillOrphan");
        self.build_data(&dir, cover)?;
        let (_, icon, pic1) = self.pictures(cover);
        fs::write(dir.join("EBOOT.PBP"), pbp::build(&icon, &pic1)).map_err(|e| format!("EBOOT.PBP: {e}"))?;
        Ok(dir)
    }
}

/// Folder where the PC version keeps its game data and saves.
pub fn pc_data_dir() -> PathBuf {
    let base = std::env::var_os("LOCALAPPDATA").map(PathBuf::from)
        .or_else(|| std::env::var_os("XDG_DATA_HOME").map(PathBuf::from))
        .or_else(|| std::env::var_os("HOME").map(|h| PathBuf::from(h).join(".local/share")))
        .unwrap_or_else(|| PathBuf::from("."));
    base.join("OrphanLauncher").join("game")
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
