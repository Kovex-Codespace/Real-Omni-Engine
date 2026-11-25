#include "roe_scene_c_api.h"
#include "roe_scene.h"
#include <cmath>
#include <vector>
namespace {
struct BridgeScene { roe::Scene scene; std::vector<roe::Entity> entities; explicit BridgeScene(const char* n):scene(n){} };
BridgeScene* get(RoeSceneHandle h){return static_cast<BridgeScene*>(h);}
roe::Entity entity(BridgeScene* s,RoeSceneEntity id){if(!s||id==0||id>s->entities.size())return {};auto e=s->entities[static_cast<size_t>(id-1)];return e.IsValid()?e:roe::Entity{};}
bool finite(float v){return std::isfinite(v);}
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
}
