#include "roe_model_scene.h"
#include "roe_assets_c_api.h"
#include "roe_scene_c_api.h"
#include <cstring>
#include <cstdlib>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <string>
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
#ifndef _WIN32
 // A symlink inside Assets/ pointing outside the project must not
 // smuggle a model in, even though the reference text looks portable.
 const auto outside_model = std::filesystem::temp_directory_path()/"roe-outside-model.gltf";
 { std::ofstream f(outside_model); f<<kTriangleGltf; }
 std::error_code link_ec;
 std::filesystem::create_symlink(outside_model, project/"Assets"/"evil.gltf", link_ec);
 if (!link_ec) {
  std::string evil_resolved;
  require(!roe::ResolveModelSourcePath(project.string(), "Assets/evil.gltf", evil_resolved),
          "symlink model escaping Assets/ rejected");
  const std::size_t before = source_scene.EntityCount();
  auto evil = roe::InstantiateModelFromSource(source_scene, project.string(), "Assets/evil.gltf");
  require(!evil.success && source_scene.EntityCount() == before,
          "symlink model never instantiates and leaves no entities");
 }
 std::filesystem::remove(outside_model, link_ec);
 // glTF external references escaping the model folder are refused
 // before Assimp can follow them.
 const auto escape_gltf = project/"Assets"/"escape.gltf";
 { std::ofstream f(escape_gltf); f<<R"({"asset":{"version":"2.0"},"buffers":[{"uri":"../secret.bin","byteLength":4}]})"; }
 roe::ModelAsset escape_asset;
 auto escape_import = roe::ImportModel(escape_gltf.string(), escape_asset);
 require(!escape_import.success &&
         escape_import.error.find("outside") != std::string::npos,
         "glTF external reference escaping the folder rejected");
#endif
 // A node with a singular transform fails instantiation and leaves no
 // ghost entities (root/nodes are not parented yet at that point).
 {
  roe::ModelAsset broken;
  broken.materials.emplace_back();
  roe::ModelNode node;
  node.name = "Broken";
  node.local_transform = roe::Mat4::Identity();
  node.local_transform.values[0] = 0.0f;
  node.local_transform.values[5] = 0.0f;
  node.local_transform.values[10] = 0.0f;
  broken.nodes.push_back(node);
  roe::Scene broken_scene;
  auto broken_instance = roe::InstantiateModel(
      broken_scene, std::make_shared<roe::ModelAsset>(broken), "Broken");
  require(!broken_instance.success, "singular node transform rejected");
  require(broken_scene.EntityCount() == 0,
          "failed model instantiation leaves no ghost entities");
 }
 // Slice 6 (spec v0.4): the assets C ABI the Tauri editor links.
 // Instantiating through it must register root/node/mesh in the bridge
 // scene so RoeScene_* hierarchy and transform queries resolve them.
 require(RoeAssets_IsAvailable()==1,"assets C ABI reports the real importer");
 RoeSceneHandle bridge=RoeScene_Create("EditorScene");
 require(bridge!=nullptr,"bridge scene created");
 RoeSceneEntity root=0; RoeSceneEntity ids[8]={}; char error[256]={};
 const auto created=RoeAssets_InstantiateModelFromSource(bridge,project.string().c_str(),"Assets/triangle.gltf","Imported Triangle",&root,ids,8,error,sizeof(error));
 require(created==3,"C ABI instantiation creates root, node and mesh entities");
 require(root!=0&&ids[0]==root&&ids[1]!=0&&ids[2]!=0,"C ABI returns root first, then node and mesh bridge ids");
 require(RoeScene_GetEntityCount(bridge)==3,"bridge scene holds the instantiated hierarchy");
 require(RoeScene_GetChildCount(bridge,root)==1,"model root has the node as native child");
 RoeSceneEntity children[4]={};
 require(RoeScene_GetChildren(bridge,root,children,4)==1&&children[0]==ids[1],"root child is the imported node");
 require(RoeScene_GetParent(bridge,ids[1])==root,"imported node parent is the model root");
 require(RoeScene_GetParent(bridge,ids[2])==ids[1],"imported mesh parent is its node");
 float px=0,py=0,pz=0,rx=0,ry=0,rz=0,sx=0,sy=0,sz=0;
 require(RoeScene_GetTransform(bridge,ids[1],&px,&py,&pz,&rx,&ry,&rz,&sx,&sy,&sz)==1,"imported node transform readable through the bridge");
 require(px==2.0f&&py==3.0f&&pz==4.0f,"imported node translation survives the C ABI");
 require(std::abs(rz-90.0f)<0.01f&&std::abs(sx-2.0f)<0.01f,"imported node rotation and scale survive the C ABI");
 // Capacity truncation still reports the total created.
 RoeSceneEntity first_only[1]={};
 require(RoeAssets_InstantiateModelFromSource(bridge,project.string().c_str(),"triangle.gltf","Again",nullptr,first_only,1,error,sizeof(error))==3,"C ABI reports total entities even when the id buffer truncates");
 require(RoeScene_GetEntityCount(bridge)==6,"second instantiation adds its own hierarchy");
 // Error cases create nothing and fill the error buffer.
 std::memset(error,0,sizeof(error));
 require(RoeAssets_InstantiateModelFromSource(bridge,project.string().c_str(),"../triangle.gltf","Evil",nullptr,nullptr,0,error,sizeof(error))==0,"traversal reference rejected through the C ABI");
 require(error[0]!='\0',"traversal rejection fills the error buffer");
 require(RoeAssets_InstantiateModelFromSource(bridge,project.string().c_str(),"Assets/missing.gltf","Missing",nullptr,nullptr,0,error,sizeof(error))==0,"missing model rejected through the C ABI");
 require(RoeAssets_InstantiateModelFromSource(nullptr,project.string().c_str(),"Assets/triangle.gltf","NoScene",nullptr,nullptr,0,error,sizeof(error))==0,"null scene rejected through the C ABI");
 require(RoeAssets_InstantiateModelFromSource(bridge,nullptr,"Assets/triangle.gltf","NoRoot",nullptr,nullptr,0,error,sizeof(error))==0,"null project root rejected through the C ABI");
 require(RoeScene_GetEntityCount(bridge)==6,"failed instantiations create no entities");
 require(RoeScene_DestroyEntity(bridge,root)==1,"destroying the model root destroys its hierarchy");
 require(RoeScene_GetEntityCount(bridge)==3,"only the second hierarchy remains after root destroy");
 RoeScene_Destroy(bridge);
 std::filesystem::remove_all(project, cleanup_ec);

 // v0.5: embedded and bundled model textures.
 const char* kEmbeddedGltf = R"({"asset":{"version":"2.0"},"scene":0,"scenes":[{"nodes":[0]}],"nodes":[{"name":"TexNode","mesh":0}],"meshes":[{"primitives":[{"attributes":{"POSITION":0,"TEXCOORD_0":1},"indices":2,"material":0}]}],"materials":[{"name":"Mat","pbrMetallicRoughness":{"baseColorFactor":[0.5,0.25,1,1],"metallicFactor":0.9,"roughnessFactor":0.35,"baseColorTexture":{"index":0}}}],"textures":[{"source":0}],"images":[{"bufferView":3,"mimeType":"image/png","name":"checker"}],"buffers":[{"uri":"data:application/octet-stream;base64,AAAAvwAAAAAAAAAAAAAAPwAAAAAAAAAAAAAAAAAAAD8AAAAAAAAAAAAAAAAAAIA/AAAAAAAAAAAAAIA/AAABAAIAAACJUE5HDQoaCgAAAA1JSERSAAAAAgAAAAIIBgAAAHK2DSQAAAAYSURBVHicBcEBAQAACMMgbv/OE0TSTcIDPu0F/n/GVa4AAAAASUVORK5CYII=","byteLength":149}],"bufferViews":[{"buffer":0,"byteOffset":0,"byteLength":36,"target":34962},{"buffer":0,"byteOffset":36,"byteLength":24,"target":34962},{"buffer":0,"byteOffset":60,"byteLength":6,"target":34963},{"buffer":0,"byteOffset":68,"byteLength":81}],"accessors":[{"bufferView":0,"componentType":5126,"count":3,"type":"VEC3","min":[-0.5,0,0],"max":[0.5,0.5,0]},{"bufferView":1,"componentType":5126,"count":3,"type":"VEC2"},{"bufferView":2,"componentType":5123,"count":3,"type":"SCALAR"}]})";
 const char* kExternalGltf = R"({"asset":{"version":"2.0"},"scene":0,"scenes":[{"nodes":[0]}],"nodes":[{"name":"TexNode","mesh":0}],"meshes":[{"primitives":[{"attributes":{"POSITION":0,"TEXCOORD_0":1},"indices":2,"material":0}]}],"materials":[{"name":"Mat","pbrMetallicRoughness":{"baseColorFactor":[0.5,0.25,1,1],"baseColorTexture":{"index":0}}}],"textures":[{"source":0}],"images":[{"uri":"checker.png"}],"buffers":[{"uri":"data:application/octet-stream;base64,AAAAvwAAAAAAAAAAAAAAPwAAAAAAAAAAAAAAAAAAAD8AAAAAAAAAAAAAAAAAAIA/AAAAAAAAAAAAAIA/AAABAAIAAACJUE5HDQoaCgAAAA1JSERSAAAAAgAAAAIIBgAAAHK2DSQAAAAYSURBVHicBcEBAQAACMMgbv/OE0TSTcIDPu0F/n/GVa4AAAAASUVORK5CYII=","byteLength":149}],"bufferViews":[{"buffer":0,"byteOffset":0,"byteLength":36,"target":34962},{"buffer":0,"byteOffset":36,"byteLength":24,"target":34962},{"buffer":0,"byteOffset":60,"byteLength":6,"target":34963},{"buffer":0,"byteOffset":68,"byteLength":81}],"accessors":[{"bufferView":0,"componentType":5126,"count":3,"type":"VEC3","min":[-0.5,0,0],"max":[0.5,0.5,0]},{"bufferView":1,"componentType":5126,"count":3,"type":"VEC2"},{"bufferView":2,"componentType":5123,"count":3,"type":"SCALAR"}]})";
 {
  const auto tex_project = std::filesystem::temp_directory_path()/"roe-model-texture-test";
  std::filesystem::remove_all(tex_project, cleanup_ec);
  std::filesystem::create_directories(tex_project/"Assets");
  { std::ofstream f(tex_project/"Assets"/"embedded.gltf"); f<<kEmbeddedGltf; }
  { std::ofstream f(tex_project/"Assets"/"external.gltf"); f<<kExternalGltf; }
  const std::uint8_t checker_png[] = {137,80,78,71,13,10,26,10,0,0,0,13,73,72,68,82,0,0,0,2,0,0,0,2,8,6,0,0,0,114,182,13,36,0,0,0,24,73,68,65,84,120,156,5,193,1,1,0,0,8,195,32,110,255,206,19,68,210,77,194,3,62,237,5,254,127,198,85,174,0,0,0,0,73,69,78,68,174,66,96,130};
  { std::ofstream f(tex_project/"Assets"/"checker.png", std::ios::binary);
     f.write(reinterpret_cast<const char*>(checker_png), sizeof(checker_png)); }
  roe::ModelAsset embedded_asset;
  auto embedded_import = roe::ImportModel((tex_project/"Assets"/"embedded.gltf").string(), embedded_asset);
  require(embedded_import.success, "glTF with embedded PNG imports");
  require(embedded_import.texture_count==1 && embedded_asset.textures.size()==1,
          "embedded texture is carried in the asset");
  require(embedded_asset.materials[0].embedded_texture_index==0,
          "material points at the embedded texture");
  require(embedded_asset.materials[0].metallic==0.9f &&
          embedded_asset.materials[0].roughness==0.35f,
          "glTF metallic/roughness factors are retained by the importer");
  { // Out-of-range PBR factors in the file are clamped to [0, 1] on import.
   std::string pbr_gltf = kExternalGltf;
   const std::string anchor = "\"baseColorFactor\":[0.5,0.25,1,1]";
   pbr_gltf.replace(pbr_gltf.find(anchor), anchor.size(),
                    anchor + ",\"metallicFactor\":2.5,\"roughnessFactor\":-0.5");
   { std::ofstream f(tex_project/"Assets"/"pbr.gltf"); f<<pbr_gltf; }
   roe::ModelAsset pbr_asset;
   require(roe::ImportModel((tex_project/"Assets"/"pbr.gltf").string(), pbr_asset).success,
           "glTF with out-of-range PBR factors imports");
   require(pbr_asset.materials[0].metallic==1.0f &&
           pbr_asset.materials[0].roughness==0.0f,
           "metallic/roughness factors are clamped to [0, 1]");
  }
  require(embedded_asset.textures[0].bytes.size()>8 &&
          embedded_asset.textures[0].bytes[0]==137 &&
          embedded_asset.textures[0].bytes[1]=='P',
          "embedded texture bytes are the PNG image");
  roe::Scene embedded_scene;
  auto embedded_instance = roe::InstantiateModelFromSource(
      embedded_scene, tex_project.string(), "Assets/embedded.gltf", "Embedded");
  require(embedded_instance.success, "embedded-texture model instantiates");
  auto* embedded_material =
      embedded_instance.instance.mesh_entities[0].GetComponent<roe::Material>();
  require(embedded_material && embedded_material->base_color[0]==0.5f &&
          embedded_material->base_color[1]==0.25f,
          "mesh entity carries the model base color");
  require(embedded_material &&
          embedded_material->roughness>0.34f &&
          embedded_material->roughness<0.36f,
          "mesh entity carries the model roughness for PBR");
  roe::Scene external_scene;
  auto external_instance = roe::InstantiateModelFromSource(
      external_scene, tex_project.string(), "Assets/external.gltf", "External");
  require(external_instance.success, "glTF with bundled PNG instantiates");
  auto* external_material =
      external_instance.instance.mesh_entities[0].GetComponent<roe::Material>();
  require(external_material &&
          external_material->base_color_texture=="Assets/checker.png",
          "bundled texture resolves to a portable Assets reference");
  std::string reference;
  require(roe::ResolveModelTextureReference("Assets/sub/model.gltf", "../checker.png", reference) &&
          reference=="Assets/checker.png", "texture in parent Assets folder resolves");
  require(!roe::ResolveModelTextureReference("Assets/model.gltf", "../evil.png", reference),
          "texture escaping Assets is rejected");
  require(!roe::ResolveModelTextureReference("Assets/model.gltf", "sub/../../evil.png", reference),
          "texture escaping via subfolder is rejected");
  require(!roe::ResolveModelTextureReference("Assets/model.gltf", "/abs/evil.png", reference),
          "absolute texture path is rejected");
  require(!roe::ResolveModelTextureReference("Assets/model.gltf", "https://x/evil.png", reference),
          "URL texture is rejected");
  std::filesystem::remove_all(tex_project, cleanup_ec);
 }
 std::cout<<"Asset importer tests passed.\n";
}
