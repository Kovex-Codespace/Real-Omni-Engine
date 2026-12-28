#include "roe_scene.h"
#include <algorithm>
#include <cmath>
#include <stdexcept>
namespace roe {
namespace {
constexpr float pi=3.14159265358979323846f; constexpr std::uint32_t no_parent=UINT32_MAX;
float rad(float d) noexcept{return d*pi/180.0f;}
Mat4 local_matrix(const Transform& t) noexcept {
 float sx=std::sin(rad(t.rotation.x)),cx=std::cos(rad(t.rotation.x));
 float sy=std::sin(rad(t.rotation.y)),cy=std::cos(rad(t.rotation.y));
 float sz=std::sin(rad(t.rotation.z)),cz=std::cos(rad(t.rotation.z));
 Mat4 m=Mat4::Identity();
 m.values[0]=cz*cy*t.scale.x;m.values[1]=sz*cy*t.scale.x;m.values[2]=-sy*t.scale.x;
 m.values[4]=(cz*sy*sx-sz*cx)*t.scale.y;m.values[5]=(sz*sy*sx+cz*cx)*t.scale.y;m.values[6]=cy*sx*t.scale.y;
 m.values[8]=(cz*sy*cx+sz*sx)*t.scale.z;m.values[9]=(sz*sy*cx-cz*sx)*t.scale.z;m.values[10]=cy*cx*t.scale.z;
 m.values[12]=t.position.x;m.values[13]=t.position.y;m.values[14]=t.position.z;return m;
}
}
Mat4 Mat4::Identity() noexcept{Mat4 m{};m.values[0]=m.values[5]=m.values[10]=m.values[15]=1;return m;}
Mat4 Mat4::operator*(const Mat4& b) const noexcept{
 Mat4 r{};for(int c=0;c<4;++c)for(int row=0;row<4;++row)for(int k=0;k<4;++k)r.values[c*4+row]+=values[k*4+row]*b.values[c*4+k];return r;
}
Scene::Scene(const char* n):name_((n&&*n)?n:"Scene"){} Scene::~Scene()=default;
Entity Scene::CreateEntity(const char* n){
 std::uint32_t i;if(!free_.empty()){i=free_.back();free_.pop_back();}
 else{if(slots_.size()>=static_cast<std::size_t>(UINT32_MAX))throw std::length_error("Scene entity capacity exhausted");i=static_cast<std::uint32_t>(slots_.size());slots_.emplace_back();}
 auto& s=slots_[i];s.alive=true;s.name=(n&&*n)?n:"Entity";s.transform=Transform{};s.parent=no_parent;s.children.clear();++alive_count_;return Entity(this,{i,s.generation});
}
bool Scene::DestroyEntity(Entity e) noexcept{if(e.scene_!=this||!IsAlive(e.id_))return false;DestroyIndex(e.id_.index);return true;}
void Scene::DestroyIndex(std::uint32_t i) noexcept{
 if(i>=slots_.size()||!slots_[i].alive)return;while(!slots_[i].children.empty())DestroyIndex(slots_[i].children.back());
 auto& s=slots_[i];if(s.parent!=no_parent&&s.parent<slots_.size()){auto& v=slots_[s.parent].children;v.erase(std::remove(v.begin(),v.end(),i),v.end());}
 for(auto& p:pools_)p.second->Erase(i);s.alive=false;s.name.clear();s.parent=no_parent;s.children.clear();s.transform=Transform{};
 ++s.generation;if(s.generation==0)++s.generation;free_.push_back(i);--alive_count_;
}
void Scene::Clear() noexcept{for(std::uint32_t i=0;i<slots_.size();++i)if(slots_[i].alive)DestroyIndex(i);}
Entity Scene::FindEntity(EntityId id) noexcept{return IsAlive(id)?Entity(this,id):Entity{};}
Entity Scene::FindEntity(EntityId id) const noexcept{return IsAlive(id)?Entity(const_cast<Scene*>(this),id):Entity{};}
std::vector<Entity> Scene::Entities() const{
 std::vector<Entity> out;out.reserve(alive_count_);
 for(std::uint32_t i=0;i<slots_.size();++i)if(slots_[i].alive)out.push_back(Entity(const_cast<Scene*>(this),{i,slots_[i].generation}));
 return out;
}
bool Scene::IsAlive(EntityId id) const noexcept{return id.IsValid()&&id.index<slots_.size()&&slots_[id.index].alive&&slots_[id.index].generation==id.generation;}
Scene::Slot* Scene::GetSlot(EntityId id) noexcept{return IsAlive(id)?&slots_[id.index]:nullptr;}
const Scene::Slot* Scene::GetSlot(EntityId id) const noexcept{return IsAlive(id)?&slots_[id.index]:nullptr;}
void Scene::SetName(const char* n){name_=(n&&*n)?n:"Scene";}
bool Scene::SetParent(EntityId child,EntityId parent) noexcept{
 auto* c=GetSlot(child);auto* p=GetSlot(parent);if(!c||!p||child==parent)return false;
 auto cursor=parent.index;while(cursor!=no_parent){if(cursor==child.index||cursor>=slots_.size()||!slots_[cursor].alive)return false;cursor=slots_[cursor].parent;}
 if(c->parent==parent.index)return true;
 if(c->parent!=no_parent&&c->parent<slots_.size()){auto& old=slots_[c->parent].children;old.erase(std::remove(old.begin(),old.end(),child.index),old.end());}
 c->parent=parent.index;p->children.push_back(child.index);return true;
}
Mat4 Scene::WorldMatrix(EntityId id) const noexcept{
 auto* s=GetSlot(id);if(!s)return Mat4::Identity();auto local=local_matrix(s->transform);
 if(s->parent==no_parent||s->parent>=slots_.size())return local;const auto& p=slots_[s->parent];if(!p.alive)return local;
 return WorldMatrix({s->parent,p.generation})*local;
}
bool Entity::IsValid() const noexcept{return scene_&&scene_->IsAlive(id_);}
const char* Entity::Name() const noexcept{return IsValid()?scene_->slots_[id_.index].name.c_str():"";}
bool Entity::SetName(const char* n){if(!IsValid())return false;scene_->slots_[id_.index].name=(n&&*n)?n:"Entity";return true;}
Transform* Entity::LocalTransform() noexcept{return IsValid()?&scene_->slots_[id_.index].transform:nullptr;}
const Transform* Entity::LocalTransform() const noexcept{return const_cast<Entity*>(this)->LocalTransform();}
Mat4 Entity::WorldMatrix() const noexcept{return IsValid()?scene_->WorldMatrix(id_):Mat4::Identity();}
Vec3 Entity::WorldPosition() const noexcept{auto m=WorldMatrix();return {m.values[12],m.values[13],m.values[14]};}
bool Entity::SetParent(Entity p){return IsValid()&&p.IsValid()&&scene_==p.scene_&&scene_->SetParent(id_,p.id_);}
bool Entity::ClearParent(){
 if(!IsValid())return false;auto& s=scene_->slots_[id_.index];if(s.parent==no_parent)return true;
 auto& v=scene_->slots_[s.parent].children;v.erase(std::remove(v.begin(),v.end(),id_.index),v.end());s.parent=no_parent;return true;
}
Entity Entity::Parent() const noexcept{
 if(!IsValid())return {};auto p=scene_->slots_[id_.index].parent;if(p==no_parent||p>=scene_->slots_.size())return {};
 const auto& s=scene_->slots_[p];return s.alive?Entity(scene_,{p,s.generation}):Entity{};
}
std::vector<Entity> Entity::Children() const{
 std::vector<Entity> out;if(!IsValid())return out;const auto& v=scene_->slots_[id_.index].children;out.reserve(v.size());
 for(auto i:v)if(i<scene_->slots_.size()){const auto& s=scene_->slots_[i];if(s.alive)out.push_back(Entity(scene_,{i,s.generation}));}return out;
}
} // namespace roe
