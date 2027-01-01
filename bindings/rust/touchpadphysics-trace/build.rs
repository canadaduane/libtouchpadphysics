use std::env;
use std::path::PathBuf;

fn main() {
    let manifest_dir = PathBuf::from(env::var("CARGO_MANIFEST_DIR").unwrap());
    let repo_root = manifest_dir
        .parent()
        .and_then(|p| p.parent())
        .and_then(|p| p.parent())
        .expect("touchpadphysics-trace must live under bindings/rust/touchpadphysics-trace");

    let core_inc = repo_root.join("include");
    let trace_dir = repo_root.join("trace");
    let trace_inc = trace_dir.join("include");
    let trace_src = trace_dir.join("src");

    let rust_root = manifest_dir
        .parent()
        .expect("touchpadphysics-trace must live under bindings/rust");
    let abi_check_hdr = rust_root.join("abi_check_common.h");
    let abi_check_src = manifest_dir.join("c").join("abi_check.c");

    let c_sources = [trace_src.join("trace_recorder.c"), abi_check_src];
    let headers = [
        core_inc.join("touchpadphysics.h"),
        core_inc.join("touchpadphysics-log.h"),
        core_inc.join("touchpadphysics-log-fmt.h"),
        core_inc.join("touchpadphysics-evdev.h"),
        trace_inc.join("touchpadphysics-trace.h"),
        abi_check_hdr,
    ];

    for p in c_sources.iter().chain(headers.iter()) {
        println!("cargo:rerun-if-changed={}", p.display());
    }

    let mut build = cc::Build::new();
    build
        .include(&core_inc)
        .include(&trace_inc)
        .flag_if_supported("-std=c11")
        .flag_if_supported("-Wall")
        .flag_if_supported("-Wextra")
        .flag_if_supported("-Werror");

    for src in &c_sources {
        build.file(src);
    }

    build.compile("touchpadphysics_trace");

    if env::var("CARGO_CFG_UNIX").is_ok() {
        println!("cargo:rustc-link-lib=m");
    }
}
