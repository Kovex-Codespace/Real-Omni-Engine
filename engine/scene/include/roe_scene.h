#pragma once
#include <cstdint>
#include <memory>
#include <stdexcept>
#include <string>
#include <typeindex>
#include <unordered_map>
#include <utility>
#include <vector>
namespace roe {
struct Vec3 { float x=0,y=0,z=0; };
struct Mat4 { float values[16]{}; static Mat4 Identity() noexcept; Mat4 operator*(const Mat4&) const noexcept; };
struct Transform { Vec3 position{},rotation{}; Vec3 scale{1,1,1}; };
struct EntityId {
 std::uint32_t index=UINT32_MAX,generation=0;
 bool IsValid() const noexcept { return index!=UINT32_MAX&&generation!=0; }
 friend bool operator==(EntityId a,EntityId b) noexcept { return a.index==b.index&&a.generation==b.generation; }
};
class Scene;
class Entity {
public:
 Entity()=default; bool IsValid() const noexcept; explicit operator bool() const noexcept{return IsValid();}
 EntityId Id() const noexcept{return id_;} const char* Name() const noexcept; bool SetName(const char*);
 Transform* LocalTransform() noexcept; const Transform* LocalTransform() const noexcept;
 Mat4 WorldMatrix() const noexcept; Vec3 WorldPosition() const noexcept;
 bool SetParent(Entity); bool ClearParent(); Entity Parent() const noexcept; std::vector<Entity> Children() const;
 template<class T,class... A> T& AddComponent(A&&...);
 template<class T> T* GetComponent() noexcept;
 template<class T> const T* GetComponent() const noexcept;
 template<class T> bool RemoveComponent() noexcept;
private:
 friend class Scene; Entity(Scene* s,EntityId id) noexcept:scene_(s),id_(id){}
 Scene* scene_=nullptr; EntityId id_{};
};
class Scene {
public:
 explicit Scene(const char* name="Scene"); ~Scene();
 Scene(const Scene&)=delete; Scene& operator=(const Scene&)=delete;
 Scene(Scene&&)=delete; Scene& operator=(Scene&&)=delete;
 Entity CreateEntity(const char* name="Entity"); bool DestroyEntity(Entity) noexcept; void Clear() noexcept;
 Entity FindEntity(EntityId) noexcept; Entity FindEntity(EntityId) const noexcept;
 // Alive entities in slot order (used by scene-wide passes such as 2D sprite collection).
 std::vector<Entity> Entities() const;
 std::size_t EntityCount() const noexcept{return alive_count_;}
 const char* Name() const noexcept{return name_.c_str();} void SetName(const char*);
private:
 friend class Entity;
 struct Slot { std::uint32_t generation=1; bool alive=false; std::string name; Transform transform{}; std::uint32_t parent=UINT32_MAX; std::vector<std::uint32_t> children; };
 struct IComponentPool { virtual ~IComponentPool()=default; virtual void Erase(std::uint32_t) noexcept=0; };
 template<class T> struct ComponentPool final:IComponentPool {
  std::unordered_map<std::uint32_t,T> values;
  void Erase(std::uint32_t i) noexcept override{values.erase(i);}
 };
 bool IsAlive(EntityId) const noexcept; Slot* GetSlot(EntityId) noexcept; const Slot* GetSlot(EntityId) const noexcept;
 bool SetParent(EntityId,EntityId) noexcept; Mat4 WorldMatrix(EntityId) const noexcept; void DestroyIndex(std::uint32_t) noexcept;
 template<class T> ComponentPool<T>& Pool(){
  const std::type_index key(typeid(T)); auto it=pools_.find(key);
  if(it==pools_.end()){auto p=std::make_unique<ComponentPool<T>>();auto* out=p.get();pools_.emplace(key,std::move(p));return *out;}
  return *static_cast<ComponentPool<T>*>(it->second.get());
 }
 template<class T> ComponentPool<T>* FindPool() noexcept {
  auto it=pools_.find(std::type_index(typeid(T)));return it==pools_.end()?nullptr:static_cast<ComponentPool<T>*>(it->second.get());
 }
 std::string name_; std::vector<Slot> slots_; std::vector<std::uint32_t> free_;
 std::unordered_map<std::type_index,std::unique_ptr<IComponentPool>> pools_; std::size_t alive_count_=0;
};
template<class T,class... A> T& Entity::AddComponent(A&&... a){
 if(!IsValid())throw std::logic_error("Invalid entity");auto& v=scene_->Pool<T>().values;
 auto [it,ok]=v.try_emplace(id_.index,std::forward<A>(a)...);if(!ok)throw std::logic_error("Component already exists");return it->second;
}
template<class T> T* Entity::GetComponent() noexcept {
 if(!IsValid())return nullptr;auto* p=scene_->FindPool<T>();if(!p)return nullptr;
 auto it=p->values.find(id_.index);return it==p->values.end()?nullptr:&it->second;
}
template<class T> const T* Entity::GetComponent() const noexcept{return const_cast<Entity*>(this)->GetComponent<T>();}
template<class T> bool Entity::RemoveComponent() noexcept {
 if(!IsValid())return false;auto* p=scene_->FindPool<T>();return p&&p->values.erase(id_.index)!=0;
}
} // namespace roe
