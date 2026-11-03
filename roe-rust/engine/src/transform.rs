use glam::{EulerRot, Mat4, Quat, Vec3};
use serde::{Deserialize, Serialize};

#[derive(Debug, Clone, Copy, PartialEq, Serialize, Deserialize)]
pub struct Transform {
    pub translation: Vec3,
    pub rotation: Quat,
    pub scale: Vec3,
}

impl Default for Transform {
    fn default() -> Self {
        Self {
            translation: Vec3::ZERO,
            rotation: Quat::IDENTITY,
            scale: Vec3::ONE,
        }
    }
}

impl Transform {
    pub fn from_xyz(x: f32, y: f32, z: f32) -> Self {
        Self {
            translation: Vec3::new(x, y, z),
            ..Default::default()
        }
    }

    pub fn rotation_euler_degrees(&self) -> Vec3 {
        let (rx, ry, rz) = self.rotation.to_euler(EulerRot::XYZ);
        Vec3::new(rx.to_degrees(), ry.to_degrees(), rz.to_degrees())
    }

    pub fn set_rotation_euler_degrees(&mut self, euler_deg: Vec3) {
        self.rotation = Quat::from_euler(
            EulerRot::XYZ,
            euler_deg.x.to_radians(),
            euler_deg.y.to_radians(),
            euler_deg.z.to_radians(),
        );
    }

    pub fn local_matrix(&self) -> Mat4 {
        Mat4::from_scale_rotation_translation(self.scale, self.rotation, self.translation)
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn test_transform_matrix() {
        let t = Transform::from_xyz(5.0, 2.0, -3.0);
        let point = Vec3::ZERO;
        assert_eq!(t.local_matrix().transform_point3(point), Vec3::new(5.0, 2.0, -3.0));
    }
}
