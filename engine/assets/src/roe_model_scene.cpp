#include "roe_model_scene.h"
#include <exception>
namespace roe {
bool ModelInstance::IsValid() const noexcept {
 if(!root.IsValid())return false;
 for(const auto& node:nodes)if(!node.IsValid())return false;
 for(const auto& mesh:mesh_entities)if(!mesh.IsValid())return false;
 return true;
}
ModelInstantiateResult InstantiateModel(Scene& scene,std::shared_ptr<const ModelAsset> asset,const char* name){
 ModelInstantiateResult result;
 if(!asset||!asset->IsValid()){result.error="Cannot instantiate an invalid model asset.";return result;}
 try{
  result.instance.root=scene.CreateEntity(name&&*name?name:"Imported Model");
  result.instance.nodes.reserve(asset->nodes.size());
  for(const auto& source:asset->nodes){
   auto node=scene.CreateEntity(source.name.empty()?"Model Node":source.name.c_str());
   node.AddComponent<ImportedNodeTransform>(ImportedNodeTransform{source.local_transform});
   result.instance.nodes.push_back(node);
  }
  for(std::size_t i=0;i<asset->nodes.size();++i){
   const auto parent=asset->nodes[i].parent;
   const bool attached=parent<0?result.instance.nodes[i].SetParent(result.instance.root):
    result.instance.nodes[i].SetParent(result.instance.nodes[static_cast<std::size_t>(parent)]);
   if(!attached)throw std::runtime_error("Failed to construct imported node hierarchy.");
  }
  for(std::size_t i=0;i<asset->nodes.size();++i){
   for(const auto mesh_index:asset->nodes[i].mesh_indices){
    auto mesh=scene.CreateEntity(asset->meshes[mesh_index].name.empty()?"Mesh":asset->meshes[mesh_index].name.c_str());
    if(!mesh.SetParent(result.instance.nodes[i]))throw std::runtime_error("Failed to attach imported mesh.");
    mesh.AddComponent<ImportedMeshComponent>(ImportedMeshComponent{asset,mesh_index});
    result.instance.mesh_entities.push_back(mesh);
   }
  }
  result.success=result.instance.IsValid();
  if(!result.success)throw std::runtime_error("Imported scene contains invalid entity handles.");
 }catch(const std::exception& error){
  if(result.instance.root.IsValid())scene.DestroyEntity(result.instance.root);
  result.instance={};result.error=error.what();return result;
 }
 return result;
}
} // namespace roe
