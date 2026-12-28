#pragma once
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
typedef void* RoeSceneHandle;
typedef uint64_t RoeSceneEntity;
RoeSceneHandle RoeScene_Create(const char* name);
void RoeScene_Destroy(RoeSceneHandle scene);
uint32_t RoeScene_GetEntityCount(RoeSceneHandle scene);
RoeSceneEntity RoeScene_CreateEntity(RoeSceneHandle scene,const char* name);
int RoeScene_DestroyEntity(RoeSceneHandle scene,RoeSceneEntity entity);
int RoeScene_SetTransform(RoeSceneHandle scene,RoeSceneEntity entity,
 float px,float py,float pz,float rx,float ry,float rz,float sx,float sy,float sz);
int RoeScene_GetTransform(RoeSceneHandle scene,RoeSceneEntity entity,
 float* px,float* py,float* pz,float* rx,float* ry,float* rz,float* sx,float* sy,float* sz);
int RoeScene_SetParent(RoeSceneHandle scene,RoeSceneEntity entity,RoeSceneEntity parent);
RoeSceneEntity RoeScene_GetParent(RoeSceneHandle scene,RoeSceneEntity entity);
uint32_t RoeScene_GetChildCount(RoeSceneHandle scene,RoeSceneEntity entity);
uint32_t RoeScene_GetChildren(RoeSceneHandle scene,RoeSceneEntity entity,RoeSceneEntity* out,uint32_t capacity);
/* Material component (v0.5): base color RGBA in [0,1] plus an optional
   portable texture reference inside the project Assets/ folder
   (NULL or "" for none). Set returns 0 on invalid color/reference. */
int RoeScene_SetMaterial(RoeSceneHandle scene,RoeSceneEntity entity,
 float r,float g,float b,float a,const char* base_color_texture);
int RoeScene_ClearMaterial(RoeSceneHandle scene,RoeSceneEntity entity);
/* Returns 1 when the entity has a material (filling non-NULL outputs;
   texture_out receives "" when there is no texture), 0 otherwise. */
int RoeScene_GetMaterial(RoeSceneHandle scene,RoeSceneEntity entity,
 float* r,float* g,float* b,float* a,char* texture_out,uint32_t texture_capacity);
/* 2D sprite component (v0.7): texture reference inside Assets/, size in
   world units, draw order (ascending = back to front). Position and 2D
   rotation come from the entity transform. Set returns 0 on invalid
   values or a reference pointing outside the project Assets/. */
int RoeScene_SetSprite(RoeSceneHandle scene,RoeSceneEntity entity,
 const char* texture,float width,float height,int32_t sort_order);
int RoeScene_ClearSprite(RoeSceneHandle scene,RoeSceneEntity entity);
/* Returns 1 when the entity has a sprite (filling non-NULL outputs), 0
   otherwise. */
int RoeScene_GetSprite(RoeSceneHandle scene,RoeSceneEntity entity,
 char* texture_out,uint32_t texture_capacity,float* width,float* height,int32_t* sort_order);
/* 2D text component (v0.7): printable ASCII label, glyph height size,
   draw order, RGBA color. Set returns 0 on invalid values (including
   non-ASCII text, which is not supported yet). */
int RoeScene_SetText(RoeSceneHandle scene,RoeSceneEntity entity,
 const char* text,float size,int32_t sort_order,
 float r,float g,float b,float a);
int RoeScene_ClearText(RoeSceneHandle scene,RoeSceneEntity entity);
int RoeScene_GetText(RoeSceneHandle scene,RoeSceneEntity entity,
 char* text_out,uint32_t text_capacity,float* size,int32_t* sort_order,
 float* r,float* g,float* b,float* a);
#ifdef __cplusplus
}
#endif
