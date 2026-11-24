#include "roe_asset_importer.h"
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
void require(bool v,const char* m){if(!v){std::cerr<<"FAILED: "<<m<<'\n';std::abort();}}
int main(){
 roe::ModelAsset asset;
 auto missing=roe::ImportModel("this-file-does-not-exist.glb",asset);require(!missing.success,"missing file rejected");
 auto unsupported=roe::ImportModel("unsupported.obj",asset);require(!unsupported.success&&unsupported.error.find("Unsupported")!=std::string::npos,"unsupported format rejected");
 auto path=std::filesystem::temp_directory_path()/"roe-triangle-import-test.gltf";
 {
  std::ofstream f(path);
  f<<R"({"asset":{"version":"2.0","generator":"ROE test"},"scene":0,"scenes":[{"nodes":[0]}],"nodes":[{"name":"TriangleNode","mesh":0}],"meshes":[{"primitives":[{"attributes":{"POSITION":0},"indices":1}]}],"buffers":[{"uri":"data:application/octet-stream;base64,AAAAvwAAAAAAAAAAAAAAPwAAAAAAAAAAAAAAAAAAAD8AAAAAAAABAAIA","byteLength":42}],"bufferViews":[{"buffer":0,"byteOffset":0,"byteLength":36,"target":34962},{"buffer":0,"byteOffset":36,"byteLength":6,"target":34963}],"accessors":[{"bufferView":0,"componentType":5126,"count":3,"type":"VEC3","min":[-0.5,0,0],"max":[0.5,0.5,0]},{"bufferView":1,"componentType":5123,"count":3,"type":"SCALAR"}]})";
 }
 auto imported=roe::ImportModel(path.string(),asset);std::error_code ec;std::filesystem::remove(path,ec);
 require(imported.success,"triangle glTF imported");
 require(imported.mesh_count==1&&imported.node_count==1,"mesh and node hierarchy imported");
 require(asset.meshes[0].vertices.size()==3&&asset.meshes[0].indices.size()==3,"vertex and index buffers populated");
 require(asset.IsValid(),"imported asset validates");
 std::cout<<"Asset importer tests passed.\n";
}
