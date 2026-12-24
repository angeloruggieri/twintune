// Compiles the C++ engine into the app: no CMake and no system SQLite needed.
use std::env;

fn main() {
    let core = "../../../core";
    let windows = env::var("CARGO_CFG_TARGET_OS").unwrap() == "windows";
    let platform = if windows { "platform_windows" } else { "platform_posix" };
    let mut b = cc::Build::new();
    b.cpp(true).std("c++20").include(format!("{core}/include")).include(format!("{core}/src"))
        .include(env::var("DEP_SQLITE3_INCLUDE").expect("bundled SQLite headers"))
        .opt_level(3).warnings(false);
    for f in ["analysis", "decode", "dsp", "engine", "match", "tags", platform] {
        b.file(format!("{core}/src/{f}.cpp"));
    }
    if b.get_compiler().is_like_msvc() {
        b.flag("/utf-8").flag("/fp:contract").define("_USE_MATH_DEFINES", None).define("_CRT_SECURE_NO_WARNINGS", None);
    } else {
        b.flag("-ffp-contract=fast");
        if env::var("CARGO_CFG_TARGET_ARCH").unwrap() == "x86_64" {
            b.flag("-march=x86-64-v2");
        }
    }
    b.compile("twintune_core");
    if windows {
        println!("cargo:rustc-link-lib=shell32");
    }
    println!("cargo:rerun-if-changed={core}");
    tauri_build::build();
}
