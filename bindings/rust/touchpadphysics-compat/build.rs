use std::env;
use std::path::PathBuf;

fn main() {
    let manifest_dir = PathBuf::from(env::var("CARGO_MANIFEST_DIR").unwrap());
    let repo_root = manifest_dir
        .parent()
        .and_then(|p| p.parent())
        .and_then(|p| p.parent())
        .expect("touchpadphysics-compat must live under bindings/rust/touchpadphysics-compat");

    let core_inc = repo_root.join("include");
    let core_src = repo_root.join("src");
    let compat_dir = repo_root.join("compat");
    let compat_inc = compat_dir.join("include");
    let compat_src = compat_dir.join("src");

    let rust_root = manifest_dir
        .parent()
        .expect("touchpadphysics-compat must live under bindings/rust");
    let abi_check_hdr = rust_root.join("abi_check_common.h");
    let abi_check_src = manifest_dir.join("c").join("abi_check.c");

    let c_sources = [
        compat_src.join("compat_builtin.c"),
        compat_src.join("compat_table.c"),
        compat_src.join("compat_parser.c"),
        compat_src.join("compat_adapter.c"),
        abi_check_src,
    ];
    let headers = [
        core_inc.join("touchpadphysics.h"),
        core_src.join("ascii_internal.h"),
        compat_inc.join("touchpadphysics-compat.h"),
        compat_src.join("compat_internal.h"),
        abi_check_hdr,
    ];

    for p in c_sources.iter().chain(headers.iter()) {
        println!("cargo:rerun-if-changed={}", p.display());
    }

    let mut build = cc::Build::new();
    build
        .include(&core_inc)
        .include(&core_src)
        .include(&compat_inc)
        .include(&compat_src)
        .flag_if_supported("-std=c11")
        .flag_if_supported("-Wall")
        .flag_if_supported("-Wextra")
        .flag_if_supported("-Werror");

    for src in &c_sources {
        build.file(src);
    }

    build.compile("touchpadphysics_compat");

    if env::var("CARGO_CFG_UNIX").is_ok() {
        println!("cargo:rustc-link-lib=m");
    }
}
