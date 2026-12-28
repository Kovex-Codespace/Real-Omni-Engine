#include "roe_scene.h"
#include "roe_sprite.h"
#include "roe_scene_c_api.h"
#include "roe_runtime_config.h"
#include <cmath>
#include <cstdlib>
#include <iostream>
void require(bool b,const char* m){if(!b){std::cerr<<"FAILED: "<<m<<'\n';std::abort();}}
bool near(float a,float b){return std::fabs(a-b)<0.001f;}
struct Health{int value=100;};
void hierarchy(){
 roe::Scene scene("Test");auto p=scene.CreateEntity("Player"),c=scene.CreateEntity("Camera");
 require(scene.EntityCount()==2,"entity count");p.LocalTransform()->position={10,0,0};p.LocalTransform()->rotation={0,0,90};c.LocalTransform()->position={2,0,0};
 require(c.SetParent(p),"set parent");auto w=c.WorldPosition();require(near(w.x,10)&&near(w.y,2),"world transform combines parent");
 require(c.Parent().Id()==p.Id()&&p.Children().size()==1,"hierarchy query");require(!p.SetParent(c),"cycle rejected");
 require(c.ClearParent(),"clear parent");w=c.WorldPosition();require(near(w.x,2)&&near(w.y,0),"detached child transform");
}
void components(){
 roe::Scene s;auto e=s.CreateEntity("Unit");auto& h=e.AddComponent<Health>();h.value=75;
 require(e.GetComponent<Health>()&&e.GetComponent<Health>()->value==75,"component add/get");
 require(e.RemoveComponent<Health>()&&!e.GetComponent<Health>(),"component remove");
 auto child=s.CreateEntity("Child");require(child.SetParent(e),"attach child");auto old=e.Id();
 require(s.DestroyEntity(e),"destroy");require(!e.IsValid()&&!child.IsValid(),"recursive destruction");
 auto replacement=s.CreateEntity();require(replacement.Id().index==old.index&&replacement.Id().generation!=old.generation,"generation-safe reuse");
 require(!s.FindEntity(old).IsValid(),"stale ID invalid");
}
void profiles(){
 roe::HardwareCapabilities min{4,8,8,4,10,1,2,true,false};
 roe::RuntimeConfig fast{roe::RuntimeProfile::FastTest,roe::GraphicsBackend::Vulkan,true};
 auto r=roe::ValidateRuntime(fast,min);require(r.supported&&!r.omni_gi_available,"Fast Test works with GI forced off");
 auto low_disk=min;low_disk.free_storage_gb=9;require(!roe::ValidateRuntime(fast,low_disk).supported,"less than 10 GB free storage is rejected");
 auto effective=roe::ResolveRuntimeConfig(fast,min);require(!effective.omni_gi_enabled,"resolved Fast Test config forcibly disables GI");
 roe::RuntimeConfig high{roe::RuntimeProfile::Recommended,roe::GraphicsBackend::Vulkan,true};
 r=roe::ValidateRuntime(high,min);require(!r.supported&&!r.omni_gi_available,"minimum hardware fails recommended profile");
 roe::HardwareCapabilities rec{6,12,16,8,50,1,3,true,false};
 r=roe::ValidateRuntime(high,rec);require(r.supported&&r.omni_gi_available,"recommended Vulkan enables GI");
 roe::HardwareCapabilities dx{6,12,16,8,50,0,0,true,true};high.backend=roe::GraphicsBackend::DirectX12;
 r=roe::ValidateRuntime(high,dx);require(r.supported&&r.omni_gi_available,"DX12 Ultimate enables GI");
}
void c_api_bridge(){
 auto scene=RoeScene_Create("C ABI"); require(scene!=nullptr,"C ABI scene create");
 require(RoeScene_GetEntityCount(scene)==0,"C ABI empty count");
 auto id=RoeScene_CreateEntity(scene,"Bridge Entity");
 require(id!=0&&RoeScene_GetEntityCount(scene)==1,"C ABI entity create/count");
 require(!RoeScene_SetTransform(scene,999,0,0,0,0,0,0,1,1,1),"C ABI rejects invalid entity");
 require(!RoeScene_SetTransform(scene,id,NAN,0,0,0,0,0,1,1,1),"C ABI rejects non-finite transform");
 require(RoeScene_SetTransform(scene,id,1.25f,-2.5f,3.75f,10,20,30,2,3,4),"C ABI accepts transform");
 float p[3]{},r[3]{},s[3]{};
 require(RoeScene_GetTransform(scene,id,&p[0],&p[1],&p[2],&r[0],&r[1],&r[2],&s[0],&s[1],&s[2]),"C ABI transform readback");
 require(near(p[0],1.25f)&&near(p[1],-2.5f)&&near(p[2],3.75f),"C ABI position roundtrip");
 require(near(r[0],10)&&near(r[1],20)&&near(r[2],30),"C ABI rotation roundtrip");
 require(near(s[0],2)&&near(s[1],3)&&near(s[2],4),"C ABI scale roundtrip");
 require(!RoeScene_GetTransform(scene,999,nullptr,nullptr,nullptr,nullptr,nullptr,nullptr,nullptr,nullptr,nullptr),"C ABI rejects invalid readback");
 require(RoeScene_DestroyEntity(scene,id),"C ABI entity destroy");
 require(RoeScene_GetEntityCount(scene)==0,"C ABI count after destroy");
 require(!RoeScene_GetTransform(scene,id,nullptr,nullptr,nullptr,nullptr,nullptr,nullptr,nullptr,nullptr,nullptr),"C ABI rejects stale entity");
 require(!RoeScene_DestroyEntity(scene,id),"C ABI rejects duplicate destroy");
 RoeScene_Destroy(scene); require(RoeScene_GetEntityCount(nullptr)==0,"C ABI null handle safe");
}
void c_api_hierarchy(){
 auto scene=RoeScene_Create("C ABI Hierarchy");require(scene!=nullptr,"C ABI hierarchy scene create");
 auto parent=RoeScene_CreateEntity(scene,"Parent");
 auto child=RoeScene_CreateEntity(scene,"Child");
 auto grand=RoeScene_CreateEntity(scene,"Grandchild");
 require(parent!=0&&child!=0&&grand!=0,"C ABI hierarchy entity create");
 require(RoeScene_GetParent(scene,child)==0,"C ABI child starts parentless");
 require(RoeScene_GetChildCount(scene,parent)==0,"C ABI parent starts childless");
 require(RoeScene_SetParent(scene,child,parent)==1,"C ABI set parent");
 require(RoeScene_SetParent(scene,grand,child)==1,"C ABI set grandparent");
 require(RoeScene_GetParent(scene,child)==parent,"C ABI get parent");
 require(RoeScene_GetParent(scene,grand)==child,"C ABI get grandparent");
 require(RoeScene_GetChildCount(scene,parent)==1,"C ABI child count");
 require(RoeScene_GetChildCount(scene,child)==1,"C ABI grandchild count");
 RoeSceneEntity kids[4]{};
 require(RoeScene_GetChildren(scene,parent,kids,4)==1&&kids[0]==child,"C ABI get children");
 require(RoeScene_GetChildren(scene,parent,nullptr,0)==1,"C ABI get children null out returns total");
 auto child2=RoeScene_CreateEntity(scene,"Child2");
 require(RoeScene_SetParent(scene,child2,parent)==1,"C ABI set second parent");
 require(RoeScene_GetChildCount(scene,parent)==2,"C ABI two children");
 RoeSceneEntity one[1]{};
 require(RoeScene_GetChildren(scene,parent,one,1)==1&&one[0]==child,"C ABI get children honours capacity");
 require(RoeScene_GetChildren(scene,parent,nullptr,0)==2,"C ABI get children null out returns total count");
 require(RoeScene_SetParent(scene,parent,child)==0,"C ABI cycle rejected");
 require(RoeScene_GetParent(scene,parent)==0,"C ABI parent still root after cycle attempt");
 require(RoeScene_SetParent(scene,parent,grand)==0,"C ABI indirect cycle rejected");
 require(RoeScene_SetParent(scene,child,child)==0,"C ABI self-parent rejected");
 require(RoeScene_GetParent(scene,child)==parent,"C ABI parent unchanged after self-parent attempt");
 require(RoeScene_SetParent(scene,child,0)==1,"C ABI detach");
 require(RoeScene_GetParent(scene,child)==0,"C ABI detached child has no parent");
 require(RoeScene_GetChildCount(scene,parent)==1,"C ABI child count after detach");
 require(RoeScene_GetParent(scene,grand)==child,"C ABI grandchild still attached after detach");
 require(RoeScene_SetParent(scene,999,parent)==0,"C ABI set parent rejects invalid entity");
 require(RoeScene_SetParent(scene,child,999)==0,"C ABI set parent rejects invalid parent");
 require(RoeScene_SetParent(nullptr,child,parent)==0,"C ABI set parent rejects null handle");
 require(RoeScene_SetParent(scene,child,parent)==1,"C ABI reattach after invalid attempts");
 require(RoeScene_GetParent(nullptr,child)==0,"C ABI get parent null handle safe");
 require(RoeScene_GetParent(scene,999)==0,"C ABI get parent rejects invalid entity");
 require(RoeScene_GetChildCount(nullptr,child)==0,"C ABI child count null handle safe");
 require(RoeScene_GetChildCount(scene,999)==0,"C ABI child count rejects invalid entity");
 require(RoeScene_GetChildren(nullptr,child,kids,4)==0,"C ABI get children null handle safe");
 require(RoeScene_GetChildren(scene,999,kids,4)==0,"C ABI get children rejects invalid entity");
 require(RoeScene_GetChildren(scene,child,nullptr,0)==1,"C ABI get children null out after reattach");
 require(RoeScene_DestroyEntity(scene,parent)==1,"C ABI destroy parent");
 require(RoeScene_GetEntityCount(scene)==0,"C ABI recursive destroy empties scene");
 require(RoeScene_GetParent(scene,child)==0,"C ABI stale child get parent is 0");
 require(RoeScene_SetParent(scene,child,parent)==0,"C ABI stale child set parent is 0");
 require(RoeScene_GetChildCount(scene,parent)==0,"C ABI stale parent child count is 0");
 require(RoeScene_GetChildren(scene,child,kids,4)==0,"C ABI stale child get children is 0");
 RoeScene_Destroy(scene);
 require(RoeScene_GetParent(nullptr,1)==0,"C ABI get parent null handle after destroy");
}
void c_api_session(){
 // Simulates the Tauri persistent-session call pattern: one scene lives
 // across create/transform/parent/save-like/destroy steps, the way the
 // editor's native scene session uses the C ABI.
 auto scene=RoeScene_Create("Session");require(scene!=nullptr,"C ABI session scene create");
 auto root=RoeScene_CreateEntity(scene,"Root");
 auto child=RoeScene_CreateEntity(scene,"Child");
 auto grand=RoeScene_CreateEntity(scene,"Grandchild");
 require(root!=0&&child!=0&&grand!=0,"C ABI session entity create");
 require(RoeScene_SetTransform(scene,root,0,0,0,0,0,0,1,1,1),"C ABI session root transform");
 require(RoeScene_SetTransform(scene,child,1,0,0,0,0,0,1,1,1),"C ABI session child transform");
 require(RoeScene_SetParent(scene,child,root)==1,"C ABI session set parent");
 require(RoeScene_SetParent(scene,grand,child)==1,"C ABI session set grandparent");
 require(RoeScene_GetParent(scene,grand)==child,"C ABI session grandparent readback");
 // Save-like round-trip: transforms read back as written.
 float p[3]{},r[3]{},s[3]{};
 require(RoeScene_GetTransform(scene,child,&p[0],&p[1],&p[2],&r[0],&r[1],&r[2],&s[0],&s[1],&s[2]),"C ABI session transform readback");
 require(near(p[0],1.0f),"C ABI session position roundtrip");
 // Destroying one entity prunes its mapped descendants, like the editor's
 // destroy path must.
 require(RoeScene_DestroyEntity(scene,child)==1,"C ABI session destroy child");
 require(RoeScene_GetEntityCount(scene)==1,"C ABI session count after recursive destroy");
 require(RoeScene_GetParent(scene,grand)==0,"C ABI session stale grandchild");
 require(RoeScene_GetChildCount(scene,root)==0,"C ABI session root childless after destroy");
 // The session survives: new entities can still be created afterwards.
 auto fresh=RoeScene_CreateEntity(scene,"Fresh");
 require(fresh!=0&&RoeScene_GetEntityCount(scene)==2,"C ABI session reusable after destroy");
 RoeScene_Destroy(scene);
}
void sprite_component(){
 roe::Scene s("Sprites");auto e=s.CreateEntity("Hero");
 roe::Sprite2D sprite;sprite.texture="Assets/hero.png";sprite.width=2.0f;sprite.height=1.0f;sprite.sort_order=7;
 std::string error;
 require(roe::IsValidSprite2D(sprite,error),"valid sprite accepted");
 auto& added=e.AddComponent<roe::Sprite2D>(sprite);
 require(added.texture=="Assets/hero.png"&&added.width==2.0f&&added.height==1.0f&&added.sort_order==7,"sprite component stored");
 require(e.GetComponent<roe::Sprite2D>()&&e.GetComponent<roe::Sprite2D>()->sort_order==7,"sprite component queried");
 e.LocalTransform()->position={1,2,0};e.LocalTransform()->rotation={0,0,45};
 require(e.LocalTransform()->rotation.z==45,"sprite rotation uses the entity transform");
 require(s.Entities().size()==1&&s.Entities()[0].Id()==e.Id(),"scene entity iteration lists alive entities");
 // Invalid sprite values are rejected with a clear error.
 roe::Sprite2D bad=sprite;
 bad.width=0;require(!roe::IsValidSprite2D(bad,error)&&error.find("sprite size")!=std::string::npos,"zero sprite size rejected");
 bad=sprite;bad.width=NAN;require(!roe::IsValidSprite2D(bad,error),"NaN sprite size rejected");
 bad=sprite;bad.width=INFINITY;require(!roe::IsValidSprite2D(bad,error),"infinite sprite size rejected");
 bad=sprite;bad.height=1000.5f;require(!roe::IsValidSprite2D(bad,error),"oversized sprite rejected");
 bad=sprite;bad.sort_order=1000001;require(!roe::IsValidSprite2D(bad,error)&&error.find("order")!=std::string::npos,"out-of-range sprite order rejected");
 bad=sprite;bad.sort_order=-1000001;require(!roe::IsValidSprite2D(bad,error),"negative out-of-range sprite order rejected");
 bad=sprite;bad.texture="";require(!roe::IsValidSprite2D(bad,error)&&error.find("empty")!=std::string::npos,"empty sprite texture rejected");
 bad=sprite;bad.texture="../outside.png";require(!roe::IsValidSprite2D(bad,error)&&error.find("outside")!=std::string::npos,"escaping sprite texture rejected");
 bad=sprite;bad.texture="/abs/outside.png";require(!roe::IsValidSprite2D(bad,error),"absolute sprite texture rejected");
 bad=sprite;bad.texture="C:\\outside.png";require(!roe::IsValidSprite2D(bad,error),"drive-letter sprite texture rejected");
 bad=sprite;bad.texture="Assets/../secret.png";require(!roe::IsValidSprite2D(bad,error),"traversal inside Assets rejected");
 bad=sprite;bad.texture="Assets/sprite.tga";require(!roe::IsValidSprite2D(bad,error)&&error.find("unsupported")!=std::string::npos,"unsupported sprite image format rejected");
 
 // C API sprite set/get/clear and rejections.
 auto scene=RoeScene_Create("SpriteCApi");auto id=RoeScene_CreateEntity(scene,"Hero");
 require(scene!=nullptr&&id!=0,"C ABI sprite scene created");
 char tex[128]={};float w=0,h=0;int32_t order=0;
 require(RoeScene_GetSprite(scene,id,tex,sizeof(tex),&w,&h,&order)==0,"C ABI entity starts without sprite");
 require(RoeScene_SetSprite(scene,id,"Assets/hero.png",2.0f,1.0f,7)==1,"C ABI set sprite");
 require(RoeScene_GetSprite(scene,id,tex,sizeof(tex),&w,&h,&order)==1&&std::string(tex)=="Assets/hero.png"&&near(w,2.0f)&&near(h,1.0f)&&order==7,"C ABI sprite round-trips");
 require(RoeScene_SetSprite(scene,id,"../outside.png",1,1,0)==0,"C ABI rejects escaping sprite texture");
 require(RoeScene_SetSprite(scene,id,"Assets/hero.png",0,1,0)==0,"C ABI rejects zero sprite size");
 require(RoeScene_SetSprite(scene,id,"Assets/hero.png",1,1,2000000)==0,"C ABI rejects out-of-range sprite order");
 require(RoeScene_GetSprite(scene,id,tex,sizeof(tex),&w,&h,&order)==1&&order==7,"C ABI keeps sprite after rejected set");
 require(RoeScene_ClearSprite(scene,id)==1&&RoeScene_GetSprite(scene,id,tex,sizeof(tex),&w,&h,&order)==0,"C ABI clear sprite");
 RoeScene_Destroy(scene);
}
int main(){hierarchy();components();profiles();c_api_bridge();c_api_hierarchy();c_api_session();sprite_component();std::cout<<"All ROE scene, C ABI bridge, and runtime profile tests passed.\\n";}
