#pragma once
#include "roe_scene.h"
namespace roe {
enum class CameraProjection { Perspective, Orthographic };
struct Camera {
 Vec3 position{0,0,5},target{0,0,0},up{0,1,0};
 CameraProjection projection=CameraProjection::Perspective;
 float vertical_fov_degrees=60.0f,orthographic_height=10.0f,near_plane=0.1f,far_plane=1000.0f;
 bool IsValid() const noexcept;
 bool ViewMatrix(Mat4& output) const noexcept;
 bool ProjectionMatrix(float aspect_ratio,Mat4& output) const noexcept;
};
} // namespace roe
