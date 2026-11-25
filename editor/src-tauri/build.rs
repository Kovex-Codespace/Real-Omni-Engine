fn main() {
    tauri_build::build();
    cc::Build::new()
        .cpp(true)
        .std("c++20")
        .include("../../engine/scene/include")
        .file("../../engine/scene/src/roe_scene.cpp")
        .file("../../engine/scene/src/roe_scene_c_api.cpp")
        .compile("roe_scene_native");
    println!("cargo:rerun-if-changed=../../engine/scene/include/roe_scene.h");
    println!("cargo:rerun-if-changed=../../engine/scene/include/roe_scene_c_api.h");
    println!("cargo:rerun-if-changed=../../engine/scene/src/roe_scene.cpp");
    println!("cargo:rerun-if-changed=../../engine/scene/src/roe_scene_c_api.cpp");
}