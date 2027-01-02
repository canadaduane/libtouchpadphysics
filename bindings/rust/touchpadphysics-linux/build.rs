use std::env;
use std::path::PathBuf;

fn main() {
    let manifest_dir = PathBuf::from(env::var("CARGO_MANIFEST_DIR").unwrap());
    let repo_root = manifest_dir
        .parent()
        .and_then(|p| p.parent())
        .and_then(|p| p.parent())
        .expect("touchpadphysics-linux must live under bindings/rust/touchpadphysics-linux");

    let core_inc = repo_root.join("include");
    let core_src = repo_root.join("src");
    let hw_inc = repo_root.join("hardware").join("include");
    let compat_inc = repo_root.join("compat").join("include");
    let linux_dir = repo_root.join("linux");
    let linux_inc = linux_dir.join("include");
    let linux_src = linux_dir.join("src");

    let rust_root = manifest_dir
        .parent()
        .expect("touchpadphysics-linux must live under bindings/rust");
    let abi_check_hdr = rust_root.join("abi_check_common.h");
    let abi_check_src = manifest_dir.join("c").join("abi_check.c");

    let has_hw = env::var_os("CARGO_FEATURE_HARDWARE_ASSIST").is_some();
    let has_compat = env::var_os("CARGO_FEATURE_COMPAT").is_some();

    let mut c_sources = vec![linux_src.join("linux_logic.c"), abi_check_src];
    let target_os = env::var("CARGO_CFG_TARGET_OS").unwrap_or_default();
    if target_os == "linux" {
        c_sources.push(linux_src.join("linux_device.c"));
        if has_compat {
            c_sources.push(linux_src.join("linux_compat_logic.c"));
            c_sources.push(linux_src.join("linux_compat_probe.c"));
        }
    }

    let mut headers = vec![
        core_inc.join("touchpadphysics.h"),
        core_inc.join("touchpadphysics-log.h"),
        core_inc.join("touchpadphysics-evdev.h"),
        core_inc.join("touchpadphysics-evdev-linux.h"),
        core_src.join("lazy_ring_internal.h"),
        linux_inc.join("touchpadphysics-linux.h"),
        linux_src.join("linux_logic.h"),
        linux_src.join("capture_rings.h"),
        linux_src.join("linux_device_internal.h"),
        abi_check_hdr,
    ];
    if has_hw {
        headers.push(hw_inc.join("touchpadphysics-heatmap.h"));
        headers.push(hw_inc.join("touchpadphysics-assist.h"));
    }
    if has_compat {
        headers.push(compat_inc.join("touchpadphysics-compat.h"));
        headers.push(linux_src.join("linux_compat_logic.h"));
    }

    for p in c_sources.iter().chain(headers.iter()) {
        println!("cargo:rerun-if-changed={}", p.display());
    }

    let mut build = cc::Build::new();
    build
        .include(&core_inc)
        .include(&core_src)
        .include(&linux_inc)
        .include(&linux_src)
        .flag_if_supported("-std=c11")
        .flag_if_supported("-Wall")
        .flag_if_supported("-Wextra")
        .flag_if_supported("-Werror");

    if has_hw {
        build
            .include(&hw_inc)
            .define("TPP_LINUX_HAS_HARDWARE_ASSIST", "1");
    } else {
        build.define("TPP_LINUX_HAS_HARDWARE_ASSIST", "0");
    }

    if has_compat {
        build
            .include(&compat_inc)
            .define("TPP_LINUX_HAS_COMPAT", "1");
    } else {
        build.define("TPP_LINUX_HAS_COMPAT", "0");
    }

    for src in &c_sources {
        build.file(src);
    }

    build.compile("touchpadphysics_linux");

    if env::var("CARGO_CFG_UNIX").is_ok() {
        println!("cargo:rustc-link-lib=m");
    }
}
