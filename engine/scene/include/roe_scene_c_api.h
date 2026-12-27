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
#ifdef __cplusplus
}
#endif
