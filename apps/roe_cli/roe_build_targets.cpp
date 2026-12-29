#include "roe_build_targets.h"
#include <algorithm>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <system_error>
namespace roe::cli {
namespace {
namespace fs = std::filesystem;
std::string Lower(std::string s){std::transform(s.begin(),s.end(),s.begin(),[](unsigned char c){return static_cast<char>(std::tolower(c));});return s;}
std::string JsonEsc(const std::string& s){std::string o;for(char c:s){if(c=='"'||c=='\\')o+='\\';if(static_cast<unsigned char>(c)>=0x20)o+=c;}return o;}
std::string Ident(std::string s){for(char&c:s)if(!std::isalnum(static_cast<unsigned char>(c)))c='_';if(s.empty()||std::isdigit(static_cast<unsigned char>(s[0])))s="Game"+s;return s;}
bool Write(const fs::path& p,const std::string& body,std::string& error){
 std::error_code ec; fs::create_directories(p.parent_path(),ec);
 if(ec){error="cannot create "+p.parent_path().string();return false;}
 std::ofstream out(p,std::ios::binary); if(!out){error="cannot write "+p.string();return false;}
 out<<body; if(!out){error="cannot write "+p.string();return false;} return true;
}
std::string ProjectName(const fs::path& project){
 for(const char* f:{"project.roe","project.roe.json"}){
  std::ifstream in(project/f); if(!in)continue;
  std::string all((std::istreambuf_iterator<char>(in)),std::istreambuf_iterator<char>());
  auto pos=all.find("\"name\""); if(pos==std::string::npos)continue;
  pos=all.find('"',all.find(':',pos)); if(pos==std::string::npos)continue;
  auto end=all.find('"',pos+1); if(end!=std::string::npos&&end>pos+1)return all.substr(pos+1,end-pos-1);
 }
 auto n=project.filename().string(); return n.empty()?"MyGame":n;
}
bool CopyProject(const fs::path& project,const fs::path& dest,std::string& error){
 std::error_code ec; fs::create_directories(dest,ec);
 for(const char* d:{"Assets","Scenes","Scripts"}){
  if(!fs::is_directory(project/d,ec))continue;
  fs::copy(project/d,dest/d,fs::copy_options::recursive|fs::copy_options::overwrite_existing,ec);
  if(ec){error="cannot copy "+std::string(d)+": "+ec.message();return false;}
 }
 for(const char* f:{"project.roe","project.roe.json"}){
  if(fs::is_regular_file(project/f,ec)){fs::copy_file(project/f,dest/f,fs::copy_options::overwrite_existing,ec);
   if(ec){error="cannot copy "+std::string(f);return false;}}
 }
 return true;
}
std::string Manifest(BuildTarget t,const std::string& name){
 return "{\n  \"format\": \"roe-build-manifest\",\n  \"version\": 1,\n  \"game\": \""+JsonEsc(name)+
        "\",\n  \"target\": \""+BuildTargetName(t)+"\",\n  \"status\": \""+BuildTargetStatus(t)+
        "\",\n  \"note\": \"Generated build tree. Status is honest: skeleton/generate-only targets do not produce a finished app yet.\"\n}\n";
}
std::string DesktopPlan(BuildTarget t,const std::string& name){
 std::string os=t==BuildTarget::Linux?"Linux":t==BuildTarget::Windows?"Windows":"macOS";
 return "# "+name+" for "+os+"\n\nBuild the engine and CLI on "+os+", then run the game:\n\n"
  "```sh\ncmake -S <engine> -B build -DCMAKE_BUILD_TYPE=Release -DROE_ENABLE_VULKAN=ON\n"
  "cmake --build build --target roe roe_native_viewport\n"
  "./build/roe check Scenes/Main.rsc --project .\n```\n\n"
  "Status: "+BuildTargetStatus(t)+". On-screen display on real "+os+" hardware is not proven by a build alone.\n";
}
bool Android(const fs::path& root,const std::string& name,std::string& e){
 std::string id=Ident(name);
 if(!Write(root/"settings.gradle","rootProject.name = \""+id+"\"\ninclude ':app'\n",e))return false;
 if(!Write(root/"build.gradle","// ROE Android skeleton. Native engine lib is built with the NDK CMake toolchain;\n// APK packaging/signing is not finished yet.\nplugins { id 'com.android.application' version '8.5.2' apply false }\n",e))return false;
 if(!Write(root/"app/build.gradle",
   "plugins { id 'com.android.application' }\nandroid {\n namespace 'com.roe."+Lower(id)+"'\n compileSdk 34\n"
   " defaultConfig { applicationId 'com.roe."+Lower(id)+"' minSdk 26 targetSdk 34 }\n"
   " externalNativeBuild { cmake { path 'src/main/cpp/CMakeLists.txt' } }\n}\n",e))return false;
 if(!Write(root/"app/src/main/AndroidManifest.xml",
   "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n<manifest xmlns:android=\"http://schemas.android.com/apk/res/android\">\n"
   " <application android:label=\""+JsonEsc(name)+"\">\n  <activity android:name=\".MainActivity\" android:exported=\"true\">\n"
   "   <intent-filter><action android:name=\"android.intent.action.MAIN\"/>"
   "   <category android:name=\"android.intent.category.LAUNCHER\"/></intent-filter>\n  </activity>\n </application>\n</manifest>\n",e))return false;
 if(!Write(root/("app/src/main/java/com/roe/"+Lower(id)+"/MainActivity.kt"),
   "package com.roe."+Lower(id)+"\nimport android.app.Activity\nimport android.os.Bundle\n"
   "class MainActivity : Activity() {\n companion object { init { System.loadLibrary(\"roe_game\") } }\n"
   " override fun onCreate(savedInstanceState: Bundle?) { super.onCreate(savedInstanceState) }\n}\n",e))return false;
 if(!Write(root/"app/src/main/cpp/CMakeLists.txt",
   "cmake_minimum_required(VERSION 3.20)\nproject(roe_game CXX)\nset(CMAKE_CXX_STANDARD 20)\n"
   "# Set ROE_ENGINE_DIR to the Real Omni Engine checkout.\n"
   "if(NOT DEFINED ROE_ENGINE_DIR)\n message(FATAL_ERROR \"Set ROE_ENGINE_DIR to the ROE checkout\")\nendif()\n"
   "set(ROE_ENABLE_VULKAN OFF CACHE BOOL \"\" FORCE)\nset(ROE_ENABLE_ASSIMP OFF CACHE BOOL \"\" FORCE)\n"
   "set(ROE_ENABLE_NATIVE_VIEWPORT OFF CACHE BOOL \"\" FORCE)\nset(BUILD_TESTING OFF CACHE BOOL \"\" FORCE)\n"
   "add_subdirectory(${ROE_ENGINE_DIR} roe-engine)\nadd_library(roe_game SHARED native_main.cpp)\n"
   "target_link_libraries(roe_game PRIVATE ROE::Core ROE::Scene ROE::Physics ROE::Audio ROE::Scripting)\n",e))return false;
 if(!Write(root/"app/src/main/cpp/native_main.cpp",
   "// Android entry skeleton: engine libs link, game loop/screen not wired yet.\n"
   "#include \"roe_api.h\"\nextern \"C\" int RoeGameEntry() { return 0; }\n",e))return false;
 return Write(root/"README.md","# "+name+" for Android\n\nSkeleton only: Gradle + manifest + JNI CMake are generated, "
   "the native engine libraries cross-compile with the NDK, but a finished signed APK is not produced yet.\n\n"
   "```sh\ncmake -S app/src/main/cpp -B build-android -DROE_ENGINE_DIR=<engine> \\\n"
   "  -DCMAKE_TOOLCHAIN_FILE=$ANDROID_NDK_HOME/build/cmake/android.toolchain.cmake \\\n"
   "  -DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=android-26\ncmake --build build-android\n```\n",e);
}
bool Web(const fs::path& root,const std::string& name,std::string& e){
 if(!Write(root/"index.html",
   "<!doctype html><meta charset=\"utf-8\"><title>"+JsonEsc(name)+"</title>\n"
   "<canvas id=\"canvas\" width=\"960\" height=\"540\"></canvas>\n"
   "<p>ROE Web skeleton: engine core compiles to WebAssembly; rendering/input are not wired yet.</p>\n"
   "<script src=\"roe_game.js\"></script>\n",e))return false;
 if(!Write(root/"CMakeLists.txt",
   "cmake_minimum_required(VERSION 3.20)\nproject(roe_game CXX)\nset(CMAKE_CXX_STANDARD 20)\n"
   "if(NOT DEFINED ROE_ENGINE_DIR)\n message(FATAL_ERROR \"Set ROE_ENGINE_DIR to the ROE checkout\")\nendif()\n"
   "set(ROE_ENABLE_VULKAN OFF CACHE BOOL \"\" FORCE)\nset(ROE_ENABLE_ASSIMP OFF CACHE BOOL \"\" FORCE)\n"
   "set(ROE_ENABLE_NATIVE_VIEWPORT OFF CACHE BOOL \"\" FORCE)\nset(BUILD_TESTING OFF CACHE BOOL \"\" FORCE)\n"
   "add_subdirectory(${ROE_ENGINE_DIR} roe-engine)\nadd_executable(roe_game web_main.cpp)\n"
   "target_link_libraries(roe_game PRIVATE ROE::Core ROE::Scene ROE::Physics ROE::Scripting)\n",e))return false;
 if(!Write(root/"web_main.cpp","// Web entry skeleton: core links as WASM, canvas rendering not wired yet.\n#include \"roe_api.h\"\nint main(){return 0;}\n",e))return false;
 return Write(root/"README.md","# "+name+" for Web\n\nSkeleton only.\n\n```sh\nemcmake cmake -S . -B build-web -DROE_ENGINE_DIR=<engine>\n"
   "cmake --build build-web\n```\n",e);
}
bool Apple(const fs::path& root,const std::string& name,bool pad,std::string& e){
 std::string id=Ident(name); std::string device=pad?"iPad":"iPhone";
 std::string family=pad?"2":"1";
 if(!Write(root/(id+".xcodeproj/project.pbxproj"),
   "// !$*UTF8*$!\n{\n archiveVersion = 1;\n objectVersion = 56;\n objects = {\n"
   "  ROE000000000000000000001 /* "+id+".app */ = {isa = PBXFileReference; explicitFileType = wrapper.application; path = "+id+".app; sourceTree = BUILT_PRODUCTS_DIR; };\n"
   "  ROE000000000000000000002 /* App.swift */ = {isa = PBXFileReference; lastKnownFileType = sourcecode.swift; path = App.swift; sourceTree = \"<group>\"; };\n"
   "  ROE000000000000000000003 = {isa = PBXGroup; children = (ROE000000000000000000002); path = "+id+"; sourceTree = \"<group>\"; };\n"
   "  ROE000000000000000000004 /* "+id+" */ = {isa = PBXNativeTarget; name = "+id+"; productName = "+id+"; productReference = ROE000000000000000000001; productType = \"com.apple.product-type.application\"; buildConfigurationList = ROE000000000000000000006; buildPhases = (); };\n"
   "  ROE000000000000000000005 = {isa = PBXProject; attributes = {LastUpgradeCheck = 1500;}; buildConfigurationList = ROE000000000000000000007; mainGroup = ROE000000000000000000003; targets = (ROE000000000000000000004); };\n"
   "  ROE000000000000000000006 = {isa = XCConfigurationList; buildConfigurations = (ROE000000000000000000008); defaultConfigurationName = Release; };\n"
   "  ROE000000000000000000007 = {isa = XCConfigurationList; buildConfigurations = (ROE000000000000000000009); defaultConfigurationName = Release; };\n"
   "  ROE000000000000000000008 = {isa = XCBuildConfiguration; name = Release; buildSettings = {PRODUCT_BUNDLE_IDENTIFIER = com.roe."+Lower(id)+"; TARGETED_DEVICE_FAMILY = \""+family+"\"; IPHONEOS_DEPLOYMENT_TARGET = 16.0; SWIFT_VERSION = 5.0; INFOPLIST_FILE = "+id+"/Info.plist; }; };\n"
   "  ROE000000000000000000009 = {isa = XCBuildConfiguration; name = Release; buildSettings = {IPHONEOS_DEPLOYMENT_TARGET = 16.0; }; };\n"
   " };\n rootObject = ROE000000000000000000005;\n}\n",e))return false;
 if(!Write(root/id/"App.swift","import SwiftUI\n@main struct "+id+"App: App {\n var body: some Scene { WindowGroup { Text(\""+JsonEsc(name)+"\") } }\n}\n",e))return false;
 if(!Write(root/id/"Info.plist","<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<plist version=\"1.0\"><dict>\n"
   "<key>CFBundleName</key><string>"+JsonEsc(name)+"</string>\n<key>CFBundleIdentifier</key><string>com.roe."+Lower(id)+"</string>\n"
   "</dict></plist>\n",e))return false;
 return Write(root/"README.md","# "+name+" for "+device+"\n\nGenerate-only: open "+id+".xcodeproj in Xcode on a Mac, "
   "set your signing team, and build there. ROE does not sign or ship "+device+" apps, and Metal rendering is not wired yet.\n",e);
}
} // namespace
bool ParseBuildTarget(const std::string& name,BuildTarget& out){
 std::string n=Lower(name);
 if(n=="linux")out=BuildTarget::Linux;
 else if(n=="windows"||n=="win")out=BuildTarget::Windows;
 else if(n=="mac"||n=="macos"||n=="osx")out=BuildTarget::Mac;
 else if(n=="android")out=BuildTarget::Android;
 else if(n=="web"||n=="wasm")out=BuildTarget::Web;
 else if(n=="iphone"||n=="ios")out=BuildTarget::IPhone;
 else if(n=="ipad")out=BuildTarget::IPad;
 else return false;
 return true;
}
const char* BuildTargetName(BuildTarget t) noexcept{
 switch(t){case BuildTarget::Linux:return "linux";case BuildTarget::Windows:return "windows";
 case BuildTarget::Mac:return "mac";case BuildTarget::Android:return "android";
 case BuildTarget::Web:return "web";case BuildTarget::IPhone:return "iphone";case BuildTarget::IPad:return "ipad";}
 return "linux";
}
const char* BuildTargetStatus(BuildTarget t) noexcept{
 switch(t){case BuildTarget::Linux:return "verified-in-ci";
 case BuildTarget::Windows:case BuildTarget::Mac:return "ci-matrix";
 case BuildTarget::Android:case BuildTarget::Web:return "skeleton";
 case BuildTarget::IPhone:case BuildTarget::IPad:return "generate-only";}
 return "skeleton";
}
std::vector<std::string> BuildTargetNames(){return {"linux","windows","mac","android","web","iphone","ipad"};}
bool GenerateBuildTarget(BuildTarget t,const std::string& project_dir,const std::string& out_dir,
                         std::string& error,std::string& summary){
 fs::path project(project_dir); std::error_code ec;
 if(!fs::is_directory(project,ec)){error="project directory not found: "+project_dir;return false;}
 if(!fs::is_regular_file(project/"project.roe",ec)&&!fs::is_regular_file(project/"project.roe.json",ec)){
  error="no project.roe in "+project_dir;return false;}
 std::string name=ProjectName(project);
 fs::path root=fs::path(out_dir)/BuildTargetName(t);
 if(!CopyProject(project,root/"game",error))return false;
 bool ok=true;
 switch(t){
  case BuildTarget::Linux:case BuildTarget::Windows:case BuildTarget::Mac:
   ok=Write(root/"README.md",DesktopPlan(t,name),error);break;
  case BuildTarget::Android:ok=Android(root,name,error);break;
  case BuildTarget::Web:ok=Web(root,name,error);break;
  case BuildTarget::IPhone:ok=Apple(root,name,false,error);break;
  case BuildTarget::IPad:ok=Apple(root,name,true,error);break;
 }
 if(!ok)return false;
 if(!Write(root/"roe-build-manifest.json",Manifest(t,name),error))return false;
 summary=std::string(BuildTargetName(t))+" ("+BuildTargetStatus(t)+") -> "+root.string();
 return true;
}
} // namespace roe::cli
