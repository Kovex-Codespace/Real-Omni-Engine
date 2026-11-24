#include "roe_scene.h"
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
int main(){hierarchy();components();profiles();std::cout<<"All ROE scene and runtime profile tests passed.\n";}
