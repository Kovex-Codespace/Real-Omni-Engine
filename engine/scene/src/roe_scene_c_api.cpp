#include "roe_scene_c_api.h"
#include "roe_scene.h"
#include <cmath>
#include <vector>
namespace {
struct BridgeScene { roe::Scene scene; std::vector<roe::Entity> entities; explicit BridgeScene(const char* n):scene(n){} };
BridgeScene* get(RoeSceneHandle h){return static_cast<BridgeScene*>(h);}
roe::Entity entity(BridgeScene* s,RoeSceneEntity id){if(!s||id==0||id>s->entities.size())return {};auto e=s->entities[static_cast<size_t>(id-1)];return e.IsValid()?e:roe::Entity{};}
RoeSceneEntity id_for(BridgeScene* s,roe::Entity e){if(!s||!e)return 0;for(size_t i=0;i<s->entities.size();++i){auto c=s->entities[i];if(c.IsValid()&&c.Id()==e.Id())return static_cast<RoeSceneEntity>(i+1);}return 0;}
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
}
