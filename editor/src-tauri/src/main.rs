use serde::{Deserialize, Serialize};
use std::ffi::{c_char, CString};
use std::{
    collections::HashMap,
    fs,
    path::{Path, PathBuf},
    sync::Mutex,
};
use tauri_plugin_dialog::DialogExt;
unsafe extern "C" {
    fn RoeScene_Create(name: *const c_char) -> *mut std::ffi::c_void;
    fn RoeScene_Destroy(scene: *mut std::ffi::c_void);
    fn RoeScene_CreateEntity(scene: *mut std::ffi::c_void, name: *const c_char) -> u64;
    fn RoeScene_DestroyEntity(scene: *mut std::ffi::c_void, entity: u64) -> i32;
    fn RoeScene_SetTransform(
        scene: *mut std::ffi::c_void,
        entity: u64,
        px: f32,
        py: f32,
        pz: f32,
        rx: f32,
        ry: f32,
        rz: f32,
        sx: f32,
        sy: f32,
        sz: f32,
    ) -> i32;
    fn RoeScene_GetEntityCount(scene: *mut std::ffi::c_void) -> u32;
    fn RoeScene_GetTransform(
        scene: *mut std::ffi::c_void,
        entity: u64,
        px: *mut f32,
        py: *mut f32,
        pz: *mut f32,
        rx: *mut f32,
        ry: *mut f32,
        rz: *mut f32,
        sx: *mut f32,
        sy: *mut f32,
        sz: *mut f32,
    ) -> i32;
    fn RoeScene_SetParent(scene: *mut std::ffi::c_void, entity: u64, parent: u64) -> i32;
    fn RoeScene_SetMaterial(
        scene: *mut std::ffi::c_void,
        entity: u64,
        r: f32,
        g: f32,
        b: f32,
        a: f32,
        base_color_texture: *const c_char,
    ) -> i32;
    fn RoeScene_ClearMaterial(scene: *mut std::ffi::c_void, entity: u64) -> i32;
    fn RoeScene_GetMaterial(
        scene: *mut std::ffi::c_void,
        entity: u64,
        r: *mut f32,
        g: *mut f32,
        b: *mut f32,
        a: *mut f32,
        texture_out: *mut c_char,
        texture_capacity: u32,
    ) -> i32;
    fn RoeScene_SetMaterialRoughness(
        scene: *mut std::ffi::c_void,
        entity: u64,
        roughness: f32,
    ) -> i32;
    fn RoeScene_GetMaterialRoughness(
        scene: *mut std::ffi::c_void,
        entity: u64,
        roughness_out: *mut f32,
    ) -> i32;
    fn RoeScene_SetSprite(
        scene: *mut std::ffi::c_void,
        entity: u64,
        texture: *const c_char,
        width: f32,
        height: f32,
        sort_order: i32,
    ) -> i32;
    fn RoeScene_ClearSprite(scene: *mut std::ffi::c_void, entity: u64) -> i32;
    fn RoeScene_GetSprite(
        scene: *mut std::ffi::c_void,
        entity: u64,
        texture_out: *mut c_char,
        texture_capacity: u32,
        width: *mut f32,
        height: *mut f32,
        sort_order: *mut i32,
    ) -> i32;
    fn RoeScene_SetText(
        scene: *mut std::ffi::c_void,
        entity: u64,
        text: *const c_char,
        size: f32,
        sort_order: i32,
        r: f32,
        g: f32,
        b: f32,
        a: f32,
    ) -> i32;
    fn RoeScene_ClearText(scene: *mut std::ffi::c_void, entity: u64) -> i32;
    fn RoeScene_GetText(
        scene: *mut std::ffi::c_void,
        entity: u64,
        text_out: *mut c_char,
        text_capacity: u32,
        size: *mut f32,
        sort_order: *mut i32,
        r: *mut f32,
        g: *mut f32,
        b: *mut f32,
        a: *mut f32,
    ) -> i32;
    fn RoeScene_GetParent(scene: *mut std::ffi::c_void, entity: u64) -> u64;
    fn RoeScene_GetChildCount(scene: *mut std::ffi::c_void, entity: u64) -> u32;
    fn RoeScene_GetChildren(
        scene: *mut std::ffi::c_void,
        entity: u64,
        out: *mut u64,
        capacity: u32,
    ) -> u32;
    // Asset-import bridge (slice 6): real Assimp importer when it was
    // available at build time, otherwise a stub reporting unavailable.
    fn RoeAssets_IsAvailable() -> i32;
    fn RoeAssets_InstantiateModelFromSource(
        scene: *mut std::ffi::c_void,
        project_root: *const c_char,
        source: *const c_char,
        name: *const c_char,
        out_root: *mut u64,
        out_entities: *mut u64,
        capacity: u32,
        error: *mut c_char,
        error_capacity: u32,
    ) -> u32;
    // Play session bridge (v0.6 slice 2): native physics Play/Stop.
    fn RoePlay_Create() -> *mut std::ffi::c_void;
    fn RoePlay_Destroy(session: *mut std::ffi::c_void);
    fn RoePlay_StartProject(
        session: *mut std::ffi::c_void,
        scene_json: *const c_char,
        target_id: u64,
        project_root: *const c_char,
        error: *mut c_char,
        error_capacity: u32,
    ) -> i32;
    fn RoePlay_DrainScriptLogs(
        session: *mut std::ffi::c_void,
        out: *mut c_char,
        capacity: u32,
    ) -> u32;
    fn RoePlay_GetScriptText(
        session: *mut std::ffi::c_void,
        name: *const c_char,
        out: *mut c_char,
        capacity: u32,
    ) -> u32;
    fn RoePlay_Step(session: *mut std::ffi::c_void, dt: f32, input_mask: u32) -> i32;
    fn RoePlay_Stop(session: *mut std::ffi::c_void);
    fn RoePlay_GetPositions(
        session: *mut std::ffi::c_void,
        ids_out: *mut u64,
        xyz_out: *mut f32,
        capacity: u32,
    ) -> u32;
}

#[derive(Serialize)]
#[serde(rename_all = "camelCase")]
struct AssetInfo {
    name: String,
    format: String,
    size: u64,
    source_path: String,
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

/// New projects write `project.roe`; older projects used
/// `project.roe.json` and must keep opening, so reads accept both.
fn manifest_path(path: &Path) -> PathBuf {
    path.join("project.roe")
}

fn existing_manifest_path(path: &Path) -> PathBuf {
    let current = manifest_path(path);
    if current.is_file() {
        current
    } else {
        path.join("project.roe.json")
    }
}

fn has_manifest(path: &Path) -> bool {
    existing_manifest_path(path).is_file()
}

/// Canonical containment: `path` (which may not exist yet) must resolve
/// inside `base`, following symlinks in the existing prefix. This is the
/// same rule the C++ texture/model resolvers apply, so a symlinked
/// Assets/ or scene file cannot point the editor outside the project.
fn resolves_within(base: &Path, path: &Path) -> bool {
    let Ok(canonical_base) = base.canonicalize() else {
        return false;
    };
    // Resolve the longest existing prefix, then re-attach the rest.
    let mut existing = path.to_path_buf();
    let mut rest: Vec<std::ffi::OsString> = Vec::new();
    loop {
        if existing.exists() {
            break;
        }
        match (existing.file_name(), existing.parent()) {
            (Some(name), Some(parent)) => {
                rest.push(name.to_os_string());
                existing = parent.to_path_buf();
            }
            _ => return false,
        }
    }
    let Ok(mut resolved) = existing.canonicalize() else {
        return false;
    };
    for part in rest.iter().rev() {
        if part == ".." {
            return false;
        }
        resolved.push(part);
    }
    resolved.starts_with(&canonical_base) && resolved != canonical_base
}

fn is_symlink(path: &Path) -> bool {
    fs::symlink_metadata(path)
        .map(|metadata| metadata.file_type().is_symlink())
        .unwrap_or(false)
}

/// Write via a temporary file in the same folder, then replace the
/// target, so a crash or failure mid-write never destroys the previous
/// file. The temporary file is flushed and synced before the replace.
fn write_file_atomically(path: &Path, bytes: &[u8]) -> Result<(), String> {
    use std::io::Write;
    // Never write through a symlink: the target could be a file outside
    // the project (for example a linked scene file).
    if is_symlink(path) {
        return Err(format!(
            "Refusing to write through a symbolic link: {}",
            path.display()
        ));
    }
    static COUNTER: std::sync::atomic::AtomicU64 = std::sync::atomic::AtomicU64::new(0);
    let next = || COUNTER.fetch_add(1, std::sync::atomic::Ordering::Relaxed);
    let parent = path.parent().unwrap_or_else(|| Path::new("."));
    let file_name = path
        .file_name()
        .map(|name| name.to_string_lossy().into_owned())
        .unwrap_or_else(|| "file".into());
    let temp = parent.join(format!(
        ".{file_name}.tmp-{}-{}",
        std::process::id(),
        next()
    ));
    let write_temp = (|| -> Result<(), String> {
        let mut file = fs::File::create(&temp)
            .map_err(|error| format!("Could not write {}: {error}", path.display()))?;
        file.write_all(bytes)
            .map_err(|error| format!("Could not write {}: {error}", path.display()))?;
        file.sync_all()
            .map_err(|error| format!("Could not finish writing {}: {error}", path.display()))?;
        Ok(())
    })();
    if let Err(error) = write_temp {
        let _ = fs::remove_file(&temp);
        return Err(error);
    }
    #[cfg(windows)]
    {
        // rename does not replace an existing file on Windows, so swap
        // through a backup name and restore it if the replace fails.
        let backup = parent.join(format!(
            ".{file_name}.bak-{}-{}",
            std::process::id(),
            next()
        ));
        let had_target = path.exists();
        if had_target {
            if let Err(error) = fs::rename(path, &backup) {
                let _ = fs::remove_file(&temp);
                return Err(format!("Could not replace {}: {error}", path.display()));
            }
        }
        if let Err(error) = fs::rename(&temp, path) {
            if had_target {
                let _ = fs::rename(&backup, path);
            }
            let _ = fs::remove_file(&temp);
            return Err(format!("Could not replace {}: {error}", path.display()));
        }
        if had_target {
            let _ = fs::remove_file(&backup);
        }
        Ok(())
    }
    #[cfg(not(windows))]
    {
        fs::rename(&temp, path).map_err(|error| {
            let _ = fs::remove_file(&temp);
            format!("Could not replace {}: {error}", path.display())
        })
    }
}

// ---------------------------------------------------------------------------
// Persistent native scene session
//
// Before this slice, `save_scene`/`load_scene` rebuilt a throwaway native
// C++ scene on every call, validated it, and destroyed it. The editor now
// keeps one native scene alive for the whole editing session, so hierarchy
// and inspector edits sync to the same native scene the save/load path
// validates. The scene pane's primary rendering is the native embedded
// viewport; Three.js remains the labeled fallback preview plus model
// loading and gizmo/orbit interaction.
//
// The handle is stored as a `usize` address so the state stays `Send + Sync`.
// It is only ever a `BridgeScene*` created by `RoeScene_Create` and is
// destroyed exactly once, on close or replacement. Bridge entity ids are
// stable for the lifetime of the scene (the bridge only appends to its
// entity list), so the editor-id map below stays valid across save/load.
// ---------------------------------------------------------------------------

#[derive(Default)]
struct NativeSession {
    handle: Option<usize>,
    /// Set when loading the saved scene failed. While set, `save_scene`
    /// refuses to write, so a broken scene file is never overwritten by
    /// the empty/partial editor state. Cleared by a successful load or
    /// by opening a fresh native session.
    load_failed: Option<String>,
    /// Editor stable `id` (persisted in scene documents) -> native bridge id.
    entities: HashMap<u64, u64>,
}

#[derive(Default)]
struct NativeSceneState {
    inner: Mutex<NativeSession>,
}

fn session_handle(session: &NativeSession) -> Result<*mut std::ffi::c_void, String> {
    match session.handle {
        Some(address) => Ok(address as *mut std::ffi::c_void),
        None => Err("No native scene session is open".into()),
    }
}

fn native_id_for(session: &NativeSession, editor_id: u64) -> Result<u64, String> {
    session
        .entities
        .get(&editor_id)
        .copied()
        .ok_or_else(|| format!("Editor entity {editor_id} has no native entity in this session"))
}

fn editor_id_for(session: &NativeSession, native_id: u64) -> Option<u64> {
    session
        .entities
        .iter()
        .find_map(|(editor, native)| (*native == native_id).then_some(*editor))
}

/// Destroy the current native scene (if any) and start an empty one.
fn reset_session(session: &mut NativeSession, name: &str) -> Result<*mut std::ffi::c_void, String> {
    if let Some(address) = session.handle.take() {
        unsafe { RoeScene_Destroy(address as *mut std::ffi::c_void) };
    }
    session.entities.clear();
    session.load_failed = None;
    let c_name = CString::new(name).map_err(|_| "Scene name contains a NUL byte")?;
    let handle = unsafe { RoeScene_Create(c_name.as_ptr()) };
    if handle.is_null() {
        return Err("Native C++ scene creation failed".into());
    }
    session.handle = Some(handle as usize);
    Ok(handle)
}

fn open_native_session(state: &NativeSceneState, name: &str) -> Result<(), String> {
    let mut session = state
        .inner
        .lock()
        .map_err(|_| "Native scene session is unavailable".to_string())?;
    reset_session(&mut session, name)?;
    Ok(())
}

fn close_native_session(state: &NativeSceneState) {
    let Ok(mut session) = state.inner.lock() else {
        return;
    };
    if let Some(address) = session.handle.take() {
        unsafe { RoeScene_Destroy(address as *mut std::ffi::c_void) };
    }
    session.entities.clear();
    session.load_failed = None;
}

/// Collect every native descendant of `root` (excluding `root` itself).
fn collect_native_descendants(handle: *mut std::ffi::c_void, root: u64) -> Vec<u64> {
    let mut out = Vec::new();
    let mut stack = vec![root];
    while let Some(current) = stack.pop() {
        let total = unsafe { RoeScene_GetChildCount(handle, current) };
        if total == 0 {
            continue;
        }
        let mut children = vec![0u64; total as usize];
        let written =
            unsafe { RoeScene_GetChildren(handle, current, children.as_mut_ptr(), total) };
        for child in children.into_iter().take(written as usize) {
            if child != 0 {
                out.push(child);
                stack.push(child);
            }
        }
    }
    out
}

/// Destroy a mapped native entity and drop the editor-id mapping for it and
/// every native descendant. The C++ scene destroys descendants recursively,
/// so their mappings would otherwise go stale.
fn destroy_mapped_entity(
    session: &mut NativeSession,
    handle: *mut std::ffi::c_void,
    editor_id: u64,
) -> bool {
    let Some(native) = session.entities.get(&editor_id).copied() else {
        return false;
    };
    let descendants = collect_native_descendants(handle, native);
    let destroyed = unsafe { RoeScene_DestroyEntity(handle, native) } == 1;
    session.entities.remove(&editor_id);
    for child in descendants {
        if let Some(child_editor) = editor_id_for(session, child) {
            session.entities.remove(&child_editor);
        }
    }
    destroyed
}

/// Whether the native Assimp importer was linked into this build.
/// `build.rs` compiles a stub with the same symbols when Assimp is
/// absent, so this is a runtime question, not a compile-time one.
fn native_assets_available() -> bool {
    unsafe { RoeAssets_IsAvailable() == 1 }
}

/// Instantiate an imported model in the native scene and map its root to
/// `editor_id`, so the native scene holds the model's real node/mesh
/// hierarchy under the editor object instead of one plain entity.
/// Returns the root native id, or `None` when the importer is
/// unavailable or instantiation fails (callers keep the plain-entity
/// fallback; a missing model file must not fail a whole save/load).
/// An existing plain entity is upgraded in place unless editor-mapped
/// descendants hang under it, which a recursive destroy would orphan.
fn ensure_imported_entity(
    session: &mut NativeSession,
    handle: *mut std::ffi::c_void,
    editor_id: u64,
    name: &str,
    project_path: &str,
    source: &str,
) -> Option<u64> {
    if !native_assets_available() {
        return None;
    }
    if let Some(existing) = session.entities.get(&editor_id).copied() {
        if unsafe { RoeScene_GetChildCount(handle, existing) } > 0 {
            return Some(existing);
        }
        let descendants = collect_native_descendants(handle, existing);
        if descendants
            .iter()
            .any(|child| editor_id_for(session, *child).is_some())
        {
            return None;
        }
    }
    let c_project = CString::new(project_path).ok()?;
    let c_source = CString::new(source).ok()?;
    let c_name = CString::new(name).ok()?;
    let mut root = 0u64;
    let mut error = vec![0u8; 512];
    let created = unsafe {
        RoeAssets_InstantiateModelFromSource(
            handle,
            c_project.as_ptr(),
            c_source.as_ptr(),
            c_name.as_ptr(),
            &mut root,
            std::ptr::null_mut(),
            0,
            error.as_mut_ptr() as *mut c_char,
            error.len() as u32,
        )
    };
    if created == 0 || root == 0 {
        return None;
    }
    if session.entities.contains_key(&editor_id) {
        destroy_mapped_entity(session, handle, editor_id);
    }
    session.entities.insert(editor_id, root);
    Some(root)
}

/// Editor documents store Euler angles in radians; `roe::Transform` uses degrees.
fn editor_rotation_to_degrees(rotation: [f32; 3]) -> [f32; 3] {
    let mut r = rotation;
    for angle in &mut r {
        *angle = angle.to_degrees();
    }
    r
}

fn parse_vec3(item: &serde_json::Value, key: &str, defaults: [f32; 3]) -> Result<[f32; 3], String> {
    let name = item
        .get("name")
        .and_then(|v| v.as_str())
        .unwrap_or("Entity");
    let Some(value) = item.get(key) else {
        return Ok(defaults);
    };
    let Some(array) = value.as_array() else {
        return Err(format!(
            "Entity {name:?} has invalid {key}: expected a 3-number array"
        ));
    };
    if array.len() != 3 {
        return Err(format!(
            "Entity {name:?} has invalid {key}: expected exactly 3 numbers"
        ));
    }
    let mut out = [0.0f32; 3];
    for i in 0..3 {
        let number = array[i]
            .as_f64()
            .ok_or_else(|| format!("Entity {name:?} has non-numeric {key}[{i}]"))?;
        let converted = number as f32;
        if !number.is_finite() || !converted.is_finite() {
            return Err(format!("Entity {name:?} has non-finite {key}[{i}]"));
        }
        out[i] = converted;
    }
    Ok(out)
}

fn readback_transform(handle: *mut std::ffi::c_void, native: u64) -> Result<[f32; 9], String> {
    let (mut p, mut r, mut s) = ([0.0f32; 3], [0.0f32; 3], [0.0f32; 3]);
    let ok = unsafe {
        RoeScene_GetTransform(
            handle, native, &mut p[0], &mut p[1], &mut p[2], &mut r[0], &mut r[1], &mut r[2],
            &mut s[0], &mut s[1], &mut s[2],
        )
    };
    if ok == 0 {
        return Err("Native transform readback failed".into());
    }
    Ok([p[0], p[1], p[2], r[0], r[1], r[2], s[0], s[1], s[2]])
}

/// Parse an object's optional material: `None` when absent/null, otherwise
/// base color RGBA (alpha defaults to 1) and the optional portable texture
/// reference. Mirrors the C++ scene-document rules so a malformed material
/// fails the save instead of being silently dropped.
fn parse_material(
    item: &serde_json::Value,
) -> Result<Option<([f32; 4], Option<String>, f32)>, String> {
    let name = item
        .get("name")
        .and_then(|v| v.as_str())
        .unwrap_or("Entity");
    let Some(value) = item.get("material") else {
        return Ok(None);
    };
    if value.is_null() {
        return Ok(None);
    }
    let Some(object) = value.as_object() else {
        return Err(format!(
            "Entity {name:?} material must be an object or null"
        ));
    };
    let mut rgba = [1.0f32, 1.0, 1.0, 1.0];
    if let Some(color) = object.get("baseColor") {
        let Some(array) = color.as_array() else {
            return Err(format!(
                "Entity {name:?} material baseColor must be an array of 3 or 4 numbers"
            ));
        };
        if array.len() != 3 && array.len() != 4 {
            return Err(format!(
                "Entity {name:?} material baseColor must be an array of 3 or 4 numbers"
            ));
        }
        for (i, entry) in array.iter().enumerate() {
            let number = entry.as_f64().ok_or_else(|| {
                format!("Entity {name:?} material baseColor entries must be numbers")
            })?;
            if !number.is_finite() || !(0.0..=1.0).contains(&number) {
                return Err(format!(
                    "Entity {name:?} material baseColor values must be finite and in [0, 1]"
                ));
            }
            rgba[i] = number as f32;
        }
    }
    let texture = match object.get("baseColorTexture") {
        None | Some(serde_json::Value::Null) => None,
        Some(serde_json::Value::String(text)) if !text.is_empty() => Some(text.clone()),
        Some(serde_json::Value::String(_)) => None,
        Some(_) => {
            return Err(format!(
                "Entity {name:?} material baseColorTexture must be a string or null"
            ))
        }
    };
    let roughness = match object.get("roughness") {
        None | Some(serde_json::Value::Null) => 1.0f32,
        Some(value) => {
            let number = value
                .as_f64()
                .ok_or_else(|| format!("Entity {name:?} material roughness must be a number"))?;
            if !number.is_finite() || !(0.0..=1.0).contains(&number) {
                return Err(format!(
                    "Entity {name:?} material roughness must be finite and in [0, 1]"
                ));
            }
            number as f32
        }
    };
    Ok(Some((rgba, texture, roughness)))
}

/// Push one object's material (or its absence) into the native scene and
/// read it back, so save/load cannot silently lose it.
fn sync_material(
    handle: *mut std::ffi::c_void,
    native: u64,
    item: &serde_json::Value,
) -> Result<(), String> {
    match parse_material(item)? {
        None => {
            if unsafe { RoeScene_ClearMaterial(handle, native) } == 0 {
                return Err("Native material clear failed".into());
            }
            let has = unsafe {
                RoeScene_GetMaterial(
                    handle,
                    native,
                    std::ptr::null_mut(),
                    std::ptr::null_mut(),
                    std::ptr::null_mut(),
                    std::ptr::null_mut(),
                    std::ptr::null_mut(),
                    0,
                )
            };
            if has != 0 {
                return Err("Native material clear round-trip validation failed".into());
            }
            Ok(())
        }
        Some((rgba, texture, roughness)) => {
            let c_texture = match &texture {
                Some(text) => Some(
                    CString::new(text.as_str())
                        .map_err(|_| "Material texture reference contains a NUL byte")?,
                ),
                None => None,
            };
            let texture_ptr = c_texture
                .as_ref()
                .map(|text| text.as_ptr())
                .unwrap_or(std::ptr::null());
            if unsafe {
                RoeScene_SetMaterial(
                    handle,
                    native,
                    rgba[0],
                    rgba[1],
                    rgba[2],
                    rgba[3],
                    texture_ptr,
                )
            } == 0
            {
                return Err(
                    "Native material synchronization failed (invalid color or texture reference)"
                        .into(),
                );
            }
            if unsafe { RoeScene_SetMaterialRoughness(handle, native, roughness) } == 0 {
                return Err(
                    "Native material roughness synchronization failed (must be in [0, 1])".into(),
                );
            }
            let mut back = [0.0f32; 4];
            let mut back_roughness = -1.0f32;
            let mut texture_buf = vec![0u8; 4096];
            let has = unsafe {
                RoeScene_GetMaterial(
                    handle,
                    native,
                    &mut back[0],
                    &mut back[1],
                    &mut back[2],
                    &mut back[3],
                    texture_buf.as_mut_ptr() as *mut c_char,
                    texture_buf.len() as u32,
                )
            };
            if has == 0
                || unsafe { RoeScene_GetMaterialRoughness(handle, native, &mut back_roughness) }
                    == 0
            {
                return Err("Native material round-trip validation failed".into());
            }
            let back_texture =
                unsafe { std::ffi::CStr::from_ptr(texture_buf.as_ptr() as *const c_char) }
                    .to_string_lossy()
                    .into_owned();
            let close = |a: f32, b: f32| (a - b).abs() <= 1.0e-6;
            if !(0..4).all(|i| close(rgba[i], back[i]))
                || !close(roughness, back_roughness)
                || back_texture != texture.clone().unwrap_or_default()
            {
                return Err("Native material round-trip validation failed".into());
            }
            Ok(())
        }
    }
}

/// Parse an object's optional 2D sprite: `None` when absent/null,
/// otherwise (texture, width, height, order). Mirrors the C++ rules
/// (Assets/ reference, supported extension, size in (0, 1000], whole
/// order within +/-1000000) so a malformed sprite fails the save instead
/// of being silently dropped.
fn parse_sprite(item: &serde_json::Value) -> Result<Option<(String, f32, f32, i32)>, String> {
    let name = item
        .get("name")
        .and_then(|v| v.as_str())
        .unwrap_or("Entity");
    let Some(value) = item.get("sprite") else {
        return Ok(None);
    };
    if value.is_null() {
        return Ok(None);
    }
    let Some(object) = value.as_object() else {
        return Err(format!("Entity {name:?} sprite must be an object or null"));
    };
    let texture = object
        .get("texture")
        .and_then(|v| v.as_str())
        .filter(|text| !text.is_empty())
        .ok_or_else(|| format!("Entity {name:?} sprite texture must be a non-empty string"))?
        .to_string();
    let lower = texture.to_lowercase();
    let portable = texture.starts_with("Assets/")
        && !texture.contains('\\')
        && !texture
            .split('/')
            .any(|part| part.is_empty() || part == "." || part == "..")
        && [".png", ".jpg", ".jpeg", ".bmp", ".ppm"]
            .iter()
            .any(|ext| lower.ends_with(ext));
    if !portable {
        return Err(format!(
            "Entity {name:?} sprite texture must be a PNG/JPG/BMP/PPM file inside Assets/"
        ));
    }
    let mut size = [2.0f32, 2.0];
    if let Some(raw) = object.get("size") {
        let array = raw
            .as_array()
            .filter(|a| a.len() == 2)
            .ok_or_else(|| format!("Entity {name:?} sprite size must be an array of 2 numbers"))?;
        for (i, entry) in array.iter().enumerate() {
            let number = entry
                .as_f64()
                .ok_or_else(|| format!("Entity {name:?} sprite size entries must be numbers"))?;
            if !number.is_finite() || number <= 0.0 || number > 1000.0 {
                return Err(format!(
                    "Entity {name:?} sprite size must be finite and in (0, 1000]"
                ));
            }
            size[i] = number as f32;
        }
    }
    let mut order = 0i32;
    if let Some(raw) = object.get("order") {
        let number = raw
            .as_f64()
            .ok_or_else(|| format!("Entity {name:?} sprite order must be a whole number"))?;
        if !number.is_finite()
            || number.fract() != 0.0
            || !(-1_000_000.0..=1_000_000.0).contains(&number)
        {
            return Err(format!(
                "Entity {name:?} sprite order must be a whole number between -1000000 and 1000000"
            ));
        }
        order = number as i32;
    }
    Ok(Some((texture, size[0], size[1], order)))
}

/// Push one object's sprite (or its absence) into the native scene and
/// read it back, so save/load cannot silently lose it.
fn sync_sprite(
    handle: *mut std::ffi::c_void,
    native: u64,
    item: &serde_json::Value,
) -> Result<(), String> {
    match parse_sprite(item)? {
        None => {
            if unsafe { RoeScene_ClearSprite(handle, native) } == 0 {
                return Err("Native sprite clear failed".into());
            }
            let has = unsafe {
                RoeScene_GetSprite(
                    handle,
                    native,
                    std::ptr::null_mut(),
                    0,
                    std::ptr::null_mut(),
                    std::ptr::null_mut(),
                    std::ptr::null_mut(),
                )
            };
            if has != 0 {
                return Err("Native sprite clear round-trip validation failed".into());
            }
            Ok(())
        }
        Some((texture, width, height, order)) => {
            let c_texture = CString::new(texture.as_str())
                .map_err(|_| "Sprite texture reference contains a NUL byte")?;
            if unsafe {
                RoeScene_SetSprite(handle, native, c_texture.as_ptr(), width, height, order)
            } == 0
            {
                return Err(
                    "Native sprite synchronization failed (invalid texture reference or size)"
                        .into(),
                );
            }
            let mut back_size = [0.0f32; 2];
            let mut back_order = 0i32;
            let mut texture_buf = vec![0u8; 4096];
            let has = unsafe {
                RoeScene_GetSprite(
                    handle,
                    native,
                    texture_buf.as_mut_ptr() as *mut c_char,
                    texture_buf.len() as u32,
                    &mut back_size[0],
                    &mut back_size[1],
                    &mut back_order,
                )
            };
            if has == 0 {
                return Err("Native sprite round-trip validation failed".into());
            }
            let back_texture =
                unsafe { std::ffi::CStr::from_ptr(texture_buf.as_ptr() as *const c_char) }
                    .to_string_lossy()
                    .into_owned();
            let close = |a: f32, b: f32| (a - b).abs() <= 1.0e-6;
            if back_texture != texture
                || !close(width, back_size[0])
                || !close(height, back_size[1])
                || order != back_order
            {
                return Err("Native sprite round-trip validation failed".into());
            }
            Ok(())
        }
    }
}

/// Parse an object's optional 2D text: `None` when absent/null, otherwise
/// (text, size, order, color). Printable ASCII only for now; Japanese
/// text is rejected with a clear error, matching the native side.
fn parse_text(item: &serde_json::Value) -> Result<Option<(String, f32, i32, [f32; 4])>, String> {
    let name = item
        .get("name")
        .and_then(|v| v.as_str())
        .unwrap_or("Entity");
    let Some(value) = item.get("text") else {
        return Ok(None);
    };
    if value.is_null() {
        return Ok(None);
    }
    let Some(object) = value.as_object() else {
        return Err(format!("Entity {name:?} text must be an object or null"));
    };
    let text = object
        .get("text")
        .and_then(|v| v.as_str())
        .filter(|text| !text.is_empty())
        .ok_or_else(|| format!("Entity {name:?} text text must be a non-empty string"))?
        .to_string();
    if text.len() > 256 || !text.bytes().all(|b| (0x20..=0x7e).contains(&b)) {
        return Err(format!(
            "Entity {name:?} text supports printable ASCII only for now (Japanese text is not supported yet)"
        ));
    }
    let mut size = 1.0f32;
    if let Some(raw) = object.get("size") {
        let number = raw
            .as_f64()
            .ok_or_else(|| format!("Entity {name:?} text size must be a number"))?;
        if !number.is_finite() || number <= 0.0 || number > 1000.0 {
            return Err(format!(
                "Entity {name:?} text size must be finite and in (0, 1000]"
            ));
        }
        size = number as f32;
    }
    let mut order = 0i32;
    if let Some(raw) = object.get("order") {
        let number = raw
            .as_f64()
            .ok_or_else(|| format!("Entity {name:?} text order must be a whole number"))?;
        if !number.is_finite()
            || number.fract() != 0.0
            || !(-1_000_000.0..=1_000_000.0).contains(&number)
        {
            return Err(format!(
                "Entity {name:?} text order must be a whole number between -1000000 and 1000000"
            ));
        }
        order = number as i32;
    }
    let mut color = [1.0f32, 1.0, 1.0, 1.0];
    if let Some(raw) = object.get("color") {
        let array = raw
            .as_array()
            .filter(|a| a.len() == 3 || a.len() == 4)
            .ok_or_else(|| {
                format!("Entity {name:?} text color must be an array of 3 or 4 numbers")
            })?;
        for (i, entry) in array.iter().enumerate() {
            let number = entry
                .as_f64()
                .ok_or_else(|| format!("Entity {name:?} text color entries must be numbers"))?;
            if !number.is_finite() || !(0.0..=1.0).contains(&number) {
                return Err(format!(
                    "Entity {name:?} text color values must be finite and in [0, 1]"
                ));
            }
            color[i] = number as f32;
        }
    }
    Ok(Some((text, size, order, color)))
}

/// Push one object's text (or its absence) into the native scene and
/// read it back, so save/load cannot silently lose it.
fn sync_text(
    handle: *mut std::ffi::c_void,
    native: u64,
    item: &serde_json::Value,
) -> Result<(), String> {
    match parse_text(item)? {
        None => {
            if unsafe { RoeScene_ClearText(handle, native) } == 0 {
                return Err("Native text clear failed".into());
            }
            let has = unsafe {
                RoeScene_GetText(
                    handle,
                    native,
                    std::ptr::null_mut(),
                    0,
                    std::ptr::null_mut(),
                    std::ptr::null_mut(),
                    std::ptr::null_mut(),
                    std::ptr::null_mut(),
                    std::ptr::null_mut(),
                    std::ptr::null_mut(),
                )
            };
            if has != 0 {
                return Err("Native text clear round-trip validation failed".into());
            }
            Ok(())
        }
        Some((text, size, order, color)) => {
            let c_text = CString::new(text.as_str()).map_err(|_| "Text contains a NUL byte")?;
            if unsafe {
                RoeScene_SetText(
                    handle,
                    native,
                    c_text.as_ptr(),
                    size,
                    order,
                    color[0],
                    color[1],
                    color[2],
                    color[3],
                )
            } == 0
            {
                return Err("Native text synchronization failed (invalid text)".into());
            }
            let mut back_size = 0.0f32;
            let mut back_order = 0i32;
            let mut back_color = [0.0f32; 4];
            let mut text_buf = vec![0u8; 1024];
            let has = unsafe {
                RoeScene_GetText(
                    handle,
                    native,
                    text_buf.as_mut_ptr() as *mut c_char,
                    text_buf.len() as u32,
                    &mut back_size,
                    &mut back_order,
                    &mut back_color[0],
                    &mut back_color[1],
                    &mut back_color[2],
                    &mut back_color[3],
                )
            };
            if has == 0 {
                return Err("Native text round-trip validation failed".into());
            }
            let back_text = unsafe { std::ffi::CStr::from_ptr(text_buf.as_ptr() as *const c_char) }
                .to_string_lossy()
                .into_owned();
            let close = |a: f32, b: f32| (a - b).abs() <= 1.0e-6;
            if back_text != text
                || !close(size, back_size)
                || order != back_order
                || !(0..4).all(|i| close(color[i], back_color[i]))
            {
                return Err("Native text round-trip validation failed".into());
            }
            Ok(())
        }
    }
}

/// Document version 3 stores parent-local transforms, matching the native
/// scene and the editor hierarchy. Version 1/2 stored world-space
/// transforms; convert those to local on the way into the native scene
/// (local = inverse(parent world) * child world) so world placement is
/// preserved. Mirrors the C++ scene-document migration.
fn compose_world(position: [f64; 3], rotation: [f64; 3], scale: [f64; 3]) -> [f64; 16] {
    let (sx, cx) = rotation[0].sin_cos();
    let (sy, cy) = rotation[1].sin_cos();
    let (sz, cz) = rotation[2].sin_cos();
    let mut m = [0.0; 16];
    m[0] = cz * cy * scale[0];
    m[1] = sz * cy * scale[0];
    m[2] = -sy * scale[0];
    m[4] = (cz * sy * sx - sz * cx) * scale[1];
    m[5] = (sz * sy * sx + cz * cx) * scale[1];
    m[6] = cy * sx * scale[1];
    m[8] = (cz * sy * cx + sz * sx) * scale[2];
    m[9] = (sz * sy * cx - cz * sx) * scale[2];
    m[10] = cy * cx * scale[2];
    m[12] = position[0];
    m[13] = position[1];
    m[14] = position[2];
    m[15] = 1.0;
    m
}

fn multiply_mat4(a: &[f64; 16], b: &[f64; 16]) -> [f64; 16] {
    let mut r = [0.0; 16];
    for c in 0..4 {
        for row in 0..4 {
            for k in 0..4 {
                r[c * 4 + row] += a[k * 4 + row] * b[c * 4 + k];
            }
        }
    }
    r
}

fn invert_affine(m: &[f64; 16]) -> Option<[f64; 16]> {
    let (a, b, c) = (m[0], m[4], m[8]);
    let (d, e, f) = (m[1], m[5], m[9]);
    let (g, h, i) = (m[2], m[6], m[10]);
    let det = a * (e * i - f * h) - b * (d * i - f * g) + c * (d * h - e * g);
    if !det.is_finite() || det.abs() < 1e-12 {
        return None;
    }
    let inv = 1.0 / det;
    let mut out = [0.0; 16];
    out[0] = (e * i - f * h) * inv;
    out[4] = (c * h - b * i) * inv;
    out[8] = (b * f - c * e) * inv;
    out[1] = (f * g - d * i) * inv;
    out[5] = (a * i - c * g) * inv;
    out[9] = (c * d - a * f) * inv;
    out[2] = (d * h - e * g) * inv;
    out[6] = (b * g - a * h) * inv;
    out[10] = (a * e - b * d) * inv;
    out[12] = -(out[0] * m[12] + out[4] * m[13] + out[8] * m[14]);
    out[13] = -(out[1] * m[12] + out[5] * m[13] + out[9] * m[14]);
    out[14] = -(out[2] * m[12] + out[6] * m[13] + out[10] * m[14]);
    out[15] = 1.0;
    Some(out)
}

fn decompose_local(m: &[f64; 16]) -> ([f64; 3], [f64; 3], [f64; 3]) {
    let position = [m[12], m[13], m[14]];
    let mut scale = [0.0; 3];
    let mut r = [[0.0; 3]; 3]; // r[row][col]
    for col in 0..3 {
        scale[col] = (m[col * 4].powi(2) + m[col * 4 + 1].powi(2) + m[col * 4 + 2].powi(2)).sqrt();
        let inv = if scale[col] > 0.0 {
            1.0 / scale[col]
        } else {
            0.0
        };
        for row in 0..3 {
            r[row][col] = m[col * 4 + row] * inv;
        }
    }
    let det = r[0][0] * (r[1][1] * r[2][2] - r[1][2] * r[2][1])
        - r[0][1] * (r[1][0] * r[2][2] - r[1][2] * r[2][0])
        + r[0][2] * (r[1][0] * r[2][1] - r[1][1] * r[2][0]);
    if det < 0.0 {
        scale[0] = -scale[0];
        for row in 0..3 {
            r[row][0] = -r[row][0];
        }
    }
    let y = (-r[2][0]).clamp(-1.0, 1.0).asin();
    let (x, z) = if y.cos().abs() > 1e-6 {
        (r[2][1].atan2(r[2][2]), r[1][0].atan2(r[0][0]))
    } else {
        (r[1][1].atan2(r[1][2]), 0.0)
    };
    (position, [x, y, z], scale)
}

fn localize_legacy_objects(objects: &[serde_json::Value]) -> Vec<serde_json::Value> {
    let read = |item: &serde_json::Value, key: &str, defaults: [f64; 3]| -> [f64; 3] {
        let mut out = defaults;
        if let Some(array) = item.get(key).and_then(|v| v.as_array()) {
            for i in 0..3.min(array.len()) {
                if let Some(n) = array[i].as_f64() {
                    out[i] = n;
                }
            }
        }
        out
    };
    let world: Vec<[f64; 16]> = objects
        .iter()
        .map(|item| {
            compose_world(
                read(item, "position", [0.0, 0.0, 0.0]),
                read(item, "rotation", [0.0, 0.0, 0.0]),
                read(item, "scale", [1.0, 1.0, 1.0]),
            )
        })
        .collect();
    let mut by_id = std::collections::HashMap::new();
    for (index, item) in objects.iter().enumerate() {
        if let Some(id) = item.get("id").and_then(|v| v.as_u64()) {
            by_id.insert(id, index);
        }
    }
    let mut out = objects.to_vec();
    for (index, item) in objects.iter().enumerate() {
        let Some(parent_id) = item.get("parent").and_then(|v| v.as_u64()) else {
            continue;
        };
        let Some(&parent_index) = by_id.get(&parent_id) else {
            continue;
        };
        if parent_index == index {
            continue;
        }
        let Some(inverse) = invert_affine(&world[parent_index]) else {
            continue;
        };
        let (position, rotation, scale) = decompose_local(&multiply_mat4(&inverse, &world[index]));
        out[index]["position"] = serde_json::json!(position);
        out[index]["rotation"] = serde_json::json!(rotation);
        out[index]["scale"] = serde_json::json!(scale);
    }
    out
}

/// Synchronize a parsed scene document into the persistent native scene.
///
/// Entities are matched by their stable editor `id` (persisted in the
/// document). New ids create native entities, ids missing from the document
/// are pruned, and parents are applied in a second pass so a parent defined
/// later in the document still works. After the sync, every mapped entity's
/// native parent must match the document, and transforms must round-trip
/// to 1e-4. Documents without stable ids cannot be matched, so they rebuild
/// the session from scratch (the pre-slice-2 behaviour).
fn sync_document_into_session(
    state: &NativeSceneState,
    version: u64,
    objects: &[serde_json::Value],
    project_path: Option<&str>,
) -> Result<u32, String> {
    // Version 1/2 transforms are world-space; the native scene is local.
    let localized;
    let objects = if version < 3 {
        localized = localize_legacy_objects(objects);
        &localized
    } else {
        objects
    };
    let mut session = state
        .inner
        .lock()
        .map_err(|_| "Native scene session is unavailable".to_string())?;
    let legacy = objects
        .iter()
        .any(|item| item.get("id").and_then(|v| v.as_u64()).is_none());
    let handle = if session.handle.is_none() || legacy {
        reset_session(&mut session, "EditorScene")?
    } else {
        session
            .handle
            .map(|address| address as *mut std::ffi::c_void)
            .unwrap()
    };
    // Pass 1: create or reuse entities, sync transforms.
    let mut seen: Vec<u64> = Vec::with_capacity(objects.len());
    for item in objects {
        let name = item
            .get("name")
            .and_then(|v| v.as_str())
            .unwrap_or("Entity");
        let editor_id = item.get("id").and_then(|v| v.as_u64());
        // Imported models instantiate their native node/mesh hierarchy
        // under the editor object when the Assimp bridge is linked;
        // otherwise (or when the file is missing) the plain entity
        // below is the fallback, exactly as before slice 6.
        let imported = match (
            editor_id,
            project_path,
            item.get("source").and_then(|v| v.as_str()),
        ) {
            (Some(id), Some(project), Some(source)) if !source.is_empty() => {
                ensure_imported_entity(&mut session, handle, id, name, project, source)
            }
            _ => None,
        };
        let native = match editor_id {
            Some(id) => {
                seen.push(id);
                match imported.or_else(|| session.entities.get(&id).copied()) {
                    Some(existing) => existing,
                    None => {
                        let c_name =
                            CString::new(name).map_err(|_| "Entity name contains a NUL byte")?;
                        let created = unsafe { RoeScene_CreateEntity(handle, c_name.as_ptr()) };
                        if created == 0 {
                            return Err("Native entity creation failed".into());
                        }
                        session.entities.insert(id, created);
                        created
                    }
                }
            }
            None => {
                // Legacy document: unmapped entity, validated only.
                let c_name = CString::new(name).map_err(|_| "Entity name contains a NUL byte")?;
                let created = unsafe { RoeScene_CreateEntity(handle, c_name.as_ptr()) };
                if created == 0 {
                    return Err("Native entity creation failed".into());
                }
                created
            }
        };
        let p = parse_vec3(item, "position", [0.0, 0.0, 0.0])?;
        let r = editor_rotation_to_degrees(parse_vec3(item, "rotation", [0.0, 0.0, 0.0])?);
        let s = parse_vec3(item, "scale", [1.0, 1.0, 1.0])?;
        if unsafe {
            RoeScene_SetTransform(
                handle, native, p[0], p[1], p[2], r[0], r[1], r[2], s[0], s[1], s[2],
            )
        } == 0
        {
            return Err("Native transform synchronization failed".into());
        }
        let back = readback_transform(handle, native)?;
        let close = |a: f32, b: f32| (a - b).abs() <= 1.0e-4;
        if !(0..3)
            .all(|i| close(p[i], back[i]) && close(r[i], back[i + 3]) && close(s[i], back[i + 6]))
        {
            return Err("Native transform round-trip validation failed".into());
        }
        sync_material(handle, native, item)?;
        sync_sprite(handle, native, item)?;
        sync_text(handle, native, item)?;
    }
    // Pass 2: parents. Only call into the C ABI when the native parent
    // differs from the document, so parentless entities are never asked to
    // detach (and a parent defined later in the document still works).
    for item in objects {
        let Some(editor_id) = item.get("id").and_then(|v| v.as_u64()) else {
            continue;
        };
        let native = native_id_for(&session, editor_id)?;
        let expected_editor = item.get("parent").and_then(|v| v.as_u64());
        let current_native = unsafe { RoeScene_GetParent(handle, native) };
        let current_editor = if current_native == 0 {
            None
        } else {
            editor_id_for(&session, current_native)
        };
        if current_editor == expected_editor {
            continue;
        }
        let parent_native = match expected_editor {
            Some(parent_editor) => native_id_for(&session, parent_editor).map_err(|_| {
                format!("Scene document references unknown parent id {parent_editor}")
            })?,
            None => 0,
        };
        if unsafe { RoeScene_SetParent(handle, native, parent_native) } == 0 {
            return Err("Native parent assignment failed (unknown parent or cycle)".into());
        }
    }
    // Pass 3: validate parents read back as the document states.
    for item in objects {
        let Some(editor_id) = item.get("id").and_then(|v| v.as_u64()) else {
            continue;
        };
        let native = native_id_for(&session, editor_id)?;
        let expected = item.get("parent").and_then(|v| v.as_u64());
        let actual_native = unsafe { RoeScene_GetParent(handle, native) };
        let actual = if actual_native == 0 {
            None
        } else {
            editor_id_for(&session, actual_native)
        };
        if actual != expected {
            return Err("Native parent round-trip validation failed".into());
        }
    }
    // Prune native entities whose editor id is no longer in the document,
    // so a save is authoritative for the persistent scene.
    let stale: Vec<u64> = session
        .entities
        .keys()
        .copied()
        .filter(|id| !seen.contains(id))
        .collect();
    for editor_id in stale {
        destroy_mapped_entity(&mut session, handle, editor_id);
    }
    Ok(unsafe { RoeScene_GetEntityCount(handle) })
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
                serde_json::Value::String("Scenes/Main.rsc".into())
            }
        });
        write_file_atomically(
            &manifest_path(&root),
            &serde_json::to_vec_pretty(&manifest)?,
        )
        .map_err(|error| std::io::Error::new(std::io::ErrorKind::Other, error))?;

        if template != "empty" {
            // Same document the editor loads and the CLI writes
            // ("roe-scene-preview" + objects); the old formatVersion /
            // entities shape could not be read back by the editor.
            let scene = serde_json::json!({
                "format": "roe-scene-preview",
                "version": 3,
                "viewport": {
                    "cameraPosition": [8, 6, 10],
                    "orbitTarget": [0, 0.7, 0],
                    "gridVisible": true
                },
                "objects": []
            });
            write_file_atomically(
                &root.join("Scenes/Main.rsc"),
                &serde_json::to_vec_pretty(&scene)?,
            )
            .map_err(|error| std::io::Error::new(std::io::ErrorKind::Other, error))?;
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
    let manifest_file = existing_manifest_path(&path);
    let raw = fs::read_to_string(&manifest_file)
        .map_err(|error| format!("Not a Real Omni project folder: {error}"))?;
    let manifest: serde_json::Value =
        serde_json::from_str(&raw).map_err(|error| format!("Invalid project manifest: {error}"))?;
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
    if !has_manifest(&path) {
        return Err("This folder does not contain project.roe".into());
    }
    Ok(())
}

fn scene_file(project_path: &str) -> Result<PathBuf, String> {
    let root = PathBuf::from(project_path);
    if !has_manifest(&root) {
        return Err("This folder does not contain project.roe".into());
    }
    let scenes = root.join("Scenes");
    if !scenes.is_dir() {
        return Err("Project Scenes folder is missing".into());
    }
    if !resolves_within(&root, &scenes) {
        return Err("Project Scenes folder resolves outside the project".into());
    }
    // Prefer the new name; an older project keeps its legacy scene file
    // name on save instead of silently forking into a second scene.
    let current = scenes.join("Main.rsc");
    let legacy = scenes.join("MainScene.roe.scene.json");
    let file = if current.exists() || !legacy.exists() {
        current
    } else {
        legacy
    };
    if is_symlink(&file) || (file.exists() && !resolves_within(&scenes, &file)) {
        return Err("Scene file resolves outside the project".into());
    }
    Ok(file)
}

#[tauri::command]
fn save_scene(
    state: tauri::State<NativeSceneState>,
    project_path: String,
    scene_json: String,
) -> Result<u32, String> {
    let path = scene_file(&project_path)?;
    {
        let session = state
            .inner
            .lock()
            .map_err(|_| "Native scene session is unavailable".to_string())?;
        if let Some(reason) = &session.load_failed {
            return Err(format!(
                "Save blocked: the saved scene could not be loaded ({reason}). \
                 Fix or remove Scenes/Main.rsc, then reopen the project."
            ));
        }
    }
    let parsed: serde_json::Value = serde_json::from_str(&scene_json)
        .map_err(|error| format!("Invalid scene JSON: {error}"))?;
    let version = parsed.get("version").and_then(|v| v.as_u64()).unwrap_or(0);
    let objects = parsed
        .get("objects")
        .and_then(|v| v.as_array())
        .ok_or("Scene document has no objects array")?;
    if parsed.get("format").and_then(|v| v.as_str()) != Some("roe-scene-preview")
        || !(1..=3).contains(&version)
    {
        return Err("Unsupported scene document".into());
    }

    // Sync into the persistent native scene (create/update/prune, with
    // transform and parent round-trip validation) instead of a throwaway scene.
    let count = sync_document_into_session(&state, version, objects, Some(&project_path))?;
    let bytes =
        serde_json::to_vec_pretty(&parsed).map_err(|e| format!("Could not encode scene: {e}"))?;
    write_file_atomically(&path, &bytes).map_err(|e| format!("Could not save scene: {e}"))?;
    Ok(count)
}

#[tauri::command]
fn load_scene(
    state: tauri::State<NativeSceneState>,
    project_path: String,
) -> Result<String, String> {
    match load_scene_inner(&state, &project_path) {
        Ok(raw) => {
            if let Ok(mut session) = state.inner.lock() {
                session.load_failed = None;
            }
            Ok(raw)
        }
        Err(error) => {
            // A missing scene file (empty template) is a fresh start,
            // not a failure: saving must stay allowed so it can create
            // the file. Anything else blocks saving until reopened.
            if !error.starts_with("NO_SCENE_FILE:") {
                if let Ok(mut session) = state.inner.lock() {
                    session.load_failed = Some(error.clone());
                }
            }
            Err(error)
        }
    }
}

fn load_scene_inner(state: &NativeSceneState, project_path: &str) -> Result<String, String> {
    let path = scene_file(project_path)?;
    if !path.is_file() {
        return Err(
            "NO_SCENE_FILE: no saved scene yet (empty template); saving will create it".into(),
        );
    }
    let raw = fs::read_to_string(path).map_err(|error| format!("Could not load scene: {error}"))?;
    let parsed: serde_json::Value = serde_json::from_str(&raw)
        .map_err(|error| format!("Saved scene JSON is invalid: {error}"))?;
    let version = parsed.get("version").and_then(|v| v.as_u64()).unwrap_or(0);
    let objects = parsed
        .get("objects")
        .and_then(|v| v.as_array())
        .ok_or("Saved scene has no objects array")?;
    if parsed.get("format").and_then(|v| v.as_str()) != Some("roe-scene-preview")
        || !(1..=3).contains(&version)
    {
        return Err("Unsupported saved scene document".into());
    }

    // Rebuild the persistent native scene from the saved document; the
    // editor keeps using the same session afterwards.
    let count = sync_document_into_session(state, version, objects, Some(project_path))?;
    // Imported models add native node/mesh entities under their editor
    // object, so the native count may exceed the document object count.
    if (count as usize) < objects.len() {
        return Err("Native scene entity count mismatch while loading".into());
    }
    Ok(raw)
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

#[derive(Serialize)]
#[serde(rename_all = "camelCase")]
struct NativeEntityInfo {
    editor_id: u64,
    native_id: u64,
    parent_editor_id: Option<u64>,
}

/// Open (or replace) the persistent native scene for a project. The scene
/// starts empty; `load_scene` fills it from the saved document. Loading is
/// separate so a fresh project can start with an empty session.
#[tauri::command]
fn native_scene_open(
    state: tauri::State<NativeSceneState>,
    project_path: String,
) -> Result<(), String> {
    // Validate the project first so a bad path never replaces a live session.
    let _ = scene_file(&project_path)?;
    open_native_session(&state, "EditorScene")
}

/// Destroy the persistent native scene, if one is open.
#[tauri::command]
fn native_scene_close(state: tauri::State<NativeSceneState>) -> Result<(), String> {
    close_native_session(&state);
    Ok(())
}

/// List every entity in the persistent native scene, with the editor ids
/// and parents as the native scene sees them. The editor reconciles its
/// hierarchy and inspector state against this after save/load.
#[tauri::command]
fn native_list_entities(
    state: tauri::State<NativeSceneState>,
) -> Result<Vec<NativeEntityInfo>, String> {
    let session = state
        .inner
        .lock()
        .map_err(|_| "Native scene session is unavailable".to_string())?;
    let handle = session_handle(&session)?;
    let mut infos: Vec<NativeEntityInfo> = session
        .entities
        .iter()
        .map(|(editor, native)| {
            let parent_native = unsafe { RoeScene_GetParent(handle, *native) };
            let parent_editor_id = if parent_native == 0 {
                None
            } else {
                editor_id_for(&session, parent_native)
            };
            NativeEntityInfo {
                editor_id: *editor,
                native_id: *native,
                parent_editor_id,
            }
        })
        .collect();
    infos.sort_by_key(|info| info.editor_id);
    Ok(infos)
}

/// Create a native entity for an editor object, or return the existing one
/// when the editor id was already synced (idempotent across reloads).
/// Rotation in the native scene is in degrees; see `native_set_transform`.
#[tauri::command]
fn native_create_entity(
    state: tauri::State<NativeSceneState>,
    editor_id: u64,
    name: String,
    parent_editor_id: Option<u64>,
) -> Result<u64, String> {
    let mut session = state
        .inner
        .lock()
        .map_err(|_| "Native scene session is unavailable".to_string())?;
    if let Some(existing) = session.entities.get(&editor_id).copied() {
        return Ok(existing);
    }
    let handle = session_handle(&session)?;
    let parent_native = match parent_editor_id {
        Some(parent_editor) => Some(native_id_for(&session, parent_editor)?),
        None => None,
    };
    let c_name = CString::new(name).map_err(|_| "Entity name contains a NUL byte")?;
    let native = unsafe { RoeScene_CreateEntity(handle, c_name.as_ptr()) };
    if native == 0 {
        return Err("Native entity creation failed".into());
    }
    if let Some(parent) = parent_native {
        if unsafe { RoeScene_SetParent(handle, native, parent) } == 0 {
            unsafe { RoeScene_DestroyEntity(handle, native) };
            return Err("Native parent assignment failed (unknown parent or cycle)".into());
        }
    }
    session.entities.insert(editor_id, native);
    Ok(native)
}

#[derive(Serialize)]
#[serde(rename_all = "camelCase")]
struct NativeImportInfo {
    editor_id: u64,
    native_id: u64,
    /// Root + node + mesh entities now in the native scene for this model.
    entity_count: u32,
}

/// Instantiate an imported model in the persistent native scene: the
/// editor object maps to the model root, with the real node/mesh
/// hierarchy as native descendants. Errors when this build has no
/// Assimp importer linked, so the editor can fall back to a plain
/// native entity and say why.
#[tauri::command]
fn native_import_model(
    state: tauri::State<NativeSceneState>,
    editor_id: u64,
    name: String,
    project_path: String,
    source: String,
    parent_editor_id: Option<u64>,
) -> Result<NativeImportInfo, String> {
    if !native_assets_available() {
        return Err(
            "Native model import is unavailable: this editor build was made without Assimp".into(),
        );
    }
    let mut session = state
        .inner
        .lock()
        .map_err(|_| "Native scene session is unavailable".to_string())?;
    let handle = session_handle(&session)?;
    let root = ensure_imported_entity(
        &mut session,
        handle,
        editor_id,
        &name,
        &project_path,
        &source,
    )
    .ok_or_else(|| format!("Native model instantiation failed for {source}"))?;
    if let Some(parent_editor) = parent_editor_id {
        let parent_native = native_id_for(&session, parent_editor)?;
        if unsafe { RoeScene_GetParent(handle, root) } != parent_native
            && unsafe { RoeScene_SetParent(handle, root, parent_native) } == 0
        {
            return Err("Native parent assignment failed (unknown parent or cycle)".into());
        }
    }
    let entity_count = 1 + collect_native_descendants(handle, root).len() as u32;
    Ok(NativeImportInfo {
        editor_id,
        native_id: root,
        entity_count,
    })
}

/// Destroy the native entity for an editor object, including its mapped
/// native descendants. Returns `false` when the editor id was already gone.
#[tauri::command]
fn native_destroy_entity(
    state: tauri::State<NativeSceneState>,
    editor_id: u64,
) -> Result<bool, String> {
    let mut session = state
        .inner
        .lock()
        .map_err(|_| "Native scene session is unavailable".to_string())?;
    if !session.entities.contains_key(&editor_id) {
        return Ok(false);
    }
    let handle = session_handle(&session)?;
    Ok(destroy_mapped_entity(&mut session, handle, editor_id))
}

/// Set an entity's native parent (`None` detaches). Returns `false` when the
/// native scene rejects the change (cycle or self-parent); unknown ids are
/// an error.
#[tauri::command]
fn native_set_parent(
    state: tauri::State<NativeSceneState>,
    editor_id: u64,
    parent_editor_id: Option<u64>,
) -> Result<bool, String> {
    let session = state
        .inner
        .lock()
        .map_err(|_| "Native scene session is unavailable".to_string())?;
    let native = native_id_for(&session, editor_id)?;
    let parent_native = match parent_editor_id {
        Some(parent_editor) => native_id_for(&session, parent_editor)?,
        None => 0,
    };
    let handle = session_handle(&session)?;
    Ok(unsafe { RoeScene_SetParent(handle, native, parent_native) } == 1)
}

/// The editor id of an entity's native parent, or `None` for a root entity.
#[tauri::command]
fn native_get_parent(
    state: tauri::State<NativeSceneState>,
    editor_id: u64,
) -> Result<Option<u64>, String> {
    let session = state
        .inner
        .lock()
        .map_err(|_| "Native scene session is unavailable".to_string())?;
    let native = native_id_for(&session, editor_id)?;
    let handle = session_handle(&session)?;
    let parent_native = unsafe { RoeScene_GetParent(handle, native) };
    Ok(if parent_native == 0 {
        None
    } else {
        editor_id_for(&session, parent_native)
    })
}

/// The editor ids of an entity's native children, in native order.
#[tauri::command]
fn native_get_children(
    state: tauri::State<NativeSceneState>,
    editor_id: u64,
) -> Result<Vec<u64>, String> {
    let session = state
        .inner
        .lock()
        .map_err(|_| "Native scene session is unavailable".to_string())?;
    let native = native_id_for(&session, editor_id)?;
    let handle = session_handle(&session)?;
    let total = unsafe { RoeScene_GetChildCount(handle, native) };
    let mut children = vec![0u64; total as usize];
    if total > 0 {
        let written = unsafe { RoeScene_GetChildren(handle, native, children.as_mut_ptr(), total) };
        children.truncate(written as usize);
    }
    Ok(children
        .into_iter()
        .filter_map(|child| editor_id_for(&session, child))
        .collect())
}

/// Set an entity's native transform. Rotation is in degrees (native
/// convention); the editor converts from radians before calling.
#[tauri::command]
fn native_set_transform(
    state: tauri::State<NativeSceneState>,
    editor_id: u64,
    position: [f32; 3],
    rotation: [f32; 3],
    scale: [f32; 3],
) -> Result<bool, String> {
    let session = state
        .inner
        .lock()
        .map_err(|_| "Native scene session is unavailable".to_string())?;
    let native = native_id_for(&session, editor_id)?;
    let handle = session_handle(&session)?;
    Ok(unsafe {
        RoeScene_SetTransform(
            handle,
            native,
            position[0],
            position[1],
            position[2],
            rotation[0],
            rotation[1],
            rotation[2],
            scale[0],
            scale[1],
            scale[2],
        )
    } == 1)
}

/// Read an entity's native transform back as
/// `[px, py, pz, rx, ry, rz, sx, sy, sz]` with rotation in degrees.
#[tauri::command]
fn native_get_transform(
    state: tauri::State<NativeSceneState>,
    editor_id: u64,
) -> Result<[f32; 9], String> {
    let session = state
        .inner
        .lock()
        .map_err(|_| "Native scene session is unavailable".to_string())?;
    let native = native_id_for(&session, editor_id)?;
    let handle = session_handle(&session)?;
    readback_transform(handle, native)
}

// ---------------------------------------------------------------------------
// Project asset files (slice 3, spec v0.4)
//
// Imported models are stored as portable references ("Assets/<name>.glb")
// in scene documents. The editor copies an imported file into the project
// Assets/ folder on import and reads it back on reopen, so the model reloads
// instead of an empty placeholder. Files travel over the existing invoke
// bridge as base64 (no new crates); the codec below is the only new code.
// ---------------------------------------------------------------------------

const BASE64_ALPHABET: &[u8; 64] =
    b"ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

fn base64_encode(data: &[u8]) -> String {
    let mut out = String::with_capacity(data.len() / 3 * 4 + 4);
    for chunk in data.chunks(3) {
        let b = [
            chunk[0],
            *chunk.get(1).unwrap_or(&0),
            *chunk.get(2).unwrap_or(&0),
        ];
        let n = ((b[0] as u32) << 16) | ((b[1] as u32) << 8) | b[2] as u32;
        out.push(BASE64_ALPHABET[(n >> 18) as usize & 63] as char);
        out.push(BASE64_ALPHABET[(n >> 12) as usize & 63] as char);
        out.push(if chunk.len() > 1 {
            BASE64_ALPHABET[(n >> 6) as usize & 63] as char
        } else {
            '='
        });
        out.push(if chunk.len() > 2 {
            BASE64_ALPHABET[n as usize & 63] as char
        } else {
            '='
        });
    }
    out
}

fn base64_value(byte: u8) -> Result<u32, String> {
    match byte {
        b'A'..=b'Z' => Ok((byte - b'A') as u32),
        b'a'..=b'z' => Ok((byte - b'a' + 26) as u32),
        b'0'..=b'9' => Ok((byte - b'0' + 52) as u32),
        b'+' => Ok(62),
        b'/' => Ok(63),
        _ => Err("Invalid base64 asset data".into()),
    }
}

fn base64_decode(input: &str) -> Result<Vec<u8>, String> {
    let clean: Vec<u8> = input
        .bytes()
        .filter(|byte| !byte.is_ascii_whitespace())
        .collect();
    if clean.len() % 4 != 0 {
        return Err("Invalid base64 asset data".into());
    }
    let mut out = Vec::with_capacity(clean.len() / 4 * 3);
    for (index, quad) in clean.chunks(4).enumerate() {
        let last = index == clean.len() / 4 - 1;
        let padding = quad.iter().rev().take_while(|&&b| b == b'=').count();
        if padding > 2 || (!last && padding > 0) || quad[..4 - padding].contains(&b'=') {
            return Err("Invalid base64 asset data".into());
        }
        let values: Vec<u32> = quad
            .iter()
            .map(|&b| if b == b'=' { Ok(0) } else { base64_value(b) })
            .collect::<Result<Vec<u32>, String>>()?;
        let n = (values[0] << 18) | (values[1] << 12) | (values[2] << 6) | values[3];
        out.push((n >> 16) as u8);
        if padding < 2 {
            out.push((n >> 8) as u8);
        }
        if padding < 1 {
            out.push(n as u8);
        }
    }
    Ok(out)
}

/// A bare model file name (no directories, no traversal) with a supported
/// extension. Used for both imported files and saved references.
fn safe_asset_name(file_name: &str) -> Result<String, String> {
    let clean = file_name.trim();
    if clean.is_empty()
        || clean.contains('/')
        || clean.contains('\\')
        || clean.chars().any(char::is_control)
    {
        return Err("Asset file name must be a simple file name".into());
    }
    let Some((stem, ext)) = clean.rsplit_once('.') else {
        return Err(
            "Asset file needs a model (GLB, glTF, FBX) or texture (PNG, BMP, PPM, JPG) extension"
                .into(),
        );
    };
    if stem.is_empty() || stem == ".." {
        return Err("Asset file name is not valid".into());
    }
    if !matches!(
        ext.to_lowercase().as_str(),
        "glb" | "gltf" | "fbx" | "png" | "bmp" | "ppm" | "jpg" | "jpeg"
    ) {
        return Err(
            "Unsupported asset format (expected GLB, glTF, FBX, PNG, BMP, PPM or JPG)".into(),
        );
    }
    Ok(clean.to_string())
}

/// Resolve a portable asset reference ("Assets/<name>" or a bare "<name>"
/// from older documents) to a file inside the project Assets/ folder.
/// Anything that would escape the folder is rejected.
fn resolve_asset_path(project_path: &str, relative: &str) -> Result<PathBuf, String> {
    let root = PathBuf::from(project_path);
    if !has_manifest(&root) {
        return Err("This folder does not contain project.roe".into());
    }
    let normalized = relative.trim().replace('\\', "/");
    let parts: Vec<&str> = normalized.split('/').collect();
    if parts
        .iter()
        .any(|part| part.is_empty() || *part == "." || *part == "..")
    {
        return Err("Asset reference must stay inside the project Assets folder".into());
    }
    let name = if parts[0] == "Assets" {
        parts[1..].join("/")
    } else {
        normalized.clone()
    };
    let name = safe_asset_name(&name)?;
    let assets_dir = root.join("Assets");
    if !resolves_within(&root, &assets_dir) {
        return Err("Project Assets folder resolves outside the project".into());
    }
    let candidate = assets_dir.join(&name);
    if is_symlink(&candidate) || (candidate.exists() && !resolves_within(&assets_dir, &candidate)) {
        return Err("Asset reference resolves outside the project Assets folder".into());
    }
    Ok(candidate)
}

/// Copy an imported model into the project Assets/ folder and return its
/// portable reference ("Assets/<name>"). An identical file already there is
/// reused; a name clash with different contents gets a numbered suffix.
#[tauri::command]
fn save_asset_file(
    project_path: String,
    file_name: String,
    data_base64: String,
) -> Result<String, String> {
    let root = PathBuf::from(&project_path);
    if !has_manifest(&root) {
        return Err("This folder does not contain project.roe".into());
    }
    let name = safe_asset_name(&file_name)?;
    let bytes = base64_decode(&data_base64)?;
    if bytes.is_empty() {
        return Err("Asset file is empty".into());
    }
    let assets_dir = root.join("Assets");
    fs::create_dir_all(&assets_dir)
        .map_err(|error| format!("Could not create project Assets folder: {error}"))?;
    if !resolves_within(&root, &assets_dir) {
        return Err("Project Assets folder resolves outside the project".into());
    }
    let (stem, ext) = name.rsplit_once('.').unwrap();
    let mut candidate = assets_dir.join(&name);
    if is_symlink(&candidate) {
        // A linked name is never written through; fall through to the
        // numbered-name search below by pretending it clashed.
        candidate = assets_dir.join(format!("{stem}-2.{ext}"));
        if is_symlink(&candidate) || candidate.exists() {
            return Err("Asset file name is taken by a symbolic link".into());
        }
        write_file_atomically(&candidate, &bytes)
            .map_err(|error| format!("Could not save asset file: {error}"))?;
        return Ok(format!(
            "Assets/{}",
            candidate.file_name().unwrap().to_string_lossy()
        ));
    }
    if candidate.exists() {
        if fs::read(&candidate)
            .map_err(|error| format!("Could not read existing asset file: {error}"))?
            == bytes
        {
            return Ok(format!("Assets/{name}"));
        }
        let mut found = false;
        for index in 2..=100u32 {
            let numbered = assets_dir.join(format!("{stem}-{index}.{ext}"));
            if is_symlink(&numbered) {
                continue;
            }
            if !numbered.exists() {
                candidate = numbered;
                found = true;
                break;
            }
            if fs::read(&numbered)
                .map_err(|error| format!("Could not read existing asset file: {error}"))?
                == bytes
            {
                return Ok(format!(
                    "Assets/{}",
                    numbered.file_name().unwrap().to_string_lossy()
                ));
            }
        }
        if !found {
            return Err("Too many conflicting asset files with this name".into());
        }
    }
    write_file_atomically(&candidate, &bytes)
        .map_err(|error| format!("Could not save asset file: {error}"))?;
    Ok(format!(
        "Assets/{}",
        candidate.file_name().unwrap().to_string_lossy()
    ))
}

/// Read a project asset file back as base64, for the editor viewport to
/// reload on reopen. Only portable references under Assets/ are accepted.
#[tauri::command]
fn read_asset_file(project_path: String, relative_path: String) -> Result<String, String> {
    let path = resolve_asset_path(&project_path, &relative_path)?;
    let bytes = fs::read(&path).map_err(|error| format!("Could not read asset file: {error}"))?;
    Ok(base64_encode(&bytes))
}

/// List the project Assets/ folder for the asset browser (spec v0.5).
/// Only regular files directly under Assets/ are listed, with portable
/// "Assets/<name>" references. A missing Assets/ folder is an empty list,
/// never demo content. Symlinks are skipped so the listing cannot point
/// outside the project.
#[tauri::command]
fn list_project_assets(project_path: String) -> Result<Vec<AssetInfo>, String> {
    let root = PathBuf::from(&project_path);
    if !has_manifest(&root) {
        return Err("This folder does not contain project.roe".into());
    }
    let assets_dir = root.join("Assets");
    if assets_dir.exists() && !resolves_within(&root, &assets_dir) {
        return Err("Project Assets folder resolves outside the project".into());
    }
    let mut assets = Vec::new();
    let entries = match fs::read_dir(&assets_dir) {
        Ok(entries) => entries,
        Err(_) => return Ok(assets),
    };
    for entry in entries {
        let entry = entry.map_err(|error| format!("Could not list project assets: {error}"))?;
        let file_type = entry
            .file_type()
            .map_err(|error| format!("Could not inspect project asset: {error}"))?;
        if !file_type.is_file() {
            continue; // directories and symlinks are not listed
        }
        let name = entry.file_name().to_string_lossy().into_owned();
        if safe_asset_name(&name).is_err() {
            continue;
        }
        let size = entry.metadata().map(|metadata| metadata.len()).unwrap_or(0);
        let format = name
            .rsplit_once('.')
            .map(|(_, ext)| ext.to_uppercase())
            .unwrap_or_default();
        assets.push(AssetInfo {
            source_path: format!("Assets/{name}"),
            name,
            format,
            size,
        });
    }
    assets.sort_by(|a, b| a.name.to_lowercase().cmp(&b.name.to_lowercase()));
    Ok(assets)
}

/// Push one editor object's material edit into the live native scene
/// (inspector material editing, spec v0.5). A null material clears it.
#[tauri::command]
fn native_set_material(
    state: tauri::State<NativeSceneState>,
    editor_id: u64,
    material: Option<serde_json::Value>,
) -> Result<(), String> {
    let session = state
        .inner
        .lock()
        .map_err(|_| "Native scene state is poisoned")?;
    let handle = session_handle(&session)?;
    let native = native_id_for(&session, editor_id)?;
    let item = serde_json::json!({ "name": "Entity", "material": material });
    sync_material(handle, native, &item)
}

/// Push one editor object's 2D sprite edit into the live native scene
/// (inspector sprite editing, v0.7). A null sprite clears it.
#[tauri::command]
fn native_set_sprite(
    state: tauri::State<NativeSceneState>,
    editor_id: u64,
    sprite: Option<serde_json::Value>,
) -> Result<(), String> {
    let session = state
        .inner
        .lock()
        .map_err(|_| "Native scene state is poisoned")?;
    let handle = session_handle(&session)?;
    let native = native_id_for(&session, editor_id)?;
    let item = serde_json::json!({ "name": "Entity", "sprite": sprite });
    sync_sprite(handle, native, &item)
}

/// Push one editor object's text edit into the live native scene
/// (inspector text editing, v0.7). A null text clears it.
#[tauri::command]
fn native_set_text(
    state: tauri::State<NativeSceneState>,
    editor_id: u64,
    text: Option<serde_json::Value>,
) -> Result<(), String> {
    let session = state
        .inner
        .lock()
        .map_err(|_| "Native scene state is poisoned")?;
    let handle = session_handle(&session)?;
    let native = native_id_for(&session, editor_id)?;
    let item = serde_json::json!({ "name": "Entity", "text": text });
    sync_text(handle, native, &item)
}

/// Locate the native viewport executable: explicit ROE_NATIVE_VIEWPORT
/// override first, then build outputs near the editor binary / working
/// directory, then PATH. Returns every candidate tried on failure so the
/// editor can show a clear, actionable error (never a silent fallback).
fn find_native_viewport() -> Result<PathBuf, String> {
    let exe_name = if cfg!(windows) {
        "roe_native_viewport.exe"
    } else {
        "roe_native_viewport"
    };
    let mut tried: Vec<PathBuf> = Vec::new();
    let mut check = |candidate: PathBuf| -> Option<PathBuf> {
        if candidate.is_file() {
            Some(candidate)
        } else {
            tried.push(candidate);
            None
        }
    };
    if let Some(override_path) = std::env::var_os("ROE_NATIVE_VIEWPORT") {
        if let Some(found) = check(PathBuf::from(override_path)) {
            return Ok(found);
        }
    }
    let mut bases: Vec<PathBuf> = Vec::new();
    if let Ok(current) = std::env::current_exe() {
        let mut dir = current.parent().map(|p| p.to_path_buf());
        for _ in 0..6 {
            match dir {
                Some(d) => {
                    bases.push(d.clone());
                    dir = d.parent().map(|p| p.to_path_buf());
                }
                None => break,
            }
        }
    }
    if let Ok(cwd) = std::env::current_dir() {
        bases.push(cwd);
    }
    for base in &bases {
        for relative in [
            exe_name.to_string(),
            format!("build/{exe_name}"),
            format!("build/Release/{exe_name}"),
            format!("build/Debug/{exe_name}"),
        ] {
            if let Some(found) = check(base.join(relative)) {
                return Ok(found);
            }
        }
    }
    if let Some(paths) = std::env::var_os("PATH") {
        for dir in std::env::split_paths(&paths) {
            if let Some(found) = check(dir.join(exe_name)) {
                return Ok(found);
            }
        }
    }
    Err(format!(
        "Native viewport executable not found. Build it first (cmake -S . -B build \
         -DROE_ENABLE_VULKAN=ON, then cmake --build build --target roe_native_viewport) \
         or set ROE_NATIVE_VIEWPORT to its path. Tried: {}",
        tried
            .iter()
            .take(8)
            .map(|p| p.display().to_string())
            .collect::<Vec<_>>()
            .join(", ")
    ))
}

/// Launch the native viewport window showing the editor's current scene.
/// The current document (including unsaved edits) is written to a temp
/// scene file and handed to roe_native_viewport with the project root, so
/// imported models resolve under Assets/. This launches the real native
/// rendering path in its own window; the editor pane itself primarily
/// uses the native embedded viewport, with Three.js as labeled fallback.
#[tauri::command]
fn launch_native_viewport(project_path: String, scene_json: String) -> Result<String, String> {
    let parsed: serde_json::Value = serde_json::from_str(&scene_json)
        .map_err(|error| format!("Invalid scene JSON: {error}"))?;
    if parsed.get("format").and_then(|v| v.as_str()) != Some("roe-scene-preview") {
        return Err("Unsupported scene document".into());
    }
    let _ = scene_file(&project_path)?; // validate the project folder
    let executable = find_native_viewport()?;
    let scene_file_path = std::env::temp_dir().join(format!(
        "roe-native-viewport-{}.scene.json",
        std::process::id()
    ));
    write_file_atomically(&scene_file_path, scene_json.as_bytes())
        .map_err(|error| format!("Could not write temporary scene file: {error}"))?;
    std::process::Command::new(&executable)
        .arg("--scene")
        .arg(&scene_file_path)
        .arg("--project")
        .arg(&project_path)
        .spawn()
        .map_err(|error| {
            format!(
                "Could not launch native viewport {}: {error}",
                executable.display()
            )
        })?;
    Ok(executable.display().to_string())
}

// Native play session (v0.6 slice 2). The editor sends its current scene
// document; the C++ PlaySession copies it, simulates, and returns
// parent-local positions per object id. Stopping destroys the session;
// the editor document was never mutated.
#[derive(Default)]
struct PlayState {
    inner: Mutex<Option<usize>>,
}

#[derive(Serialize)]
struct PlayPosition {
    id: u64,
    position: [f32; 3],
}

fn play_handle(state: &PlayState) -> Result<*mut std::ffi::c_void, String> {
    let guard = state
        .inner
        .lock()
        .map_err(|_| "Play session is unavailable".to_string())?;
    match *guard {
        Some(address) => Ok(address as *mut std::ffi::c_void),
        None => Err("Play session is not running".into()),
    }
}

#[tauri::command]
fn physics_play_start(
    state: tauri::State<PlayState>,
    scene_json: String,
    target_id: u64,
    project_path: String,
) -> Result<(), String> {
    let mut guard = state
        .inner
        .lock()
        .map_err(|_| "Play session is unavailable".to_string())?;
    if guard.is_none() {
        let handle = unsafe { RoePlay_Create() };
        if handle.is_null() {
            return Err("Native play session creation failed".into());
        }
        *guard = Some(handle as usize);
    }
    let handle = guard.unwrap() as *mut std::ffi::c_void;
    let c_json =
        CString::new(scene_json).map_err(|_| "Scene JSON contains a NUL byte".to_string())?;
    let c_project =
        CString::new(project_path).map_err(|_| "Project path contains a NUL byte".to_string())?;
    let mut error = vec![0u8; 4096];
    let ok = unsafe {
        RoePlay_StartProject(
            handle,
            c_json.as_ptr(),
            target_id,
            c_project.as_ptr(),
            error.as_mut_ptr() as *mut c_char,
            error.len() as u32,
        )
    };
    if ok == 0 {
        let message = String::from_utf8_lossy(&error)
            .trim_end_matches('\0')
            .to_string();
        return Err(if message.is_empty() {
            "Native play start failed".into()
        } else {
            message
        });
    }
    Ok(())
}

#[tauri::command]
fn physics_play_step(
    state: tauri::State<PlayState>,
    dt: f32,
    input_mask: u32,
) -> Result<Vec<PlayPosition>, String> {
    let handle = play_handle(&state)?;
    if unsafe { RoePlay_Step(handle, dt, input_mask) } == 0 {
        return Err("Native play step rejected".into());
    }
    let total =
        unsafe { RoePlay_GetPositions(handle, std::ptr::null_mut(), std::ptr::null_mut(), 0) };
    let mut ids = vec![0u64; total as usize];
    let mut xyz = vec![0f32; total as usize * 3];
    let count = unsafe { RoePlay_GetPositions(handle, ids.as_mut_ptr(), xyz.as_mut_ptr(), total) };
    Ok((0..count as usize)
        .map(|i| PlayPosition {
            id: ids[i],
            position: [xyz[i * 3], xyz[i * 3 + 1], xyz[i * 3 + 2]],
        })
        .collect())
}

#[derive(Serialize)]
struct PlayScriptText {
    name: String,
    text: String,
}

#[derive(Serialize)]
struct PlayScriptState {
    logs: Vec<String>,
    texts: Vec<PlayScriptText>,
}

/// Script console lines and script-written object texts since last call.
#[tauri::command]
fn physics_play_script_state(
    state: tauri::State<PlayState>,
    text_names: Vec<String>,
) -> Result<PlayScriptState, String> {
    let handle = play_handle(&state)?;
    let mut buffer = vec![0u8; 16384];
    unsafe {
        RoePlay_DrainScriptLogs(
            handle,
            buffer.as_mut_ptr() as *mut c_char,
            buffer.len() as u32,
        )
    };
    let joined = String::from_utf8_lossy(&buffer)
        .trim_end_matches('\0')
        .to_string();
    let logs = if joined.is_empty() {
        Vec::new()
    } else {
        joined.lines().map(|line| line.to_string()).collect()
    };
    let mut texts = Vec::new();
    for name in text_names {
        let Ok(c_name) = CString::new(name.clone()) else {
            continue;
        };
        let mut text_buffer = vec![0u8; 1024];
        unsafe {
            RoePlay_GetScriptText(
                handle,
                c_name.as_ptr(),
                text_buffer.as_mut_ptr() as *mut c_char,
                text_buffer.len() as u32,
            )
        };
        texts.push(PlayScriptText {
            name,
            text: String::from_utf8_lossy(&text_buffer)
                .trim_end_matches('\0')
                .to_string(),
        });
    }
    Ok(PlayScriptState { logs, texts })
}

#[tauri::command]
fn physics_play_stop(state: tauri::State<PlayState>) -> Result<(), String> {
    let mut guard = state
        .inner
        .lock()
        .map_err(|_| "Play session is unavailable".to_string())?;
    if let Some(address) = guard.take() {
        unsafe {
            RoePlay_Stop(address as *mut std::ffi::c_void);
            RoePlay_Destroy(address as *mut std::ffi::c_void);
        }
    }
    Ok(())
}

// Editor-embedded native viewport (v0.8): a native child view inside
// this window, over the web viewport rectangle, presented by the
// engine directly. macOS presents Metal (NSView/CAMetalLayer);
// Windows/Linux present Vulkan into a native child window. Where
// embedding is unavailable (Wayland, or an editor build without the
// Vulkan SDK) the bridge returns its named reason and the frontend
// keeps the labeled Three.js preview. This is embedding, not the
// separate Native Viewport window and not a copied frame.
unsafe extern "C" {
    fn RoeEmbeddedViewport_Create() -> *mut std::ffi::c_void;
    fn RoeEmbeddedViewport_Attach(
        viewport: *mut std::ffi::c_void,
        host_kind: u32,
        host_a: *mut std::ffi::c_void,
        host_b: *mut std::ffi::c_void,
        x: f64,
        y: f64,
        width: f64,
        height: f64,
        scale_factor: f64,
        error_out: *mut c_char,
        error_capacity: u32,
    ) -> i32;
    fn RoeEmbeddedViewport_SetRect(
        viewport: *mut std::ffi::c_void,
        x: f64,
        y: f64,
        width: f64,
        height: f64,
        scale_factor: f64,
        error_out: *mut c_char,
        error_capacity: u32,
    ) -> i32;
    fn RoeEmbeddedViewport_BackendName(
        viewport: *mut std::ffi::c_void,
        out: *mut c_char,
        capacity: u32,
    );
    fn RoeEmbeddedViewport_RenderSceneJson(
        viewport: *mut std::ffi::c_void,
        scene_json: *const c_char,
        project_root: *const c_char,
        camera_x: f32,
        camera_y: f32,
        camera_z: f32,
        target_x: f32,
        target_y: f32,
        target_z: f32,
        selected_id: i64,
        tool: u32,
        error_out: *mut c_char,
        error_capacity: u32,
    ) -> i32;
}

#[derive(Default)]
struct EmbeddedViewportState {
    inner: Mutex<EmbeddedViewportSession>,
}

#[derive(Default)]
struct EmbeddedViewportSession {
    handle: Option<usize>,
    attached: bool,
}

#[derive(Deserialize)]
struct EmbeddedViewportRect {
    x: f64,
    y: f64,
    width: f64,
    height: f64,
}

#[derive(Serialize)]
struct EmbeddedViewportStatus {
    presented: bool,
    draw_count: i32,
    backend: String,
    message: String,
}

fn embedded_message(buffer: &[u8]) -> String {
    let end = buffer
        .iter()
        .position(|byte| *byte == 0)
        .unwrap_or(buffer.len());
    String::from_utf8_lossy(&buffer[..end]).to_string()
}

// Host handle for the bridge, by kind (roe::EmbeddedHostKind):
// 0 AppKit NSWindow*, 1 Win32 HWND, 2 Xlib Display*+Window,
// 3 Wayland wl_display*+wl_surface* (bridge reports it unsupported).
fn embedded_host(
    window: &tauri::WebviewWindow,
) -> Result<(u32, *mut std::ffi::c_void, *mut std::ffi::c_void), String> {
    #[cfg(target_os = "macos")]
    {
        let host = window
            .ns_window()
            .map_err(|error| format!("No native window handle: {error}"))?;
        Ok((0, host, std::ptr::null_mut()))
    }
    #[cfg(not(target_os = "macos"))]
    {
        use raw_window_handle::{
            HasDisplayHandle, HasWindowHandle, RawDisplayHandle, RawWindowHandle,
        };
        let handle = window
            .window_handle()
            .map_err(|error| format!("No native window handle: {error}"))?;
        match handle.as_raw() {
            RawWindowHandle::Win32(win32) => Ok((
                1,
                win32.hwnd.get() as *mut std::ffi::c_void,
                std::ptr::null_mut(),
            )),
            RawWindowHandle::Xlib(xlib) => {
                // raw-window-handle 0.6: the Display* lives on the
                // display handle, not the window handle.
                let display = window
                    .display_handle()
                    .ok()
                    .and_then(|handle| match handle.as_raw() {
                        RawDisplayHandle::Xlib(display) => {
                            display.display.map(|display| display.as_ptr())
                        }
                        _ => None,
                    })
                    .unwrap_or(std::ptr::null_mut());
                Ok((2, display, xlib.window as *mut std::ffi::c_void))
            }
            RawWindowHandle::Xcb(xcb) => Err(format!(
                "Embedded native viewport needs an Xlib window handle, got XCB ({})",
                xcb.window.get()
            )),
            RawWindowHandle::Wayland(wayland) => {
                let display = window
                    .display_handle()
                    .ok()
                    .and_then(|handle| match handle.as_raw() {
                        RawDisplayHandle::Wayland(display) => Some(display.display.as_ptr()),
                        _ => None,
                    })
                    .unwrap_or(std::ptr::null_mut());
                Ok((3, display, wayland.surface.as_ptr()))
            }
            other => Err(format!(
                "Embedded native viewport does not support this window handle: {other:?}"
            )),
        }
    }
}

// Synchronous command: Tauri runs it on the main thread, which the
// native child view requires. scene_json is null on camera-only
// frames; the bridge reuses its cached scene then. selected_id/tool
// drive the native selection outline and gizmo handles.
#[tauri::command]
fn embedded_viewport_render(
    window: tauri::WebviewWindow,
    state: tauri::State<EmbeddedViewportState>,
    rect: EmbeddedViewportRect,
    scene_json: Option<String>,
    project_path: String,
    camera_position: [f32; 3],
    camera_target: [f32; 3],
    selected_id: Option<i64>,
    tool: String,
) -> Result<EmbeddedViewportStatus, String> {
    let mut session = state
        .inner
        .lock()
        .map_err(|_| "Embedded viewport is unavailable".to_string())?;
    let handle = match session.handle {
        Some(address) => address as *mut std::ffi::c_void,
        None => {
            let created = unsafe { RoeEmbeddedViewport_Create() };
            if created.is_null() {
                return Err("Embedded viewport could not be created".into());
            }
            session.handle = Some(created as usize);
            created
        }
    };
    let scale_factor = window.scale_factor().unwrap_or(1.0);
    let mut message = [0u8; 1024];
    if !session.attached {
        let (host_kind, host_a, host_b) = embedded_host(&window)?;
        let attached = unsafe {
            RoeEmbeddedViewport_Attach(
                handle,
                host_kind,
                host_a,
                host_b,
                rect.x,
                rect.y,
                rect.width,
                rect.height,
                scale_factor,
                message.as_mut_ptr() as *mut c_char,
                message.len() as u32,
            )
        };
        if attached == 0 {
            return Err(embedded_message(&message));
        }
        session.attached = true;
    } else {
        let moved = unsafe {
            RoeEmbeddedViewport_SetRect(
                handle,
                rect.x,
                rect.y,
                rect.width,
                rect.height,
                scale_factor,
                message.as_mut_ptr() as *mut c_char,
                message.len() as u32,
            )
        };
        if moved == 0 {
            session.attached = false;
            return Err(embedded_message(&message));
        }
    }
    let scene_c = match &scene_json {
        Some(json) => Some(
            CString::new(json.as_str())
                .map_err(|_| "Scene document contains a NUL byte".to_string())?,
        ),
        None => None,
    };
    let project_c = CString::new(project_path.as_str())
        .map_err(|_| "Project path contains a NUL byte".to_string())?;
    let tool_code = match tool.as_str() {
        "translate" => 1,
        "rotate" => 2,
        "scale" => 3,
        _ => 0,
    };
    let draws = unsafe {
        RoeEmbeddedViewport_RenderSceneJson(
            handle,
            scene_c
                .as_ref()
                .map(|json| json.as_ptr())
                .unwrap_or(std::ptr::null()),
            project_c.as_ptr(),
            camera_position[0],
            camera_position[1],
            camera_position[2],
            camera_target[0],
            camera_target[1],
            camera_target[2],
            selected_id.unwrap_or(-1),
            tool_code,
            message.as_mut_ptr() as *mut c_char,
            message.len() as u32,
        )
    };
    if draws < 0 {
        return Err(embedded_message(&message));
    }
    let mut backend = [0u8; 64];
    unsafe {
        RoeEmbeddedViewport_BackendName(
            handle,
            backend.as_mut_ptr() as *mut c_char,
            backend.len() as u32,
        );
    }
    Ok(EmbeddedViewportStatus {
        presented: true,
        draw_count: draws,
        backend: embedded_message(&backend),
        message: embedded_message(&message),
    })
}

fn main() {
    tauri::Builder::default()
        .manage(NativeSceneState::default())
        .manage(PlayState::default())
        .manage(EmbeddedViewportState::default())
        .plugin(tauri_plugin_dialog::init())
        .invoke_handler(tauri::generate_handler![
            create_project,
            register_project,
            open_project,
            save_scene,
            load_scene,
            save_asset_file,
            read_asset_file,
            list_project_assets,
            native_set_material,
            native_set_sprite,
            native_set_text,
            choose_directory,
            choose_project,
            native_scene_open,
            native_scene_close,
            native_list_entities,
            native_create_entity,
            native_import_model,
            native_destroy_entity,
            native_set_parent,
            native_get_parent,
            native_get_children,
            native_set_transform,
            native_get_transform,
            launch_native_viewport,
            physics_play_start,
            physics_play_step,
            physics_play_script_state,
            physics_play_stop,
            embedded_viewport_render
        ])
        .run(tauri::generate_context!())
        .expect("error while running Real Omni Engine");
}
