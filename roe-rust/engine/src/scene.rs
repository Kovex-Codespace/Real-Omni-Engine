use crate::game_object::GameObject;
use crate::transform::Transform;
use serde::{Deserialize, Serialize};
use std::path::Path;
use thiserror::Error;

#[derive(Debug, Error)]
pub enum SceneError {
    #[error("I/O error: {0}")]
    Io(#[from] std::io::Error),
    #[error("Format error: {0}")]
    Format(#[from] serde_json::Error),
}

#[derive(Debug, Clone, PartialEq, Serialize, Deserialize)]
pub struct Scene {
    pub format_version: String,
    pub engine: String,
    pub name: String,
    pub next_object_id: u64,
    pub root_objects: Vec<GameObject>,
}

impl Scene {
    pub fn new(name: impl Into<String>) -> Self {
        Self {
            format_version: "0.1.0".to_string(),
            engine: "Real Omni Engine".to_string(),
            name: name.into(),
            next_object_id: 1,
            root_objects: Vec::new(),
        }
    }

    pub fn create_default_scene() -> Self {
        let mut scene = Self::new("SampleScene");
        let cam_id = scene.next_id();
        let cam = GameObject::new(cam_id, "Main Camera").with_transform(Transform::from_xyz(0.0, 1.5, -5.0));
        let light_id = scene.next_id();
        let light = GameObject::new(light_id, "Directional Light").with_transform(Transform::from_xyz(0.0, 10.0, 0.0));
        let player_id = scene.next_id();
        let player = GameObject::new(player_id, "Player").with_transform(Transform::from_xyz(0.0, 0.0, 0.0));

        scene.root_objects.extend([cam, light, player]);
        scene
    }

    pub fn next_id(&mut self) -> u64 {
        let id = self.next_object_id;
        self.next_object_id += 1;
        id
    }

    pub fn find_object_mut(&mut self, id: u64) -> Option<&mut GameObject> {
        for obj in &mut self.root_objects {
            if let Some(found) = obj.find_child_mut(id) {
                return Some(found);
            }
        }
        None
    }

    pub fn to_roscene_string(&self) -> Result<String, SceneError> {
        Ok(serde_json::to_string_pretty(self)?)
    }

    pub fn from_roscene_str(content: &str) -> Result<Self, SceneError> {
        Ok(serde_json::from_str(content)?)
    }

    pub fn save_to_file(&self, path: impl AsRef<Path>) -> Result<(), SceneError> {
        let text = self.to_roscene_string()?;
        std::fs::write(path, text)?;
        Ok(())
    }

    pub fn load_from_file(path: impl AsRef<Path>) -> Result<Self, SceneError> {
        let text = std::fs::read_to_string(path)?;
        Self::from_roscene_str(&text)
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn test_scene_serialization() {
        let scene = Scene::create_default_scene();
        let json = scene.to_roscene_string().unwrap();
        let recovered = Scene::from_roscene_str(&json).unwrap();
        assert_eq!(scene, recovered);
    }
}
