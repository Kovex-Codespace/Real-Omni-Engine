use serde::Serialize;
use std::{
    fs,
    path::{Path, PathBuf},
};
use tauri_plugin_dialog::DialogExt;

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
fn save_scene(project_path: String, scene_json: String) -> Result<(), String> {
    let path = scene_file(&project_path)?;
    let parsed: serde_json::Value = serde_json::from_str(&scene_json)
        .map_err(|error| format!("Invalid scene JSON: {error}"))?;
    if parsed.get("format").and_then(|v| v.as_str()) != Some("roe-scene-preview")
        || parsed.get("version").and_then(|v| v.as_u64()) != Some(1)
        || !parsed.get("objects").and_then(|v| v.as_array()).is_some()
    {
        return Err("Unsupported scene document".into());
    }
    let bytes = serde_json::to_vec_pretty(&parsed)
        .map_err(|error| format!("Could not encode scene: {error}"))?;
    fs::write(path, bytes).map_err(|error| format!("Could not save scene: {error}"))
}

#[tauri::command]
fn load_scene(project_path: String) -> Result<String, String> {
    let path = scene_file(&project_path)?;
    fs::read_to_string(path).map_err(|error| format!("Could not load scene: {error}"))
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
