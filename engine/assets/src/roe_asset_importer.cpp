#include "roe_asset_importer.h"
#include <assimp/Importer.hpp>
#include <assimp/material.h>
#include <assimp/postprocess.h>
#include <assimp/scene.h>
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <filesystem>
namespace roe { namespace {
bool finite(float v) noexcept{return std::isfinite(v);}
Mat4 convert_matrix(const aiMatrix4x4& s) noexcept {
 Mat4 o{};o.values[0]=s.a1;o.values[4]=s.a2;o.values[8]=s.a3;o.values[12]=s.a4;
 o.values[1]=s.b1;o.values[5]=s.b2;o.values[9]=s.b3;o.values[13]=s.b4;
 o.values[2]=s.c1;o.values[6]=s.c2;o.values[10]=s.c3;o.values[14]=s.c4;
 o.values[3]=s.d1;o.values[7]=s.d2;o.values[11]=s.d3;o.values[15]=s.d4;return o;
}
std::string texture_path(const aiMaterial* m){aiString p;if(m->GetTexture(aiTextureType_BASE_COLOR,0,&p)==AI_SUCCESS||m->GetTexture(aiTextureType_DIFFUSE,0,&p)==AI_SUCCESS)return p.C_Str();return {};}
void read_node(const aiNode* s,std::int32_t parent,const std::vector<std::uint32_t>& remap,std::vector<ModelNode>& out){
 auto index=static_cast<std::int32_t>(out.size());ModelNode n;n.name=s->mName.C_Str();n.local_transform=convert_matrix(s->mTransformation);n.parent=parent;
 for(unsigned i=0;i<s->mNumMeshes;++i){const auto old_index=s->mMeshes[i];if(old_index<remap.size()&&remap[old_index]!=UINT32_MAX)n.mesh_indices.push_back(remap[old_index]);}
 out.push_back(std::move(n));
 for(unsigned i=0;i<s->mNumChildren;++i)read_node(s->mChildren[i],index,remap,out);
}
}
bool MeshData::IsValid() const noexcept {
 if(vertices.empty()||indices.empty()||indices.size()%3)return false;
 for(const auto& v:vertices)if(!finite(v.position.x)||!finite(v.position.y)||!finite(v.position.z)||!finite(v.normal.x)||!finite(v.normal.y)||!finite(v.normal.z)||!finite(v.uv_x)||!finite(v.uv_y))return false;
 return std::all_of(indices.begin(),indices.end(),[this](auto i){return i<vertices.size();});
}
void ModelAsset::Clear() noexcept{source_path.clear();meshes.clear();materials.clear();textures.clear();nodes.clear();}
bool ModelAsset::IsValid() const noexcept {
 if(nodes.empty()||materials.empty())return false;
 for(const auto& m:meshes)if(!m.IsValid()||m.material_index>=materials.size())return false;
 for(const auto& m:materials)if(m.embedded_texture_index<-1||m.embedded_texture_index>=static_cast<std::int32_t>(textures.size()))return false;
 for(const auto& t:textures){if(t.bytes.empty())return false;if(t.IsRawRgba()&&t.bytes.size()!=static_cast<std::size_t>(t.width)*t.height*4)return false;}
 for(std::size_t i=0;i<nodes.size();++i){const auto& n=nodes[i];if(n.parent < -1 || n.parent >= static_cast<std::int32_t>(i))return false;for(auto index:n.mesh_indices)if(index>=meshes.size())return false;}
 return true;
}
ImportResult ImportModel(const std::string& path,ModelAsset& output,const ImportOptions& options){
 ImportResult r;output.Clear();if(path.empty()){r.error="No model path was provided.";return r;}
 std::error_code ec;const std::filesystem::path source(path);
 auto ext=source.extension().string();std::transform(ext.begin(),ext.end(),ext.begin(),[](unsigned char c){return static_cast<char>(std::tolower(c));});
 if(ext!=".gltf"&&ext!=".glb"&&ext!=".fbx"){r.error="Unsupported model format. Supported formats: .gltf, .glb, .fbx.";return r;}
 if(!std::filesystem::is_regular_file(source,ec)||ec){r.error="The model file does not exist or cannot be accessed: "+path;return r;}
 unsigned flags=aiProcess_ValidateDataStructure|aiProcess_SortByPType|aiProcess_ImproveCacheLocality;
 if(options.triangulate)flags|=aiProcess_Triangulate;if(options.generate_normals)flags|=aiProcess_GenSmoothNormals;
 if(options.join_identical_vertices)flags|=aiProcess_JoinIdenticalVertices;if(options.flip_uvs)flags|=aiProcess_FlipUVs;
 Assimp::Importer importer;const aiScene* scene=importer.ReadFile(path,flags);
 if(!scene||!scene->mRootNode||(scene->mFlags&AI_SCENE_FLAGS_INCOMPLETE)){r.error=importer.GetErrorString();if(r.error.empty())r.error="The importer returned an incomplete scene.";return r;}
 output.source_path=source.lexically_normal().string();
 // Embedded images (glTF/GLB bufferView images, FBX embedded media). Assimp
 // references them from materials as "*<index>".
 output.textures.reserve(scene->mNumTextures);
 for(unsigned i=0;i<scene->mNumTextures;++i){
  const aiTexture* st=scene->mTextures[i];ModelTexture t;
  if(st->mFilename.length)t.name=st->mFilename.C_Str();
  if(st->mHeight==0){
   // Compressed image bytes (PNG/JPEG/...), mWidth is the byte count.
   t.format_hint=st->achFormatHint;
   const auto* bytes=reinterpret_cast<const std::uint8_t*>(st->pcData);
   if(bytes&&st->mWidth>0)t.bytes.assign(bytes,bytes+st->mWidth);
  }else{
   // Raw texels in BGRA order; store as RGBA ready for GPU upload.
   t.width=st->mWidth;t.height=st->mHeight;
   t.bytes.resize(static_cast<std::size_t>(t.width)*t.height*4);
   for(std::size_t px=0;px<static_cast<std::size_t>(t.width)*t.height;++px){
    t.bytes[px*4+0]=st->pcData[px].r;t.bytes[px*4+1]=st->pcData[px].g;
    t.bytes[px*4+2]=st->pcData[px].b;t.bytes[px*4+3]=st->pcData[px].a;
   }
  }
  output.textures.push_back(std::move(t));
 }
 output.materials.reserve(std::max(1u,scene->mNumMaterials));
 for(unsigned i=0;i<scene->mNumMaterials;++i){
  const aiMaterial* sm=scene->mMaterials[i];ModelMaterial m;aiString name;if(sm->Get(AI_MATKEY_NAME,name)==AI_SUCCESS)m.name=name.C_Str();
  aiColor4D color;if(aiGetMaterialColor(sm,AI_MATKEY_BASE_COLOR,&color)!=AI_SUCCESS&&aiGetMaterialColor(sm,AI_MATKEY_COLOR_DIFFUSE,&color)!=AI_SUCCESS)color=aiColor4D(1,1,1,1);
  m.base_color[0]=color.r;m.base_color[1]=color.g;m.base_color[2]=color.b;m.base_color[3]=color.a;
  sm->Get(AI_MATKEY_METALLIC_FACTOR,m.metallic);sm->Get(AI_MATKEY_ROUGHNESS_FACTOR,m.roughness);const std::string tex_ref=texture_path(sm);
  if(tex_ref.size()>=2&&tex_ref[0]=='*'){
   // Embedded texture reference "*<index>".
   char* end=nullptr;const long index=std::strtol(tex_ref.c_str()+1,&end,10);
   if(end&&*end=='\0'&&index>=0&&index<static_cast<long>(output.textures.size()))
    m.embedded_texture_index=static_cast<std::int32_t>(index);
  }else{
   m.base_color_texture=tex_ref;
  }
  output.materials.push_back(std::move(m));
 }
 if(output.materials.empty())output.materials.emplace_back();
 output.meshes.reserve(scene->mNumMeshes);
 std::vector<std::uint32_t> mesh_remap(scene->mNumMeshes,UINT32_MAX);
 for(unsigned i=0;i<scene->mNumMeshes;++i){
  const aiMesh* sm=scene->mMeshes[i];if(!(sm->mPrimitiveTypes&aiPrimitiveType_TRIANGLE))continue;
  MeshData m;m.name=sm->mName.C_Str();m.material_index=std::min(sm->mMaterialIndex,static_cast<unsigned>(output.materials.size()-1));m.vertices.reserve(sm->mNumVertices);
  for(unsigned v=0;v<sm->mNumVertices;++v){const auto& p=sm->mVertices[v];ImportedVertex x;x.position={p.x,p.y,p.z};
   if(sm->HasNormals()){const auto& n=sm->mNormals[v];x.normal={n.x,n.y,n.z};}
   if(sm->HasTextureCoords(0)){x.uv_x=sm->mTextureCoords[0][v].x;x.uv_y=sm->mTextureCoords[0][v].y;}m.vertices.push_back(x);}
  for(unsigned f=0;f<sm->mNumFaces;++f){const aiFace& face=sm->mFaces[f];if(face.mNumIndices==3)m.indices.insert(m.indices.end(),face.mIndices,face.mIndices+3);}
  if(m.IsValid()){mesh_remap[i]=static_cast<std::uint32_t>(output.meshes.size());output.meshes.push_back(std::move(m));}
 }
 read_node(scene->mRootNode,-1,mesh_remap,output.nodes);r.mesh_count=static_cast<std::uint32_t>(output.meshes.size());r.material_count=static_cast<std::uint32_t>(output.materials.size());r.node_count=static_cast<std::uint32_t>(output.nodes.size());r.texture_count=static_cast<std::uint32_t>(output.textures.size());
 r.success=output.IsValid();if(!r.success){output.Clear();r.error="The file loaded, but it contained no valid triangle meshes.";}return r;
}
} // namespace roe
