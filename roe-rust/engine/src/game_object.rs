use crate::transform::Transform;
use serde::{Deserialize, Serialize};

#[derive(Debug, Clone, PartialEq, Serialize, Deserialize)]
pub struct GameObject {
    pub id: u64,
    pub name: String,
    pub active: bool,
    pub transform: Transform,
    pub children: Vec<GameObject>,
}

impl GameObject {
    pub fn new(id: u64, name: impl Into<String>) -> Self {
        Self {
            id,
            name: name.into(),
            active: true,
            transform: Transform::default(),
            children: Vec::new(),
        }
    }

    pub fn with_transform(mut self, transform: Transform) -> Self {
        self.transform = transform;
        self
    }

    pub fn add_child(&mut self, child: GameObject) {
        self.children.push(child);
    }

    pub fn find_child_mut(&mut self, target_id: u64) -> Option<&mut GameObject> {
        if self.id == target_id {
            return Some(self);
        }
        for child in &mut self.children {
            if let Some(found) = child.find_child_mut(target_id) {
                return Some(found);
            }
        }
        None
    }
}
