#include "roe_scene_c_api.h"
#include "roe_animation.h"
#include "roe_material.h"
#include "roe_scene.h"
#include "roe_sprite.h"
#include <cstring>
#include "roe_scene_bridge_internal.h"
namespace {
using roe::bridge::BridgeScene;
using roe::bridge::entity;
using roe::bridge::finite;
using roe::bridge::get;
using roe::bridge::id_for;
}
extern "C" {
RoeSceneHandle RoeScene_Create(const char* name){try{return new BridgeScene(name);}catch(...){return nullptr;}}
void RoeScene_Destroy(RoeSceneHandle h){delete get(h);}
uint32_t RoeScene_GetEntityCount(RoeSceneHandle h){return h?static_cast<uint32_t>(get(h)->scene.EntityCount()):0;}
int RoeScene_DestroyEntity(RoeSceneHandle h,RoeSceneEntity id){auto* s=get(h);auto e=entity(s,id);if(!e)return 0;return s->scene.DestroyEntity(e)?1:0;}
RoeSceneEntity RoeScene_CreateEntity(RoeSceneHandle h,const char* name){if(!h)return 0;try{auto* s=get(h);s->entities.push_back(s->scene.CreateEntity(name));return s->entities.size();}catch(...){return 0;}}
int RoeScene_SetTransform(RoeSceneHandle h,RoeSceneEntity id,float px,float py,float pz,float rx,float ry,float rz,float sx,float sy,float sz){
 auto e=entity(get(h),id);if(!e||!finite(px)||!finite(py)||!finite(pz)||!finite(rx)||!finite(ry)||!finite(rz)||!finite(sx)||!finite(sy)||!finite(sz))return 0;
 auto* t=e.LocalTransform();t->position={px,py,pz};t->rotation={rx,ry,rz};t->scale={sx,sy,sz};return 1;
}
int RoeScene_GetTransform(RoeSceneHandle h,RoeSceneEntity id,float* px,float* py,float* pz,float* rx,float* ry,float* rz,float* sx,float* sy,float* sz){
 auto e=entity(get(h),id);if(!e)return 0;auto* t=e.LocalTransform();
 if(px)*px=t->position.x;if(py)*py=t->position.y;if(pz)*pz=t->position.z;
 if(rx)*rx=t->rotation.x;if(ry)*ry=t->rotation.y;if(rz)*rz=t->rotation.z;
 if(sx)*sx=t->scale.x;if(sy)*sy=t->scale.y;if(sz)*sz=t->scale.z;return 1;
}
int RoeScene_SetParent(RoeSceneHandle h,RoeSceneEntity id,RoeSceneEntity parent){
 auto* s=get(h);auto e=entity(s,id);if(!e)return 0;
 if(parent==0)return e.ClearParent()?1:0;
 if(id==parent)return 0;
 auto p=entity(s,parent);if(!p)return 0;
 return e.SetParent(p)?1:0;
}
RoeSceneEntity RoeScene_GetParent(RoeSceneHandle h,RoeSceneEntity id){
 auto* s=get(h);auto e=entity(s,id);if(!e)return 0;
 auto p=e.Parent();if(!p)return 0;return id_for(s,p);
}
uint32_t RoeScene_GetChildCount(RoeSceneHandle h,RoeSceneEntity id){
 auto e=entity(get(h),id);if(!e)return 0;return static_cast<uint32_t>(e.Children().size());
}
uint32_t RoeScene_GetChildren(RoeSceneHandle h,RoeSceneEntity id,RoeSceneEntity* out,uint32_t capacity){
 auto* s=get(h);auto e=entity(s,id);if(!e)return 0;
 auto children=e.Children();uint32_t total=static_cast<uint32_t>(children.size());
 if(!out||capacity==0)return total;
 uint32_t n=total<capacity?total:capacity;
 for(uint32_t i=0;i<n;++i)out[i]=id_for(s,children[i]);
 return n;
}

int RoeScene_SetMaterial(RoeSceneHandle h,RoeSceneEntity id,float r,float g,float b,float a,const char* texture){
 auto e=entity(get(h),id);if(!e)return 0;
 roe::Material material;material.base_color={r,g,b,a};
 if(!roe::IsValidMaterialColor(material.base_color))return 0;
 if(texture&&texture[0]!='\0'){
  std::string error;
  if(!roe::IsPortableTextureReference(texture,error))return 0;
  material.base_color_texture=texture;
 }
 try{
  if(auto* existing=e.GetComponent<roe::Material>())*existing=material;
  else e.AddComponent<roe::Material>(material);
 }catch(...){return 0;}
 return 1;
}
int RoeScene_ClearMaterial(RoeSceneHandle h,RoeSceneEntity id){
 auto e=entity(get(h),id);if(!e)return 0;
 e.RemoveComponent<roe::Material>();return 1;
}
int RoeScene_GetMaterial(RoeSceneHandle h,RoeSceneEntity id,float* r,float* g,float* b,float* a,char* texture_out,uint32_t texture_capacity){
 auto e=entity(get(h),id);if(!e)return 0;
 const auto* material=e.GetComponent<roe::Material>();if(!material)return 0;
 if(r)*r=material->base_color[0];if(g)*g=material->base_color[1];
 if(b)*b=material->base_color[2];if(a)*a=material->base_color[3];
 if(texture_out&&texture_capacity>0){
  const std::string& texture=material->base_color_texture;
  std::size_t n=texture.size()<texture_capacity-1?texture.size():texture_capacity-1;
  std::memcpy(texture_out,texture.data(),n);texture_out[n]='\0';
 }
 return 1;
}
int RoeScene_SetMaterialRoughness(RoeSceneHandle h,RoeSceneEntity id,float roughness){
 auto e=entity(get(h),id);if(!e)return 0;
 auto* material=e.GetComponent<roe::Material>();if(!material)return 0;
 if(!roe::IsValidMaterialRoughness(roughness))return 0;
 material->roughness=roughness;
 return 1;
}
int RoeScene_GetMaterialRoughness(RoeSceneHandle h,RoeSceneEntity id,float* roughness_out){
 auto e=entity(get(h),id);if(!e)return 0;
 const auto* material=e.GetComponent<roe::Material>();if(!material)return 0;
 if(roughness_out)*roughness_out=material->roughness;
 return 1;
}
int RoeScene_SetSprite(RoeSceneHandle h,RoeSceneEntity id,const char* texture,float width,float height,int32_t sort_order){
 auto e=entity(get(h),id);if(!e)return 0;
 roe::Sprite2D sprite;sprite.width=width;sprite.height=height;sprite.sort_order=sort_order;
 if(texture)sprite.texture=texture;
 std::string error;
 if(!roe::IsValidSprite2D(sprite,error))return 0;
 try{
  if(auto* existing=e.GetComponent<roe::Sprite2D>())*existing=sprite;
  else e.AddComponent<roe::Sprite2D>(sprite);
 }catch(...){return 0;}
 return 1;
}
int RoeScene_ClearSprite(RoeSceneHandle h,RoeSceneEntity id){
 auto e=entity(get(h),id);if(!e)return 0;
 e.RemoveComponent<roe::Sprite2D>();return 1;
}
int RoeScene_GetSprite(RoeSceneHandle h,RoeSceneEntity id,char* texture_out,uint32_t texture_capacity,float* width,float* height,int32_t* sort_order){
 auto e=entity(get(h),id);if(!e)return 0;
 const auto* sprite=e.GetComponent<roe::Sprite2D>();if(!sprite)return 0;
 if(width)*width=sprite->width;if(height)*height=sprite->height;
 if(sort_order)*sort_order=sprite->sort_order;
 if(texture_out&&texture_capacity>0){
  const std::string& texture=sprite->texture;
  std::size_t n=texture.size()<texture_capacity-1?texture.size():texture_capacity-1;
  std::memcpy(texture_out,texture.data(),n);texture_out[n]='\0';
 }
 return 1;
}
int RoeScene_SetSpriteAnimation(RoeSceneHandle h,RoeSceneEntity id,const char* const* frames,uint32_t frame_count,float fps,int loop,int playing){
 auto e=entity(get(h),id);
 if(!e||!frames||frame_count==0||frame_count>roe::kMaxSpriteAnimationFrames)return 0;
 // A flipbook draws through the sprite component, so it must exist first.
 if(!e.GetComponent<roe::Sprite2D>())return 0;
 try{
  roe::SpriteAnimation animation;
  animation.fps=fps;animation.loop=loop!=0;animation.playing=playing!=0;
  animation.frames.reserve(frame_count);
  for(uint32_t i=0;i<frame_count;++i){
   if(!frames[i])return 0;
   animation.frames.emplace_back(frames[i]);
  }
  std::string error;
  if(!roe::IsValidSpriteAnimation(animation,error))return 0;
  if(auto* existing=e.GetComponent<roe::SpriteAnimation>())*existing=animation;
  else e.AddComponent<roe::SpriteAnimation>(animation);
 }catch(...){return 0;}
 return 1;
}
int RoeScene_ClearSpriteAnimation(RoeSceneHandle h,RoeSceneEntity id){
 auto e=entity(get(h),id);if(!e)return 0;
 e.RemoveComponent<roe::SpriteAnimation>();return 1;
}
int RoeScene_GetSpriteAnimation(RoeSceneHandle h,RoeSceneEntity id,uint32_t* frame_count,float* fps,int* loop,int* playing,uint32_t* current_frame){
 auto e=entity(get(h),id);if(!e)return 0;
 const auto* animation=e.GetComponent<roe::SpriteAnimation>();if(!animation)return 0;
 if(frame_count)*frame_count=static_cast<uint32_t>(animation->frames.size());
 if(fps)*fps=animation->fps;
 if(loop)*loop=animation->loop?1:0;
 if(playing)*playing=animation->playing?1:0;
 if(current_frame)*current_frame=static_cast<uint32_t>(animation->current_frame);
 return 1;
}
int RoeScene_GetSpriteAnimationFrame(RoeSceneHandle h,RoeSceneEntity id,uint32_t index,char* frame_out,uint32_t capacity){
 auto e=entity(get(h),id);if(!e)return 0;
 const auto* animation=e.GetComponent<roe::SpriteAnimation>();
 if(!animation||index>=animation->frames.size())return 0;
 if(frame_out&&capacity>0){
  const std::string& frame=animation->frames[index];
  std::size_t n=frame.size()<capacity-1?frame.size():capacity-1;
  std::memcpy(frame_out,frame.data(),n);frame_out[n]='\0';
 }
 return 1;
}
int RoeScene_PlaySpriteAnimation(RoeSceneHandle h,RoeSceneEntity id){
 auto e=entity(get(h),id);if(!e)return 0;
 auto* animation=e.GetComponent<roe::SpriteAnimation>();if(!animation)return 0;
 roe::PlaySpriteAnimation(*animation);return 1;
}
int RoeScene_PauseSpriteAnimation(RoeSceneHandle h,RoeSceneEntity id){
 auto e=entity(get(h),id);if(!e)return 0;
 auto* animation=e.GetComponent<roe::SpriteAnimation>();if(!animation)return 0;
 roe::PauseSpriteAnimation(*animation);return 1;
}
int RoeScene_AdvanceSpriteAnimations(RoeSceneHandle h,float delta_seconds){
 auto* s=get(h);if(!s)return 0;
 std::string error;
 return roe::AdvanceSceneSpriteAnimations(s->scene,delta_seconds,&error)?1:0;
}

int RoeScene_SetText(RoeSceneHandle h,RoeSceneEntity id,const char* text,float size,int32_t sort_order,float r,float g,float b,float a){
 auto e=entity(get(h),id);if(!e)return 0;
 roe::Text2D value;value.size=size;value.sort_order=sort_order;value.color={r,g,b,a};
 if(text)value.text=text;
 std::string error;
 if(!roe::IsValidText2D(value,error))return 0;
 try{
  if(auto* existing=e.GetComponent<roe::Text2D>())*existing=value;
  else e.AddComponent<roe::Text2D>(value);
 }catch(...){return 0;}
 return 1;
}
int RoeScene_ClearText(RoeSceneHandle h,RoeSceneEntity id){
 auto e=entity(get(h),id);if(!e)return 0;
 e.RemoveComponent<roe::Text2D>();return 1;
}
int RoeScene_GetText(RoeSceneHandle h,RoeSceneEntity id,char* text_out,uint32_t text_capacity,float* size,int32_t* sort_order,float* r,float* g,float* b,float* a){
 auto e=entity(get(h),id);if(!e)return 0;
 const auto* value=e.GetComponent<roe::Text2D>();if(!value)return 0;
 if(size)*size=value->size;
 if(sort_order)*sort_order=value->sort_order;
 if(r)*r=value->color[0];if(g)*g=value->color[1];
 if(b)*b=value->color[2];if(a)*a=value->color[3];
 if(text_out&&text_capacity>0){
  std::size_t n=value->text.size()<text_capacity-1?value->text.size():text_capacity-1;
  std::memcpy(text_out,value->text.data(),n);text_out[n]='\0';
 }
 return 1;
}
}
