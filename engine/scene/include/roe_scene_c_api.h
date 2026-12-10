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
#ifdef __cplusplus
}
#endif
