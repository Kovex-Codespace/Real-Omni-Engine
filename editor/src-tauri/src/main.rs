use serde::Serialize;
use std::{
    fs,
    path::{Path, PathBuf},
};
use tauri_plugin_dialog::DialogExt;
use std::ffi::{c_char, CString};
unsafe extern "C" {
    fn RoeScene_Create(name: *const c_char) -> *mut std::ffi::c_void;
    fn RoeScene_Destroy(scene: *mut std::ffi::c_void);
    fn RoeScene_CreateEntity(scene: *mut std::ffi::c_void, name: *const c_char) -> u64;
    fn RoeScene_SetTransform(scene: *mut std::ffi::c_void, entity: u64,
        px:f32,py:f32,pz:f32,rx:f32,ry:f32,rz:f32,sx:f32,sy:f32,sz:f32) -> i32;
    fn RoeScene_GetEntityCount(scene: *mut std::ffi::c_void) -> u32;
    fn RoeScene_GetTransform(
        scene: *mut std::ffi::c_void,
        entity: u64,
        px: *mut f32, py: *mut f32, pz: *mut f32,
        rx: *mut f32, ry: *mut f32, rz: *mut f32,
        sx: *mut f32, sy: *mut f32, sz: *mut f32,
    ) -> i32;
}


#[derive(Serialize)]
#[serde(rename_all = "camelCase")]
struct ProjectInfo {
    name: String,
    template: String,
    path: String,
    created_at: String,
    last_opened: String,
}

fn expand_home(input: &str) -> Result<PathBuf, String> {
    if input == "~" || input.starts_with("~/") || input.starts_with("~\\") {
        let home = std::env::var_os("HOME")
            .or_else(|| std::env::var_os("USERPROFILE"))
            .ok_or("Could not determine the user home directory")?;
        let mut path = PathBuf::from(home);
        if input.len() > 2 {
            path.push(&input[2..]);
        }
        Ok(path)
    } else {
        Ok(PathBuf::from(input))
    }
}

fn safe_project_name(name: &str) -> Result<String, String> {
    let clean = name.trim();
    if clean.is_empty()
        || clean == "."
        || clean == ".."
        || clean.contains('/')
        || clean.contains('\\')
        || clean.chars().any(char::is_control)
    {
        return Err("Project name must be a simple folder name".into());
    }
    Ok(clean.to_string())
}

fn manifest_path(path: &Path) -> PathBuf {
    path.join("project.roe.json")
}

#[tauri::command]
fn create_project(
    name: String,
    template: String,
    base_path: String,
) -> Result<ProjectInfo, String> {
    let name = safe_project_name(&name)?;
    if !["2d", "3d", "empty"].contains(&template.as_str()) {
        return Err("Unknown project template".into());
    }

    let base = expand_home(&base_path)?;
    fs::create_dir_all(&base)
        .map_err(|error| format!("Cannot create project directory: {error}"))?;
    let root = base.join(&name);
    if root.exists() {
        return Err("A folder with this project name already exists".into());
    }
    fs::create_dir(&root).map_err(|error| format!("Cannot create project: {error}"))?;

    let result = (|| {
        fs::create_dir_all(root.join("Assets"))?;
        fs::create_dir_all(root.join("Scenes"))?;
        fs::create_dir_all(root.join("Scripts"))?;

        let now = chrono_free_timestamp();
        let manifest = serde_json::json!({
            "formatVersion": 1,
            "engine": "Real Omni Engine",
            "name": name,
            "template": template,
            "createdAt": now,
            "startScene": if template == "empty" {
                serde_json::Value::Null
            } else {
                serde_json::Value::String("Scenes/MainScene.roe.scene.json".into())
            }
        });
        fs::write(
            manifest_path(&root),
            serde_json::to_vec_pretty(&manifest)?,
        )?;

        if template != "empty" {
            let scene = serde_json::json!({
                "formatVersion": 1,
                "name": "MainScene",
                "dimension": template,
                "entities": []
            });
            fs::write(
                root.join("Scenes/MainScene.roe.scene.json"),
                serde_json::to_vec_pretty(&scene)?,
            )?;
        }
        Ok::<(), Box<dyn std::error::Error>>(())
    })();

    if let Err(error) = result {
        let _ = fs::remove_dir_all(&root);
        return Err(format!("Project initialization failed: {error}"));
    }

    Ok(ProjectInfo {
        name,
        template,
        path: root.to_string_lossy().into_owned(),
        created_at: chrono_free_timestamp(),
        last_opened: chrono_free_timestamp(),
    })
}

fn chrono_free_timestamp() -> String {
    chrono::Utc::now().to_rfc3339()
}

#[tauri::command]
fn register_project(project_path: String) -> Result<ProjectInfo, String> {
    let path = PathBuf::from(&project_path);
    let manifest_file = manifest_path(&path);
    let raw = fs::read_to_string(&manifest_file)
        .map_err(|error| format!("Not a Real Omni project folder: {error}"))?;
    let manifest: serde_json::Value = serde_json::from_str(&raw)
        .map_err(|error| format!("Invalid project manifest: {error}"))?;
    let name = manifest
        .get("name")
        .and_then(|value| value.as_str())
        .ok_or("Project manifest has no name")?
        .to_string();
    let template = manifest
        .get("template")
        .and_then(|value| value.as_str())
        .unwrap_or("empty")
        .to_string();
    let created_at = manifest
        .get("createdAt")
        .and_then(|value| value.as_str())
        .unwrap_or("")
        .to_string();

    Ok(ProjectInfo {
        name,
        template,
        path: path.to_string_lossy().into_owned(),
        created_at,
        last_opened: chrono_free_timestamp(),
    })
}

#[tauri::command]
fn open_project(project_path: String) -> Result<(), String> {
    let path = PathBuf::from(project_path);
    if !manifest_path(&path).is_file() {
        return Err("This folder does not contain project.roe.json".into());
    }
    Ok(())
}

fn scene_file(project_path: &str) -> Result<PathBuf, String> {
    let root = PathBuf::from(project_path);
    if !manifest_path(&root).is_file() {
        return Err("This folder does not contain project.roe.json".into());
    }
    let scenes = root.join("Scenes");
    if !scenes.is_dir() {
        return Err("Project Scenes folder is missing".into());
    }
    Ok(scenes.join("MainScene.roe.scene.json"))
}

#[tauri::command]
fn save_scene(project_path: String, scene_json: String) -> Result<u32, String> {
    let path = scene_file(&project_path)?;
    let parsed: serde_json::Value = serde_json::from_str(&scene_json)
        .map_err(|error| format!("Invalid scene JSON: {error}"))?;
    let version = parsed.get("version").and_then(|v| v.as_u64()).unwrap_or(0);
    let objects = parsed.get("objects").and_then(|v| v.as_array())
        .ok_or("Scene document has no objects array")?;
    if parsed.get("format").and_then(|v| v.as_str()) != Some("roe-scene-preview")
        || !(version == 1 || version == 2) {
        return Err("Unsupported scene document".into());
    }

    // Rebuild the native C++ scene from the editor's scene snapshot before persisting it.
    let scene_name = CString::new("EditorScene").unwrap();
    let native = unsafe { RoeScene_Create(scene_name.as_ptr()) };
    if native.is_null() { return Err("Native C++ scene creation failed".into()); }
    let result = (|| {
        for item in objects {
            let name = item.get("name").and_then(|v| v.as_str()).unwrap_or("Entity");
            let name = CString::new(name).map_err(|_| "Entity name contains a NUL byte")?;
            let id = unsafe { RoeScene_CreateEntity(native, name.as_ptr()) };
            if id == 0 { return Err("Native entity creation failed".to_string()); }
            let vec3 = |key: &str, defaults: [f32;3]| -> Result<[f32;3], String> {
                let Some(value) = item.get(key) else { return Ok(defaults); };
                let Some(array) = value.as_array() else {
                    return Err(format!("Entity {name:?} has invalid {key}: expected a 3-number array"));
                };
                if array.len() != 3 {
                    return Err(format!("Entity {name:?} has invalid {key}: expected exactly 3 numbers"));
                }
                let mut out = [0.0f32; 3];
                for i in 0..3 {
                    let number = array[i].as_f64()
                        .ok_or_else(|| format!("Entity {name:?} has non-numeric {key}[{i}]"))?;
                    let converted = number as f32;
                    if !number.is_finite() || !converted.is_finite() {
                        return Err(format!("Entity {name:?} has non-finite {key}[{i}]"));
                    }
                    out[i] = converted;
                }
                Ok(out)
            };
            let p=vec3("position",[0.0,0.0,0.0])?;
            // The editor stores Euler angles in radians; roe::Transform uses degrees.
            let mut r=vec3("rotation",[0.0,0.0,0.0])?;
            for angle in &mut r { *angle = angle.to_degrees(); }
            let s=vec3("scale",[1.0,1.0,1.0])?;
            let ok=unsafe { RoeScene_SetTransform(native,id,p[0],p[1],p[2],r[0],r[1],r[2],s[0],s[1],s[2]) };
            if ok==0 { return Err("Native transform synchronization failed".to_string()); }
            // Read the transform back from C++ so a successful save proves the
            // editor-to-native bridge preserved the actual native scene state.
            let (mut rp,mut rr,mut rs)=([0.0f32;3],[0.0f32;3],[0.0f32;3]);
            let read_ok=unsafe { RoeScene_GetTransform(native,id,
                &mut rp[0],&mut rp[1],&mut rp[2],
                &mut rr[0],&mut rr[1],&mut rr[2],
                &mut rs[0],&mut rs[1],&mut rs[2]) };
            if read_ok==0 { return Err("Native transform readback failed".to_string()); }
            let close=|a:f32,b:f32| (a-b).abs() <= 1.0e-4;
            if !(0..3).all(|i| close(p[i],rp[i]) && close(r[i],rr[i]) && close(s[i],rs[i])) {
                return Err("Native transform round-trip validation failed".to_string());
            }
        }
        let count=unsafe { RoeScene_GetEntityCount(native) };
        let bytes=serde_json::to_vec_pretty(&parsed).map_err(|e| format!("Could not encode scene: {e}"))?;
        fs::write(&path,bytes).map_err(|e| format!("Could not save scene: {e}"))?;
        Ok(count)
    })();
    unsafe { RoeScene_Destroy(native); }
    result
}

#[tauri::command]
fn load_scene(project_path: String) -> Result<String, String> {
    let path = scene_file(&project_path)?;
    let raw = fs::read_to_string(path).map_err(|error| format!("Could not load scene: {error}"))?;
    let parsed: serde_json::Value = serde_json::from_str(&raw)
        .map_err(|error| format!("Saved scene JSON is invalid: {error}"))?;
    let version = parsed.get("version").and_then(|v| v.as_u64()).unwrap_or(0);
    let objects = parsed.get("objects").and_then(|v| v.as_array())
        .ok_or("Saved scene has no objects array")?;
    if parsed.get("format").and_then(|v| v.as_str()) != Some("roe-scene-preview")
        || !(version == 1 || version == 2) {
        return Err("Unsupported saved scene document".into());
    }

    // Validate the persisted snapshot by rebuilding it in the native scene layer
    // before handing it back to the editor for reconstruction.
    let scene_name = CString::new("LoadedScene").unwrap();
    let native = unsafe { RoeScene_Create(scene_name.as_ptr()) };
    if native.is_null() { return Err("Native C++ scene creation failed while loading".into()); }
    let result = (|| {
        for item in objects {
            let entity_name = item.get("name").and_then(|v| v.as_str()).unwrap_or("Entity");
            let c_name = CString::new(entity_name)
                .map_err(|_| "Saved entity name contains a NUL byte")?;
            let id = unsafe { RoeScene_CreateEntity(native, c_name.as_ptr()) };
            if id == 0 { return Err("Native entity creation failed while loading".to_string()); }
            let vec3 = |key: &str, defaults: [f32; 3]| -> Result<[f32; 3], String> {
                let Some(value) = item.get(key) else { return Ok(defaults); };
                let Some(array) = value.as_array() else {
                    return Err(format!("Entity {entity_name:?} has invalid {key}: expected a 3-number array"));
                };
                if array.len() != 3 {
                    return Err(format!("Entity {entity_name:?} has invalid {key}: expected exactly 3 numbers"));
                }
                let mut out = [0.0f32; 3];
                for i in 0..3 {
                    let number = array[i].as_f64()
                        .ok_or_else(|| format!("Entity {entity_name:?} has non-numeric {key}[{i}]"))?;
                    let converted = number as f32;
                    if !number.is_finite() || !converted.is_finite() {
                        return Err(format!("Entity {entity_name:?} has non-finite {key}[{i}]"));
                    }
                    out[i] = converted;
                }
                Ok(out)
            };
            let p = vec3("position", [0.0, 0.0, 0.0])?;
            // Keep native scene rotation convention (degrees) consistent with roe::Transform.
            let mut r = vec3("rotation", [0.0, 0.0, 0.0])?;
            for angle in &mut r { *angle = angle.to_degrees(); }
            let s = vec3("scale", [1.0, 1.0, 1.0])?;
            if unsafe { RoeScene_SetTransform(native, id, p[0],p[1],p[2],r[0],r[1],r[2],s[0],s[1],s[2]) } == 0 {
                return Err("Native transform synchronization failed while loading".into());
            }
            let (mut rp, mut rr, mut rs) = ([0.0f32; 3], [0.0f32; 3], [0.0f32; 3]);
            if unsafe { RoeScene_GetTransform(native, id,
                &mut rp[0], &mut rp[1], &mut rp[2],
                &mut rr[0], &mut rr[1], &mut rr[2],
                &mut rs[0], &mut rs[1], &mut rs[2]) } == 0 {
                return Err("Native transform readback failed while loading".into());
            }
            let close = |a: f32, b: f32| (a - b).abs() <= 1.0e-4;
            if !(0..3).all(|i| close(p[i], rp[i]) && close(r[i], rr[i]) && close(s[i], rs[i])) {
                return Err("Native transform round-trip validation failed while loading".into());
            }
        }
        let count = unsafe { RoeScene_GetEntityCount(native) };
        if count as usize != objects.len() {
            return Err("Native scene entity count mismatch while loading".into());
        }
        Ok(raw)
    })();
    unsafe { RoeScene_Destroy(native); }
    result
}

#[tauri::command]
fn choose_directory(app: tauri::AppHandle) -> Option<String> {
    app.dialog()
        .file()
        .blocking_pick_folder()
        .map(|path| path.to_string())
}

#[tauri::command]
fn choose_project(app: tauri::AppHandle) -> Option<String> {
    app.dialog()
        .file()
        .blocking_pick_folder()
        .map(|path| path.to_string())
}

fn main() {
    tauri::Builder::default()
        .plugin(tauri_plugin_dialog::init())
        .invoke_handler(tauri::generate_handler![
            create_project,
            register_project,
            open_project,
            save_scene,
            load_scene,
            choose_directory,
            choose_project
        ])
        .run(tauri::generate_context!())
        .expect("error while running Real Omni Engine");
}
