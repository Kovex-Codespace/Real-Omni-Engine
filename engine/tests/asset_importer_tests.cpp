#include "roe_asset_importer.h"
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
void require(bool v,const char* m){if(!v){std::cerr<<"FAILED: "<<m<<'\n';std::abort();}}
int main(){
 roe::ModelAsset asset;auto missing=roe::ImportModel("this-file-does-not-exist.glb",asset);require(!missing.success,"missing file rejected");
 auto unsupported=roe::ImportModel("unsupported.obj",asset);require(!unsupported.success&&unsupported.error.find("Unsupported")!=std::string::npos,"unsupported format rejected");
 auto path=std::filesystem::temp_directory_path()/"roe-minimal-scene.gltf";
 {std::ofstream f(path);f<<R"({"asset":{"version":"2.0","generator":"ROE test"},"scene":0,"scenes":[{"nodes":[0]}],"nodes":[{"name":"EmptyRoot"}]})";}
 auto imported=roe::ImportModel(path.string(),asset);std::error_code ec;std::filesystem::remove(path,ec);
 require(imported.success,"minimal glTF scene imported");require(imported.node_count==1,"node hierarchy imported");require(asset.meshes.empty(),"empty scene remains empty");
 std::cout<<"Asset importer tests passed.\n";
}
