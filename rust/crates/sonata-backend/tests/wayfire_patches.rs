//! Sonata's Wayfire patches (wayfire-plugin/wayfire-*.patch) go onto whatever
//! Wayfire commit is installed (tools/build-wayfire.sh), and one that doesn't
//! apply stops the whole build -- every patch is lost, not just that one.
//! Wayfire's files from the commits Sonata has met are kept in
//! tests/wayfire_patches/ (MIT, with their own headers), named
//! <file>-<commit>; each patch that touches one must apply to every copy.
//! Skipped when there is no `patch`.

use std::path::{Path, PathBuf};
use std::process::Command;

fn root() -> PathBuf {
    PathBuf::from(env!("CARGO_MANIFEST_DIR")).join("../../..")
}

/// The part of a patch for one file (its `diff --git` section), or None.
fn section(patch: &str, file: &str) -> Option<String> {
    let head = format!("diff --git a/{file} b/{file}");
    let start = patch.find(&head)?;
    let rest = &patch[start + head.len()..];
    let end = rest.find("\ndiff --git ").map(|i| start + head.len() + i + 1).unwrap_or(patch.len());
    Some(patch[start..end].to_string())
}

/// Dry-runs `diff` (a section for `file`) on `copy`, placed at `file` in a
/// scratch tree; the patch tool's output when it doesn't apply.
fn applies(diff: &str, file: &str, copy: &Path) -> Result<(), String> {
    let dir = std::env::temp_dir().join(format!("sonata-wfpatch-{}-{}", std::process::id(), copy.file_name().unwrap().to_string_lossy()));
    let target = dir.join(file);
    std::fs::create_dir_all(target.parent().unwrap()).unwrap();
    std::fs::copy(copy, &target).unwrap();
    std::fs::write(dir.join("p.diff"), diff).unwrap();
    let out = Command::new("patch").args(["--dry-run", "-s", "-p1", "-i", "p.diff"]).current_dir(&dir).output().unwrap();
    std::fs::remove_dir_all(&dir).ok();
    if out.status.success() {
        Ok(())
    } else {
        Err(format!("{}{}", String::from_utf8_lossy(&out.stdout), String::from_utf8_lossy(&out.stderr)))
    }
}

/// Vini's Wayfire updated to 669bbe36 (its animations ported to Vulkan), and
/// wayfire-buffer-failures.patch no longer applied to squeezimize.hpp: the
/// rebuild of Sonata's Wayfire failed at the patches, so none of them --
/// Liquid Glass included -- reached his session.
#[test]
fn test_wayfire_patches_failed_on_wayfire_669bbe36() {
    if Command::new("patch").arg("--version").output().is_err() {
        eprintln!("no patch: skipped");
        return;
    }
    let fixtures = PathBuf::from(env!("CARGO_MANIFEST_DIR")).join("tests/wayfire_patches");
    let file = "plugins/animate/squeezimize.hpp";
    let copies: Vec<PathBuf> = std::fs::read_dir(&fixtures)
        .unwrap()
        .map(|e| e.unwrap().path())
        .filter(|p| p.file_name().unwrap().to_string_lossy().starts_with("squeezimize-"))
        .collect();
    assert!(copies.len() >= 2, "{copies:?}");
    let mut checked = 0;
    for entry in std::fs::read_dir(root().join("wayfire-plugin")).unwrap() {
        let path = entry.unwrap().path();
        let name = path.file_name().unwrap().to_string_lossy().to_string();
        if !(name.starts_with("wayfire-") && name.ends_with(".patch")) {
            continue;
        }
        let Some(diff) = section(&std::fs::read_to_string(&path).unwrap(), file) else { continue };
        for copy in &copies {
            if let Err(why) = applies(&diff, file, copy) {
                panic!("{name} doesn't apply to {}:\n{why}", copy.display());
            }
            checked += 1;
        }
    }
    assert!(checked >= 2, "no patch touches {file} any more: drop its copies");
}

/// The Liquid Glass shader's own lines (the `+` lines of its blur-base.cpp).
fn liquid_shader() -> String {
    let patch = std::fs::read_to_string(root().join("wayfire-plugin/wayfire-liquid-glass.patch")).unwrap();
    section(&patch, "plugins/blur/blur-base.cpp").unwrap().lines().filter(|l| l.starts_with('+')).map(|l| &l[1..]).collect::<Vec<_>>().join("\n")
}

/// Vini, after installing Golden Gate: the glass's rounded edges were
/// jagged -- the Apps menu's corner drew its rim in steps -- and the dark
/// Files window had a light, jagged line round its corners. The shader
/// counted 16 points, each glass or not, so the edge came in a few steps; and
/// every Sonata window is blurred, so an opaque one got the rim on its
/// antialiased corner. Now a point's glass is soft (its antialiasing
/// counts), the count is 48 points on turned rings, and glass that is
/// opaque inside doesn't bend or catch the light.
#[test]
fn test_liquid_glass_edges_were_jagged() {
    let shader = liquid_shader();
    let glass_at = shader.split("float glass_at(vec2 uv)").nth(1).unwrap().split("\n}").next().unwrap();
    assert!(glass_at.contains("smoothstep("), "a point's glass must be soft:\n{glass_at}");
    assert!(!glass_at.contains("* step(alpha_threshold"), "a hard step makes the edge come in steps:\n{glass_at}");
    assert!(shader.contains("k <= 4") && shader.contains("i < 12") && shader.contains("n / 48.0"), "4 rings of 12 reads");
    assert!(shader.contains("float clear = 1.0 - smoothstep("), "an opaque window must keep its plain corner");
    assert!(shader.contains("edge *= clear;"), "nothing bends or shines where the glass is opaque");
}
