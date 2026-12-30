use std::path::PathBuf;
use std::process::Command;

// Native engine bridge for the editor shell.
//
// The scene C ABI is always compiled in. The asset-import C ABI
// (RoeAssets_*) is compiled from the real Assimp importer when Assimp is
// found at build time, and from a stub with the same symbols when it is
// not, so the shell links either way and the editor can ask
// RoeAssets_IsAvailable which one it got. Assimp is probed via
// ROE_ASSIMP_DIR / ASSIMP_DIR, then pkg-config, then common system
// locations; nothing is downloaded and no crate is added.

struct AssimpPaths {
    include_dirs: Vec<PathBuf>,
    lib_dirs: Vec<PathBuf>,
}

fn assimp_header_in(dir: &PathBuf) -> bool {
    dir.join("assimp").join("Importer.hpp").is_file()
}

fn probe_env_dir() -> Option<AssimpPaths> {
    for var in ["ROE_ASSIMP_DIR", "ASSIMP_DIR"] {
        println!("cargo:rerun-if-env-changed={var}");
        if let Ok(root) = std::env::var(var) {
            let root = PathBuf::from(root);
            let include = root.join("include");
            if assimp_header_in(&include) {
                let lib_dirs = ["lib", "lib64", "lib/x86_64-linux-gnu"]
                    .iter()
                    .map(|sub| root.join(sub))
                    .filter(|dir| dir.is_dir())
                    .collect();
                return Some(AssimpPaths {
                    include_dirs: vec![include],
                    lib_dirs,
                });
            }
        }
    }
    None
}

fn probe_pkg_config() -> Option<AssimpPaths> {
    let output = Command::new("pkg-config")
        .args(["--cflags", "--libs", "assimp"])
        .output()
        .ok()?;
    if !output.status.success() {
        return None;
    }
    let text = String::from_utf8_lossy(&output.stdout);
    let mut include_dirs = Vec::new();
    let mut lib_dirs = Vec::new();
    for flag in text.split_whitespace() {
        if let Some(dir) = flag.strip_prefix("-I") {
            include_dirs.push(PathBuf::from(dir));
        } else if let Some(dir) = flag.strip_prefix("-L") {
            lib_dirs.push(PathBuf::from(dir));
        }
    }
    // pkg-config may omit the default include path; the header check
    // below still has to pass somewhere before we trust it.
    if include_dirs.iter().any(assimp_header_in) || assimp_header_in(&PathBuf::from("/usr/include"))
    {
        Some(AssimpPaths {
            include_dirs,
            lib_dirs,
        })
    } else {
        None
    }
}

fn probe_system() -> Option<AssimpPaths> {
    let include_candidates = [
        "/usr/include",
        "/usr/local/include",
        "/opt/homebrew/include",
        "/opt/local/include",
    ];
    let include = include_candidates
        .iter()
        .map(PathBuf::from)
        .find(assimp_header_in)?;
    let lib_dirs = [
        "/usr/lib/x86_64-linux-gnu",
        "/usr/lib/aarch64-linux-gnu",
        "/usr/lib64",
        "/usr/lib",
        "/usr/local/lib",
        "/opt/homebrew/lib",
        "/opt/local/lib",
    ]
    .iter()
    .map(PathBuf::from)
    .filter(|dir| {
        dir.join("libassimp.so").exists()
            || dir.join("libassimp.dylib").exists()
            || dir.join("libassimp.a").exists()
    })
    .collect();
    Some(AssimpPaths {
        include_dirs: vec![include],
        lib_dirs,
    })
}

fn main() {
    tauri_build::build();
    cc::Build::new()
        .cpp(true)
        .std("c++20")
        .flag_if_supported("/utf-8")
        .include("../../engine/scene/include")
        .include("../../engine/physics/include")
        .include("../../engine/scripting/include")
        .include("../../engine/audio/include")
        .file("../../engine/scene/src/roe_scene.cpp")
        .file("../../engine/scene/src/roe_material.cpp")
        .file("../../engine/scene/src/roe_animation.cpp")
        .file("../../engine/scene/src/roe_scene_document.cpp")
        .file("../../engine/scene/src/roe_scene_c_api.cpp")
        .file("../../engine/physics/src/roe_physics.cpp")
        .file("../../engine/physics/src/roe_play.cpp")
        .file("../../engine/physics/src/roe_play_c_api.cpp")
        .file("../../engine/scripting/src/roe_omni_host.cpp")
        .file("../../engine/scripting/src/roe_omni_transpiler.cpp")
        .file("../../engine/audio/src/roe_audio.cpp")
        .file("../../engine/audio/src/roe_audio_c_api.cpp")
        .compile("roe_scene_native");
    // Play scripts are compiled to a shared library at Play time and
    // resolve engine symbols from this process, so export them.
    #[cfg(target_os = "linux")]
    println!("cargo:rustc-link-arg=-rdynamic");
    #[cfg(target_os = "macos")]
    println!("cargo:rustc-link-arg=-Wl,-export_dynamic");
    #[cfg(unix)]
    println!("cargo:rustc-link-lib=dl");
    for path in [
        "../../engine/scene/include/roe_scene.h",
        "../../engine/scene/include/roe_scene_c_api.h",
        "../../engine/scene/src/roe_scene.cpp",
        "../../engine/scene/include/roe_material.h",
        "../../engine/scene/src/roe_material.cpp",
        "../../engine/scene/src/roe_scene_c_api.cpp",
        "../../engine/scene/src/roe_scene_bridge_internal.h",
        "../../engine/scene/include/roe_scene_document.h",
        "../../engine/scene/src/roe_scene_document.cpp",
        "../../engine/physics/include/roe_physics.h",
        "../../engine/physics/src/roe_physics.cpp",
        "../../engine/physics/include/roe_play.h",
        "../../engine/physics/src/roe_play.cpp",
        "../../engine/physics/include/roe_play_c_api.h",
        "../../engine/physics/src/roe_play_c_api.cpp",
        "../../engine/scripting/include/roe_omni.h",
        "../../engine/scripting/src/roe_omni_host.cpp",
        "../../engine/scripting/src/roe_omni_transpiler.cpp",
        "../../engine/audio/include/roe_audio.h",
        "../../engine/audio/src/roe_audio.cpp",
        "../../engine/assets/include/roe_assets_c_api.h",
        "../../engine/assets/include/roe_asset_importer.h",
        "../../engine/assets/include/roe_model_scene.h",
        "../../engine/assets/src/roe_asset_importer.cpp",
        "../../engine/assets/src/roe_model_scene.cpp",
        "../../engine/assets/src/roe_assets_c_api.cpp",
        "../../engine/assets/src/roe_assets_c_api_stub.cpp",
        "../../engine/renderer/include/roe_embedded_viewport.h",
        "../../engine/renderer/src/roe_embedded_viewport.cpp",
        "../../engine/renderer/src/roe_embedded_viewport_macos.mm",
        "../../engine/renderer/src/roe_embedded_viewport_vulkan.cpp",
        "../../engine/renderer/src/roe_embedded_viewport_stub.cpp",
        "../../engine/renderer/vulkan/src/roe_vulkan_backend.cpp",
        "../../engine/renderer/src/roe_metal_scene.cpp",
        "../../engine/renderer/metal/src/roe_metal_device.mm",
    ] {
        println!("cargo:rerun-if-changed={path}");
    }

    let assimp = probe_env_dir()
        .or_else(probe_pkg_config)
        .or_else(probe_system);
    let has_assimp = assimp.is_some();
    match assimp {
        Some(paths) => {
            let mut build = cc::Build::new();
            build
                .cpp(true)
                .std("c++20")
                .flag_if_supported("/utf-8")
                .include("../../engine/scene/include")
                .include("../../engine/assets/include")
                .file("../../engine/assets/src/roe_asset_importer.cpp")
                .file("../../engine/assets/src/roe_model_scene.cpp")
                .file("../../engine/assets/src/roe_assets_c_api.cpp");
            for dir in &paths.include_dirs {
                build.include(dir);
            }
            build.compile("roe_assets_native");
            for dir in &paths.lib_dirs {
                println!("cargo:rustc-link-search=native={}", dir.display());
            }
            // Library file name differs by platform/packaging: libassimp.so,
            // libassimp.dylib, assimp.lib, assimp-vc143-mt.lib (vcpkg), ...
            let mut link_name = "assimp".to_string();
            'search: for dir in &paths.lib_dirs {
                if let Ok(entries) = std::fs::read_dir(dir) {
                    for entry in entries.flatten() {
                        let file = entry.file_name().to_string_lossy().to_string();
                        let stem = file
                            .strip_suffix(".lib")
                            .or_else(|| file.strip_suffix(".a"))
                            .or_else(|| file.strip_suffix(".dylib"))
                            .or_else(|| file.strip_suffix(".so"));
                        if let Some(stem) = stem {
                            let name = stem.strip_prefix("lib").unwrap_or(stem);
                            if name == "assimp"
                                || name.starts_with("assimp-")
                                || name.starts_with("assimp_")
                            {
                                link_name = name.to_string();
                                break 'search;
                            }
                        }
                    }
                }
            }
            println!("cargo:rustc-link-lib={link_name}");
        }
        None => {
            println!(
                "cargo:warning=Assimp not found: native model import is disabled in this editor build (plain-entity fallback). Install Assimp or set ROE_ASSIMP_DIR to enable it."
            );
            cc::Build::new()
                .cpp(true)
                .std("c++20")
                .flag_if_supported("/utf-8")
                .include("../../engine/assets/include")
                .file("../../engine/assets/src/roe_assets_c_api_stub.cpp")
                .compile("roe_assets_native");
        }
    }

    // Embedded native viewport (v0.8): the renderer is compiled into
    // the editor shell so the scene pane can present natively inside
    // the editor window instead of through the Three.js preview.
    // macOS gets the real Metal device + NSView/CAMetalLayer child
    // view. Windows/Linux get a native child window presented by the
    // Vulkan swapchain when the Vulkan SDK (headers, library, glslc)
    // is found at build time; without it the stub bridge compiles
    // instead and Attach fails with that named reason, so the shell
    // links either way and the editor can report which one it got.
    let target_os = std::env::var("CARGO_CFG_TARGET_OS").unwrap_or_default();
    let mut renderer = cc::Build::new();
    renderer
        .cpp(true)
        .std("c++20")
        .flag_if_supported("/utf-8")
        .include("../../engine/renderer/include")
        .include("../../engine/renderer/metal/include")
        .include("../../engine/config/include")
        .include("../../engine/scene/include")
        .include("../../engine/assets/include")
        .file("../../engine/renderer/src/roe_renderer.cpp")
        .file("../../engine/renderer/src/roe_camera.cpp")
        .file("../../engine/renderer/src/roe_image.cpp")
        .file("../../engine/renderer/src/roe_post_process.cpp")
        .file("../../engine/renderer/src/roe_metal.cpp")
        .file("../../engine/renderer/src/roe_metal_scene.cpp")
        .file("../../engine/renderer/src/roe_embedded_viewport.cpp");
    if has_assimp {
        // Imported models render their real meshes in the pane.
        renderer
            .define("ROE_EMBEDDED_HAS_ASSETS", None)
            .file("../../engine/renderer/metal/src/roe_metal_asset_bridge.cpp");
    }
    renderer.compile("roe_renderer_native");
    if target_os == "macos" {
        cc::Build::new()
            .cpp(true)
            .std("c++20")
            .include("../../engine/renderer/include")
            .include("../../engine/renderer/metal/include")
            .include("../../engine/config/include")
            .include("../../engine/scene/include")
            .include("../../engine/assets/include")
            .file("../../engine/renderer/metal/src/roe_metal_device.mm")
            .file("../../engine/renderer/src/roe_embedded_viewport_macos.mm")
            .compile("roe_metal_native");
        for framework in ["Metal", "Foundation", "QuartzCore", "Cocoa"] {
            println!("cargo:rustc-link-lib=framework={framework}");
        }
    } else if (target_os == "windows" || target_os == "linux") && build_embedded_vulkan() {
        // Child window + Vulkan swapchain embedding compiled in.
    } else {
        cc::Build::new()
            .cpp(true)
            .std("c++20")
            .flag_if_supported("/utf-8")
            .include("../../engine/renderer/include")
            .include("../../engine/config/include")
            .include("../../engine/scene/include")
            .file("../../engine/renderer/src/roe_embedded_viewport_stub.cpp")
            .compile("roe_embedded_stub_native");
    }
}

// Probes the Vulkan SDK the same way Assimp is probed: VULKAN_SDK,
// then pkg-config (Linux), then common system locations. Nothing is
// downloaded. On success the Vulkan backend, the embedded child
// window presenter, and the embedded SPIR-V shaders (glslc, same
// generation as cmake/EmbedSpirv.cmake) are compiled and linked;
// returns false when the SDK is incomplete, and the caller compiles
// the named-reason stub instead.
fn build_embedded_vulkan() -> bool {
    println!("cargo:rerun-if-env-changed=VULKAN_SDK");
    // The Linux embedding is an X11 child window: without the X11
    // development headers (headless CI does not install them) the
    // presenter cannot compile, so fall back to the named-reason
    // stub instead of failing the editor build.
    let target_os = std::env::var("CARGO_CFG_TARGET_OS").unwrap_or_default();
    if target_os == "linux" && !PathBuf::from("/usr/include/X11/Xlib.h").is_file() {
        println!(
            "cargo:warning=X11 development headers not found: embedded native viewport is disabled in this editor build (Three.js preview). Install libx11-dev to enable it."
        );
        return false;
    }
    let mut include_dirs: Vec<PathBuf> = Vec::new();
    let mut lib_dirs: Vec<PathBuf> = Vec::new();
    let mut glslc: Option<PathBuf> = None;
    if let Ok(sdk) = std::env::var("VULKAN_SDK") {
        let sdk = PathBuf::from(sdk);
        for sub in ["Include", "include"] {
            let dir = sdk.join(sub);
            if dir.join("vulkan").join("vulkan.h").is_file() {
                include_dirs.push(dir);
            }
        }
        for sub in ["Lib", "lib", "lib64"] {
            let dir = sdk.join(sub);
            if dir.is_dir() {
                lib_dirs.push(dir);
            }
        }
        for sub in ["Bin/glslc.exe", "Bin/glslc", "bin/glslc"] {
            let candidate = sdk.join(sub);
            if candidate.is_file() {
                glslc = Some(candidate);
                break;
            }
        }
    }
    if include_dirs.is_empty() {
        if let Ok(output) = Command::new("pkg-config")
            .args(["--cflags", "--libs", "vulkan"])
            .output()
        {
            if output.status.success() {
                for flag in String::from_utf8_lossy(&output.stdout).split_whitespace() {
                    if let Some(dir) = flag.strip_prefix("-I") {
                        include_dirs.push(PathBuf::from(dir));
                    } else if let Some(dir) = flag.strip_prefix("-L") {
                        lib_dirs.push(PathBuf::from(dir));
                    }
                }
            }
        }
    }
    if include_dirs.is_empty() && PathBuf::from("/usr/include/vulkan/vulkan.h").is_file() {
        include_dirs.push(PathBuf::from("/usr/include"));
    }
    if glslc.is_none() {
        // glslc on PATH (Linux CI installs it beside libvulkan-dev).
        if Command::new("glslc").arg("--version").output().is_ok() {
            glslc = Some(PathBuf::from("glslc"));
        }
    }
    let (Some(glslc), false) = (glslc, include_dirs.is_empty()) else {
        println!(
            "cargo:warning=Vulkan SDK not found: embedded native viewport is disabled in this editor build (Three.js preview). Install the Vulkan SDK or set VULKAN_SDK to enable it."
        );
        return false;
    };

    // Generate the embedded SPIR-V headers exactly like the CMake
    // build, into OUT_DIR; nothing generated is committed.
    let out_dir = PathBuf::from(std::env::var("OUT_DIR").unwrap_or_default());
    let shader_dir = out_dir.join("roe-shaders");
    if std::fs::create_dir_all(&shader_dir).is_err() {
        return false;
    }
    for shader in [
        "triangle.vert",
        "triangle.frag",
        "fullscreen.vert",
        "bloom_composite.frag",
    ] {
        let source = format!("../../engine/renderer/vulkan/shaders/{shader}");
        println!("cargo:rerun-if-changed={source}");
        let spv = shader_dir.join(format!("{shader}.spv"));
        let status = Command::new(&glslc)
            .arg(&source)
            .arg("-o")
            .arg(&spv)
            .status();
        if !matches!(status, Ok(status) if status.success()) {
            println!("cargo:warning=glslc failed on {shader}: embedded viewport disabled");
            return false;
        }
        let Ok(bytes) = std::fs::read(&spv) else {
            return false;
        };
        if bytes.is_empty() || bytes.len() % 4 != 0 {
            return false;
        }
        let mut words = String::new();
        for word in bytes.chunks_exact(4) {
            words.push_str(&format!(
                "0x{:02x}{:02x}{:02x}{:02x}u,",
                word[3], word[2], word[1], word[0]
            ));
        }
        let name = format!("kRoe{}Spv", shader.replace('.', "_"));
        let header = shader_dir.join(format!("roe_{}_spv.h", shader.replace('.', "_")));
        let text = format!(
            "#pragma once\n// Generated at build time from SPIR-V; do not edit or commit.\n#include <cstdint>\ninline constexpr std::uint32_t {name}[] = {{{words}}};\n"
        );
        if std::fs::write(&header, text).is_err() {
            return false;
        }
    }

    let target_os = std::env::var("CARGO_CFG_TARGET_OS").unwrap_or_default();
    let mut build = cc::Build::new();
    build
        .cpp(true)
        .std("c++20")
        .flag_if_supported("/utf-8")
        .include("../../engine/renderer/include")
        .include("../../engine/renderer/vulkan/include")
        .include("../../engine/config/include")
        .include("../../engine/scene/include")
        .include(&shader_dir)
        .file("../../engine/renderer/vulkan/src/roe_vulkan_backend.cpp")
        .file("../../engine/renderer/src/roe_embedded_viewport_vulkan.cpp");
    for dir in &include_dirs {
        build.include(dir);
    }
    let has_xshape =
        target_os == "linux" && PathBuf::from("/usr/include/X11/extensions/shape.h").is_file();
    if has_xshape {
        // Empty X11 input shape = pointer pass-through to the web view.
        build.define("ROE_EMBEDDED_HAS_XSHAPE", None);
    }
    build.compile("roe_embedded_vulkan_native");
    for dir in &lib_dirs {
        println!("cargo:rustc-link-search=native={}", dir.display());
    }
    if target_os == "windows" {
        println!("cargo:rustc-link-lib=vulkan-1");
        println!("cargo:rustc-link-lib=user32");
        println!("cargo:rustc-link-lib=gdi32");
    } else {
        println!("cargo:rustc-link-lib=vulkan");
        println!("cargo:rustc-link-lib=X11");
        if has_xshape {
            println!("cargo:rustc-link-lib=Xext");
        }
    }
    true
}
