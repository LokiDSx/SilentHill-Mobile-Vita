//! EBOOT.PBP assembly: the PSP's package format (header + 8 sections).
pub const ENGINE: &[u8] = include_bytes!("../assets/engine.psp");
pub const PARAM_SFO: &[u8] = include_bytes!("../assets/param.sfo");
pub const ESC_ENGINE: &[u8] = include_bytes!("../assets/escape.psp");
pub const ESC_PARAM_SFO: &[u8] = include_bytes!("../assets/escape_param.sfo");

/// Sections in PBP order: PARAM.SFO, ICON0.PNG, ICON1.PMF, PIC0.PNG, PIC1.PNG, SND0.AT3, DATA.PSP, DATA.PSAR.
pub fn build(game: crate::engine::Game, icon0: &[u8], pic1: &[u8]) -> Vec<u8> {
    let (sfo, eng) = match game { crate::engine::Game::Orphan => (PARAM_SFO, ENGINE), crate::engine::Game::Escape => (ESC_PARAM_SFO, ESC_ENGINE) };
    let sections: [&[u8]; 8] = [sfo, icon0, &[], &[], pic1, &[], eng, &[]];
    let mut out = Vec::with_capacity(0x28 + sections.iter().map(|s| s.len()).sum::<usize>());
    out.extend_from_slice(b"\0PBP");
    out.extend_from_slice(&0x0001_0000u32.to_le_bytes());
    let mut off = 0x28u32;
    for s in &sections {
        out.extend_from_slice(&off.to_le_bytes());
        off += s.len() as u32;
    }
    for s in &sections {
        out.extend_from_slice(s);
    }
    out
}
