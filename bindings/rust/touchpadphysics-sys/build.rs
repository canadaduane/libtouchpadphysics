use std::env;
use std::path::PathBuf;

fn main() {
    let manifest_dir = PathBuf::from(env::var("CARGO_MANIFEST_DIR").unwrap());
    let repo_root = manifest_dir
        .parent()
        .and_then(|p| p.parent())
        .and_then(|p| p.parent())
        .expect("touchpadphysics-sys must live under bindings/rust/touchpadphysics-sys");

    let inc_dir = repo_root.join("include");
    let src_dir = repo_root.join("src");

    let rust_root = manifest_dir
        .parent()
        .expect("touchpadphysics-sys must live under bindings/rust");
    let abi_check_hdr = rust_root.join("abi_check_common.h");
    let abi_check_src = manifest_dir.join("c").join("abi_check.c");

    let c_sources = [
        src_dir.join("physics_model.c"),
        src_dir.join("resampler.c"),
        src_dir.join("tap_click.c"),
        src_dir.join("engine.c"),
        src_dir.join("evdev_decoder.c"),
        src_dir.join("log.c"),
        src_dir.join("config_overrides.c"),
        abi_check_src,
    ];

    let headers = [
        inc_dir.join("touchpadphysics.h"),
        inc_dir.join("touchpadphysics-log.h"),
        inc_dir.join("touchpadphysics-tuning.h"),
        inc_dir.join("touchpadphysics-evdev.h"),
        inc_dir.join("touchpadphysics-evdev-linux.h"),
        src_dir.join("ascii_internal.h"),
        src_dir.join("log_internal.h"),
        src_dir.join("physics_model_internal.h"),
        src_dir.join("resampler_internal.h"),
        src_dir.join("tap_click_internal.h"),
        src_dir.join("tpp_internal.h"),
        abi_check_hdr,
    ];

    for p in c_sources.iter().chain(headers.iter()) {
        println!("cargo:rerun-if-changed={}", p.display());
    }

    let mut build = cc::Build::new();
    build
        .include(&inc_dir)
        .flag_if_supported("-std=c11")
        .flag_if_supported("-Wall")
        .flag_if_supported("-Wextra")
        .flag_if_supported("-Werror");

    for src in &c_sources {
        build.file(src);
    }

    let target_os = env::var("CARGO_CFG_TARGET_OS").unwrap_or_default();
    if target_os == "linux" {
        let helper = manifest_dir.join("c").join("linux_evdev_helper.c");
        println!("cargo:rerun-if-changed={}", helper.display());
        build.file(&helper);
    }

    build.compile("touchpadphysics");

    if env::var("CARGO_CFG_UNIX").is_ok() {
        println!("cargo:rustc-link-lib=m");
    }
}
