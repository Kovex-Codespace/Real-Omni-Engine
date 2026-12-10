#include "roe_model_scene.h"
#include <cstdlib>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <utility>
void require(bool v,const char* m){if(!v){std::cerr<<"FAILED: "<<m<<'\n';std::abort();}}
const char* kTriangleGltf = R"({"asset":{"version":"2.0","generator":"ROE test"},"scene":0,"scenes":[{"nodes":[0]}],"nodes":[{"name":"TriangleNode","mesh":0,"translation":[2,3,4],"rotation":[0,0,0.70710678,0.70710678],"scale":[2,2,2]}],"meshes":[{"primitives":[{"attributes":{"POSITION":0},"indices":1}]}],"buffers":[{"uri":"data:application/octet-stream;base64,AAAAvwAAAAAAAAAAAAAAPwAAAAAAAAAAAAAAAAAAAD8AAAAAAAABAAIA","byteLength":42}],"bufferViews":[{"buffer":0,"byteOffset":0,"byteLength":36,"target":34962},{"buffer":0,"byteOffset":36,"byteLength":6,"target":34963}],"accessors":[{"bufferView":0,"componentType":5126,"count":3,"type":"VEC3","min":[-0.5,0,0],"max":[0.5,0.5,0]},{"bufferView":1,"componentType":5123,"count":3,"type":"SCALAR"}]})";
int main(){
 roe::ModelAsset asset;
 auto missing=roe::ImportModel("this-file-does-not-exist.glb",asset);require(!missing.success,"missing file rejected");
 auto unsupported=roe::ImportModel("unsupported.obj",asset);require(!unsupported.success&&unsupported.error.find("Unsupported")!=std::string::npos,"unsupported format rejected");
 auto path=std::filesystem::temp_directory_path()/"roe-triangle-import-test.gltf";
 {
  std::ofstream f(path);
  f<<kTriangleGltf;
 }
 auto imported=roe::ImportModel(path.string(),asset);std::error_code ec;std::filesystem::remove(path,ec);
 require(imported.success,"triangle glTF imported");
 require(imported.mesh_count==1&&imported.node_count==1,"mesh and node hierarchy imported");
 require(asset.meshes[0].vertices.size()==3&&asset.meshes[0].indices.size()==3,"vertex and index buffers populated");
 require(asset.IsValid(),"imported asset validates");
 auto shared_asset=std::make_shared<roe::ModelAsset>(std::move(asset));
 roe::Scene scene;
 auto instance=roe::InstantiateModel(scene,shared_asset,"Imported Triangle");
 require(instance.success&&instance.instance.IsValid(),"imported model instantiated into scene");
 require(scene.EntityCount()==3,"root, node and mesh entities created");
 require(instance.instance.nodes.size()==1&&instance.instance.mesh_entities.size()==1,"scene hierarchy and mesh entity created");
 auto* imported_transform=instance.instance.nodes[0].LocalTransform();
 require(imported_transform&&imported_transform->position.x==2.0f&&imported_transform->position.y==3.0f&&imported_transform->position.z==4.0f,"imported node translation applied to scene transform");
 require(std::abs(imported_transform->scale.x-2.0f)<0.01f&&std::abs(imported_transform->scale.y-2.0f)<0.01f&&std::abs(imported_transform->scale.z-2.0f)<0.01f,"imported node scale applied to scene transform");
 require(std::abs(imported_transform->rotation.z-90.0f)<0.01f,"imported node rotation applied to scene transform");
 const auto world_position=instance.instance.mesh_entities[0].WorldPosition();
 require(world_position.x==2.0f&&world_position.y==3.0f&&world_position.z==4.0f,"imported mesh inherits node world transform");
 auto* mesh_component=instance.instance.mesh_entities[0].GetComponent<roe::ImportedMeshComponent>();
 require(mesh_component&&mesh_component->asset==shared_asset&&mesh_component->mesh_index==0,"mesh component retains imported asset data");
 // Slice 3 (spec v0.4): portable model source references. A scene document
 // stores "Assets/<name>.glb" (or a bare "<name>.glb" from older documents);
 // the reference resolves under the project folder and instantiates into the
 // native scene, so an imported model reloads on reopen. References that
 // escape the project, or point at missing/unsupported files, are rejected.
 const auto project = std::filesystem::temp_directory_path()/"roe-model-source-test";
 std::error_code cleanup_ec; std::filesystem::remove_all(project, cleanup_ec);
 std::filesystem::create_directories(project/"Assets");
 { std::ofstream f(project/"Assets"/"triangle.gltf"); f<<kTriangleGltf; }
 roe::Scene source_scene;
 auto reloaded = roe::InstantiateModelFromSource(source_scene, project.string(), "Assets/triangle.gltf", "Reloaded Triangle");
 require(reloaded.success, "Assets/triangle.gltf reloads from a portable reference");
 require(reloaded.resolved_path == (project/"Assets"/"triangle.gltf").string(), "resolved path is the project Assets file");
 require(source_scene.EntityCount() == 3, "reloaded model creates root, node and mesh entities");
 require(reloaded.instance.nodes.size() == 1 && reloaded.instance.mesh_entities.size() == 1, "reloaded model hierarchy and mesh entity created");
 const auto reloaded_world = reloaded.instance.mesh_entities[0].WorldPosition();
 require(reloaded_world.x == 2.0f && reloaded_world.y == 3.0f && reloaded_world.z == 4.0f, "reloaded mesh inherits imported node transform");
 auto legacy = roe::InstantiateModelFromSource(source_scene, project.string(), "triangle.gltf", "Reloaded Triangle");
 require(legacy.success, "bare filename resolves under Assets/ (legacy documents)");
 std::string resolved_path;
 require(roe::ResolveModelSourcePath(project.string(), "Assets/triangle.gltf", resolved_path) && resolved_path == (project/"Assets"/"triangle.gltf").string(), "Assets/ reference resolves to the project file");
 require(!roe::IsPortableModelSource("../evil.gltf"), "parent traversal rejected");
 require(!roe::IsPortableModelSource("Assets/../evil.gltf"), "traversal inside Assets/ rejected");
 require(!roe::IsPortableModelSource("/abs/path.glb"), "absolute path rejected");
 require(!roe::IsPortableModelSource("C:\\models\\x.glb"), "drive-letter path rejected");
 require(!roe::IsPortableModelSource("model.obj"), "unsupported extension rejected");
 require(!roe::IsPortableModelSource(""), "empty reference rejected");
 auto missing_ref = roe::InstantiateModelFromSource(source_scene, project.string(), "Assets/missing.gltf");
 require(!missing_ref.success && !missing_ref.error.empty(), "missing asset file rejected with an error");
 auto traversal = roe::InstantiateModelFromSource(source_scene, project.string(), "../triangle.gltf");
 require(!traversal.success, "traversal reference never instantiates");
 std::filesystem::remove_all(project, cleanup_ec);
 std::cout<<"Asset importer tests passed.\n";
}
