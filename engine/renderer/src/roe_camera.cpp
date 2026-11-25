#include "roe_camera.h"
#include <cmath>
namespace roe { namespace {
Vec3 sub(Vec3 a,Vec3 b) noexcept{return {a.x-b.x,a.y-b.y,a.z-b.z};}
float dot(Vec3 a,Vec3 b) noexcept{return a.x*b.x+a.y*b.y+a.z*b.z;}
Vec3 cross(Vec3 a,Vec3 b) noexcept{return {a.y*b.z-a.z*b.y,a.z*b.x-a.x*b.z,a.x*b.y-a.y*b.x};}
bool normalize(Vec3& v) noexcept{float l=std::sqrt(dot(v,v));if(!std::isfinite(l)||l<1e-6f)return false;v={v.x/l,v.y/l,v.z/l};return true;}
bool finite(Vec3 v) noexcept{return std::isfinite(v.x)&&std::isfinite(v.y)&&std::isfinite(v.z);}
constexpr float pi=3.14159265358979323846f;
}
bool Camera::IsValid() const noexcept{
 if(!finite(position)||!finite(target)||!finite(up)||!std::isfinite(near_plane)||!std::isfinite(far_plane)||near_plane<=0||far_plane<=near_plane)return false;
 return projection==CameraProjection::Perspective?(std::isfinite(vertical_fov_degrees)&&vertical_fov_degrees>1&&vertical_fov_degrees<179):(std::isfinite(orthographic_height)&&orthographic_height>0);
}
bool Camera::ViewMatrix(Mat4& o) const noexcept{
 if(!IsValid())return false;Vec3 f=sub(target,position);if(!normalize(f))return false;Vec3 r=cross(f,up);if(!normalize(r))return false;Vec3 u=cross(r,f);
 o=Mat4::Identity();o.values[0]=r.x;o.values[4]=r.y;o.values[8]=r.z;o.values[1]=u.x;o.values[5]=u.y;o.values[9]=u.z;o.values[2]=-f.x;o.values[6]=-f.y;o.values[10]=-f.z;
 o.values[12]=-dot(r,position);o.values[13]=-dot(u,position);o.values[14]=dot(f,position);return true;
}
bool Camera::ProjectionMatrix(float aspect,Mat4& o) const noexcept{
 if(!IsValid()||!std::isfinite(aspect)||aspect<=0)return false;o={};
 if(projection==CameraProjection::Perspective){float t=std::tan(vertical_fov_degrees*pi/360.0f);if(!std::isfinite(t)||t<=0)return false;
  o.values[0]=1/(aspect*t);o.values[5]=-1/t;o.values[10]=far_plane/(near_plane-far_plane);o.values[11]=-1;o.values[14]=far_plane*near_plane/(near_plane-far_plane);
 }else{float hh=orthographic_height*0.5f,hw=hh*aspect;o.values[0]=1/hw;o.values[5]=-1/hh;o.values[10]=1/(near_plane-far_plane);o.values[14]=near_plane/(near_plane-far_plane);o.values[15]=1;}
 return true;
}
} // namespace roe
