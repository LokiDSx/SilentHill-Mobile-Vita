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
}
