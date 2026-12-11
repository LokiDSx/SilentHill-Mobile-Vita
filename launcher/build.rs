//! Compiles the game engine (../engine/src, unchanged) into the launcher so the PC player
//! runs exactly the same code as the PSP build.
fn main() {
    let src = std::path::Path::new("../engine/src");
    let compat = std::path::Path::new("compat");
    for f in ["ink.c", "game.c", "sound.c"] {
        println!("cargo:rerun-if-changed={}", src.join(f).display());
    }
    println!("cargo:rerun-if-changed=compat");
    let mut b = cc::Build::new();
    b.files([src.join("ink.c"), src.join("game.c"), src.join("sound.c"), compat.join("compat.c")])
        .include(src)
        .include(compat)
        .opt_level(2)
        .warnings(false)
        .define("NDEBUG", None);
    let header = compat.join("compat.h").canonicalize().expect("compat.h");
    // Windows may return a \\?\ "verbatim" path, which the compilers' include options don't accept
    let header = header.display().to_string().trim_start_matches(r"\\?\").to_string();
    if b.get_compiler().is_like_msvc() {
        b.flag(format!("/FI{header}"));
        b.flag("/wd4996");
    } else {
        b.flag("-include").flag(&header);
    }
    b.compile("orphan_engine");

    // Silent Hill: The Escape: a small Java VM + MIDP library that runs the game's own bytecode.
    // It shares the sound synth compiled above.
    let esc = std::path::Path::new("../escape/src");
    println!("cargo:rerun-if-changed=../escape/src");
    let mut e = cc::Build::new();
    // the optional English table esc_text.c is not part of the repository: without it the game
    // shows its own text
    let text = if esc.join("esc_text.c").exists() { "esc_text.c" } else { "esc_text_none.c" };
    e.files(["esc_host.c", text, "jvm.c", "midp.c"].map(|f| esc.join(f)))
        .include(esc)
        .include(src)
        .opt_level(2)
        .warnings(false)
        .define("NDEBUG", None);
    if e.get_compiler().is_like_msvc() { e.flag("/wd4996"); }
    e.compile("escape_engine");
}
