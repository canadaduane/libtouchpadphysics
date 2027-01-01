use std::env;
use std::path::PathBuf;

fn main() {
    let manifest_dir = PathBuf::from(env::var("CARGO_MANIFEST_DIR").unwrap());
    let repo_root = manifest_dir
        .parent()
        .and_then(|p| p.parent())
        .and_then(|p| p.parent())
        .expect("touchpadphysics-hardware must live under bindings/rust/touchpadphysics-hardware");

    let core_inc = repo_root.join("include");
    let core_src = repo_root.join("src");
    let hw_dir = repo_root.join("hardware");
    let hw_inc = hw_dir.join("include");
    let hw_src = hw_dir.join("src");
    let pixart_dir = hw_dir.join("drivers").join("pixart");

    let rust_root = manifest_dir
        .parent()
        .expect("touchpadphysics-hardware must live under bindings/rust");
    let abi_check_hdr = rust_root.join("abi_check_common.h");
    let abi_check_src = manifest_dir.join("c").join("abi_check.c");

    let mut c_sources = vec![
        hw_src.join("heatmap.c"),
        hw_src.join("assist_timing.c"),
        hw_src.join("assist_registry.c"),
        pixart_dir.join("pixart_protocol.c"),
        abi_check_src,
    ];

    let target_os = env::var("CARGO_CFG_TARGET_OS").unwrap_or_default();
    if target_os == "linux" {
        c_sources.push(pixart_dir.join("pixart_hidraw_linux.c"));
    }

    let headers = [
        core_inc.join("touchpadphysics.h"),
        core_inc.join("touchpadphysics-log.h"),
        core_src.join("log_internal.h"),
        core_src.join("lazy_ring_internal.h"),
        hw_inc.join("touchpadphysics-heatmap.h"),
        hw_inc.join("touchpadphysics-assist.h"),
        hw_src.join("assist_internal.h"),
        hw_src.join("assist_raw_ring.h"),
        hw_src.join("heatmap_internal.h"),
        pixart_dir.join("pixart_protocol.h"),
        abi_check_hdr,
    ];

    for p in c_sources.iter().chain(headers.iter()) {
        println!("cargo:rerun-if-changed={}", p.display());
    }

    let mut build = cc::Build::new();
    build
        .include(&core_inc)
        .include(&core_src)
        .include(&hw_inc)
        .flag_if_supported("-std=c11")
        .flag_if_supported("-Wall")
        .flag_if_supported("-Wextra")
        .flag_if_supported("-Werror");

    if env::var("CARGO_CFG_UNIX").is_ok() {
        build.flag_if_supported("-pthread");
    }

    for src in &c_sources {
        build.file(src);
    }

    build.compile("touchpadphysics_hardware");

    if env::var("CARGO_CFG_UNIX").is_ok() {
        println!("cargo:rustc-link-lib=m");
        println!("cargo:rustc-link-lib=pthread");
    }
}
