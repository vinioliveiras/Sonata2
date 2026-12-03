//! The Wayfire plugin's window animations (wayfire-plugin/src/sonata-motion.hpp:
//! the genie, the open / close pop, zoom) are plain C++ with their own tests
//! (wayfire-plugin/tests/motion-test.cpp). They run here too, so the
//! workspace's tests cover them without Wayfire or meson; skipped when there
//! is no C++ compiler.

use std::path::PathBuf;
use std::process::Command;

/// Vini: Sonata's genie and window bounce should feel like WacOS's -- the
/// genie was over in 269 ms, windows opened with a wobble (92% to 102%) and
/// zoom overshot its place. The curves' own tests (named after each of
/// those) must pass.
#[test]
fn test_window_animations_felt_unlike_wacos() {
    let root = PathBuf::from(env!("CARGO_MANIFEST_DIR")).join("../../../wayfire-plugin");
    let Some(cxx) = ["c++", "g++", "clang++"].into_iter().find(|c| Command::new(c).arg("--version").output().is_ok_and(|o| o.status.success())) else {
        eprintln!("no C++ compiler: skipped");
        return;
    };
    let dir = std::env::temp_dir().join(format!("sonata-motion-{}", std::process::id()));
    std::fs::create_dir_all(&dir).unwrap();
    let bin = dir.join("motion-test");
    let built = Command::new(cxx)
        .args(["-std=c++17", "-Wall", "-Wextra", "-Werror", "-I"])
        .arg(root.join("src"))
        .arg(root.join("tests/motion-test.cpp"))
        .arg("-o")
        .arg(&bin)
        .output()
        .unwrap();
    assert!(built.status.success(), "motion-test didn't build:\n{}", String::from_utf8_lossy(&built.stderr));
    let ran = Command::new(&bin).output().unwrap();
    let out = String::from_utf8_lossy(&ran.stdout);
    std::fs::remove_dir_all(&dir).ok();
    assert!(ran.status.success(), "{out}");
    assert!(out.lines().filter(|l| l.starts_with("ok")).count() >= 9, "{out}");
}
