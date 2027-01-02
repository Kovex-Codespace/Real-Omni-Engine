#include "roe_build_targets.h"
#include "roe_omni.h"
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
std::string ReadAll(const fs::path& p){
 std::ifstream in(p); if(!in)return "";
 return std::string((std::istreambuf_iterator<char>(in)),std::istreambuf_iterator<char>());
}
// Minimal string-field reader for project.roe; the export path only needs
// "name" and "startScene", and a full JSON parser would be dead weight here.
std::string JsonField(const fs::path& project,const std::string& key){
 for(const char* f:{"project.roe","project.roe.json"}){
  std::string all=ReadAll(project/f); if(all.empty())continue;
  auto pos=all.find("\""+key+"\""); if(pos==std::string::npos)continue;
  auto colon=all.find(':',pos); if(colon==std::string::npos)continue;
  pos=all.find('"',colon); if(pos==std::string::npos)continue;
  std::string value;
  for(std::size_t i=pos+1;i<all.size();++i){
   if(all[i]=='\\'&&i+1<all.size()){value+=all[++i];continue;}
   if(all[i]=='"')return value;
   value+=all[i];
  }
 }
 return "";
}
std::string ProjectName(const fs::path& project){
 std::string name=JsonField(project,"name");
 if(!name.empty())return name;
 auto n=project.filename().string(); return n.empty()?"MyGame":n;
}
// The entry scene every target launches. It must stay inside the project:
// an escaping or missing startScene fails the export instead of shipping a
// tree that cannot start.
bool StartScene(const fs::path& project,std::string& scene,std::string& error){
 scene=JsonField(project,"startScene");
 if(scene.empty())scene="Scenes/Main.rsc";
 fs::path rel(scene);
 bool escapes=rel.is_absolute();
 for(const auto& part:rel)if(part=="..")escapes=true;
 if(escapes){error="startScene escapes the project: "+scene;return false;}
 std::error_code ec;
 if(!fs::is_regular_file(project/rel,ec)){
  error="startScene not found: "+scene;return false;}
 scene=rel.generic_string();
 return true;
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
bool CopyTree(const fs::path& from,const fs::path& to,std::string& error){
 std::error_code ec; fs::create_directories(to,ec);
 fs::copy(from,to,fs::copy_options::recursive|fs::copy_options::overwrite_existing,ec);
 if(ec){error="cannot copy "+from.string()+": "+ec.message();return false;}
 return true;
}
std::vector<std::string> GameFiles(const fs::path& game){
 std::vector<std::string> files; std::error_code ec;
 for(const auto& entry:fs::recursive_directory_iterator(game,ec)){
  if(entry.is_regular_file(ec))
   files.push_back(fs::relative(entry.path(),game,ec).generic_string());
 }
 std::sort(files.begin(),files.end());
 return files;
}
const char* Renderer(BuildTarget t) noexcept{
 switch(t){
  case BuildTarget::Linux:case BuildTarget::Windows:return "vulkan";
  case BuildTarget::Mac:case BuildTarget::IPhone:case BuildTarget::IPad:return "metal";
  case BuildTarget::Android:return "vulkan-planned";
  case BuildTarget::Web:return "webgl2";
 }
 return "none";
}
const char* Architecture(BuildTarget t) noexcept{
 switch(t){
  case BuildTarget::Linux:case BuildTarget::Windows:return "x86_64";
  case BuildTarget::Mac:return "arm64";
  case BuildTarget::Android:case BuildTarget::IPhone:case BuildTarget::IPad:return "arm64";
  case BuildTarget::Web:return "wasm32";
 }
 return "unknown";
}
std::string Artifact(BuildTarget t,const std::string& name){
 std::string id=Ident(name);
 switch(t){
  case BuildTarget::Windows:return id+".exe";
  case BuildTarget::Mac:case BuildTarget::IPhone:case BuildTarget::IPad:return id+".app";
  case BuildTarget::Android:return id+".apk";
  case BuildTarget::Web:return "index.html";
  case BuildTarget::Linux:return id;
 }
 return id;
}
std::string Manifest(BuildTarget t,const std::string& name,const std::string& scene,
                     const std::vector<std::string>& files){
 std::string out="{\n  \"format\": \"roe-build-manifest\",\n  \"version\": 2,\n  \"game\": \""+JsonEsc(name)+
  "\",\n  \"target\": \""+BuildTargetName(t)+"\",\n  \"status\": \""+BuildTargetStatus(t)+
  "\",\n  \"renderer\": \""+Renderer(t)+"\",\n  \"architecture\": \""+Architecture(t)+
  "\",\n  \"artifact\": \""+JsonEsc(Artifact(t,name))+
  "\",\n  \"entryScene\": \""+JsonEsc(scene)+
  "\",\n  \"tooling\": {\"node\": \"26\"},\n  \"files\": [";
 for(std::size_t i=0;i<files.size();++i){
  if(i)out+=",";
  out+="\n    \""+JsonEsc(files[i])+"\"";
 }
 out+="\n  ],\n  \"note\": \"Generated build tree. Status is honest: skeleton/generate-only targets do not produce a finished app yet.\"\n}\n";
 return out;
}
bool MakeExecutable(const fs::path& p){
 std::error_code ec;
 fs::permissions(p,fs::perms::owner_exec|fs::perms::group_exec|fs::perms::others_exec,
                 fs::perm_options::add,ec);
 return !ec;
}
bool Desktop(const fs::path& root,BuildTarget t,const std::string& name,
             const std::string& scene,std::string& e){
 std::string os=t==BuildTarget::Linux?"Linux":t==BuildTarget::Windows?"Windows":"macOS";
 std::string slug=t==BuildTarget::Linux?"linux":t==BuildTarget::Windows?"windows":"macos";
 std::string vulkan=t==BuildTarget::Mac?"OFF":"ON";
 const bool linux=t==BuildTarget::Linux;
 const bool windows=t==BuildTarget::Windows;
 const bool mac=t==BuildTarget::Mac;
 std::string id=Ident(name);
 std::string pkg=id+"-"+slug+"-"+Architecture(t);
 // Every desktop target is the same finished package shape: the game
 // binary is named after the game, the shared engine core ships beside
 // it and is found without environment variables ($ORIGIN on Linux,
 // @executable_path on macOS, the exe folder on Windows), and a missing
 // renderer/viewport dependency fails configure clearly instead of
 // producing an empty package.
 std::string cmake=
   "cmake_minimum_required(VERSION 3.20)\nproject("+id+"Export CXX)\n"
   "set(CMAKE_CXX_STANDARD 20)\n"
   "# Set ROE_ENGINE_DIR to the Real Omni Engine checkout.\n"
   "if(NOT DEFINED ROE_ENGINE_DIR)\n message(FATAL_ERROR \"Set ROE_ENGINE_DIR to the ROE checkout\")\nendif()\n"
   "set(ROE_ENABLE_VULKAN "+vulkan+" CACHE BOOL \"\" FORCE)\n"
   "set(ROE_ENABLE_NATIVE_VIEWPORT ON CACHE BOOL \"\" FORCE)\n"
   "set(ROE_REQUIRE_NATIVE_VIEWPORT ON CACHE BOOL \"\" FORCE)\n";
 if(!mac)cmake+="set(ROE_REQUIRE_VULKAN ON CACHE BOOL \"\" FORCE)\n";
 cmake+=
   "set(BUILD_TESTING OFF CACHE BOOL \"\" FORCE)\n"
   "add_subdirectory(${ROE_ENGINE_DIR} roe-engine)\n"
   "if(TARGET roe_native_viewport)\n"
   " set_target_properties(roe_native_viewport PROPERTIES\n"
   "  OUTPUT_NAME \""+id+"\"";
 if(linux)cmake+="\n  BUILD_WITH_INSTALL_RPATH TRUE INSTALL_RPATH \"$ORIGIN\"";
 if(mac)cmake+="\n  BUILD_WITH_INSTALL_RPATH TRUE INSTALL_RPATH \"@executable_path\"";
 cmake+=")\n"
   " install(TARGETS roe_native_viewport RUNTIME DESTINATION .)\nendif()\n";
 if(windows)cmake+=
   "if(TARGET roe_core)\n install(TARGETS roe_core RUNTIME DESTINATION .)\nendif()\n";
 else cmake+=
   "if(TARGET roe_core)\n install(TARGETS roe_core LIBRARY DESTINATION .)\nendif()\n";
 cmake+=
   "install(PROGRAMS "+std::string(windows?"run.bat":"run.sh")+" DESTINATION .)\n"
   "install(FILES README.md DESTINATION .)\n"
   "install(DIRECTORY game DESTINATION .)\n"
   "install(FILES roe-build-manifest.json DESTINATION .)\n"
   "set(CPACK_PACKAGE_NAME \""+id+"\")\n"
   "set(CPACK_PACKAGE_FILE_NAME \""+pkg+"\")\n"
   "set(CPACK_GENERATOR \"TGZ;ZIP\")\n"
   "include(CPack)\n";
 if(!Write(root/"CMakeLists.txt",cmake,e))return false;
 if(windows){
  // One launcher for both layouts: the packaged folder (exe beside
  // run.bat) and the generated build tree (exe under build/).
  if(!Write(root/"run.bat",
    "@echo off\r\nsetlocal\r\ncd /d %~dp0\r\n"
    "if exist "+id+".exe (\r\n"
    "  "+id+".exe --scene game\\"+scene+" --project game %*\r\n"
    ") else if exist build\\Release\\"+id+".exe (\r\n"
    "  build\\Release\\"+id+".exe --scene game\\"+scene+" --project game %*\r\n"
    ") else if exist build\\"+id+".exe (\r\n"
    "  build\\"+id+".exe --scene game\\"+scene+" --project game %*\r\n"
    ") else (\r\n"
    "  echo game binary not found: run build.bat ^<engine^> first 1>&2\r\n"
    "  exit /b 1\r\n)\r\n",e))return false;
  if(!Write(root/"build.bat",
    "@echo off\r\nrem Build the Windows package: dist\\ (runnable folder) plus\r\n"
    "rem build\\"+pkg+".tar.gz and .zip.\r\n"
    "setlocal\r\ncd /d %~dp0\r\n"
    "set \"ENGINE_DIR=%~1\"\r\n"
    "if \"%ENGINE_DIR%\"==\"\" set \"ENGINE_DIR=%ROE_ENGINE_DIR%\"\r\n"
    "if \"%ENGINE_DIR%\"==\"\" (\r\n"
    "  echo usage: build.bat ^<Real Omni Engine checkout^> 1>&2\r\n"
    "  exit /b 2\r\n)\r\n"
    "cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DROE_ENGINE_DIR=\"%ENGINE_DIR%\" || exit /b 1\r\n"
    "cmake --build build --config Release --parallel --target roe_native_viewport || exit /b 1\r\n"
    "cmake --install build --config Release --prefix dist || exit /b 1\r\n"
    "cmake --build build --config Release --target package || exit /b 1\r\n"
    "echo runnable folder: dist\\ (start with dist\\run.bat)\r\n"
    "echo packages: build\\"+pkg+".tar.gz / .zip\r\n",e))return false;
 }else{
  // One launcher for both layouts: the packaged folder (binary beside
  // run.sh) and the generated build tree (binary under build/).
  if(!Write(root/"run.sh",
    "#!/bin/sh\nset -eu\ncd \"$(dirname \"$0\")\"\n"
    "if [ -x \"./"+id+"\" ]; then\n"
    " exec \"./"+id+"\" --scene \"game/"+scene+"\" --project game \"$@\"\n"
    "elif [ -x \"./build/"+id+"\" ]; then\n"
    " exec \"./build/"+id+"\" --scene \"game/"+scene+"\" --project game \"$@\"\n"
    "else\n"
    " echo \"game binary not found: run ./build.sh <engine> first\" >&2\n exit 1\nfi\n",e))return false;
  if(!MakeExecutable(root/"run.sh")){e="cannot make run.sh executable";return false;}
  if(!Write(root/"build.sh",
    "#!/bin/sh\n# Build the "+os+" package: dist/ (runnable folder) plus\n"
    "# build/"+pkg+".tar.gz and .zip.\n"
    "set -eu\ncd \"$(dirname \"$0\")\"\n"
    "ENGINE_DIR=\"${1:-${ROE_ENGINE_DIR:-}}\"\n"
    "if [ -z \"$ENGINE_DIR\" ]; then\n"
    " echo \"usage: ./build.sh <Real Omni Engine checkout>\" >&2\n exit 2\nfi\n"
    "cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DROE_ENGINE_DIR=\"$ENGINE_DIR\"\n"
    "cmake --build build --parallel --target roe_native_viewport\n"
    "cmake --install build --prefix dist\n"
    "cmake --build build --target package\n"
    "echo \"runnable folder: dist/ (start with dist/run.sh)\"\n"
    "echo \"packages: build/"+pkg+".tar.gz / .zip\"\n",e))return false;
  if(!MakeExecutable(root/"build.sh")){e="cannot make build.sh executable";return false;}
 }
 std::string needs=linux?
  "a Real Omni Engine checkout, CMake, a C++20 compiler, the Vulkan SDK "
  "with glslc, and the X11 development libraries":
  windows?
  "a Real Omni Engine checkout, CMake, Visual Studio 2022 (C++), and the "
  "Vulkan SDK with glslc":
  "a Real Omni Engine checkout, CMake, and the Xcode command line tools";
 std::string runtime=linux?
  "a Vulkan loader/driver and X11 on the player's machine":
  windows?
  "a Vulkan loader/driver on the player's machine (the engine core DLL "
  "ships beside the exe)":
  "nothing beyond macOS itself (Metal is built in; the engine core "
  "library ships beside the binary)";
 std::string script=windows?"build.bat <engine>":"./build.sh <engine>";
 std::string launcher=windows?"dist\\run.bat":"dist/run.sh";
 std::string extra=mac?
  " The package is unsigned and not notarized: macOS Gatekeeper may "
  "block the first launch until the player allows it, and signing/"
  "notarization needs the developer's own Apple ID.":
  windows?
  " The package is unsigned: Windows SmartScreen may warn on first "
  "launch until the developer signs it with their own certificate.":"";
 return Write(root/"README.md","# "+name+" for "+os+"\n\n"
  "Build the package (needs "+needs+"):\n\n"
  "```sh\n"+script+"\n```\n\n"
  "That produces dist/ (run it with "+launcher+", entry scene: game/"+scene+")\n"
  "and build/"+pkg+".tar.gz / .zip. The packaged folder is\n"
  "self-contained apart from system libraries: "+runtime+". Extra "
  "arguments pass through."+extra+"\n\n"
  "Status: "+BuildTargetStatus(t)+". Renderer: "+Renderer(t)+
  ". On-screen display on real "+os+" hardware is not proven by a build alone.\n",e);
}
bool Android(const fs::path& root,const std::string& name,const std::string& scene,std::string& e){
 std::string id=Ident(name); std::string pkg=Lower(id);
 if(!CopyTree(root/"game",root/"app/src/main/assets/game",e))return false;
 if(!Write(root/"settings.gradle","rootProject.name = \""+id+"\"\ninclude ':app'\n",e))return false;
 if(!Write(root/"gradle.properties","org.gradle.jvmargs=-Xmx2g\nandroid.useAndroidX=true\n",e))return false;
 if(!Write(root/"gradle/wrapper/gradle-wrapper.properties",
   "distributionBase=GRADLE_USER_HOME\ndistributionPath=wrapper/dists\n"
   "distributionUrl=https\\://services.gradle.org/distributions/gradle-8.7-bin.zip\n"
   "networkTimeout=10000\nvalidateDistributionUrl=true\nzipStoreBase=GRADLE_USER_HOME\nzipStorePath=wrapper/dists\n",e))return false;
 if(!Write(root/"local.properties.example","# Copy to local.properties and point at your SDK/NDK.\nsdk.dir=/path/to/Android/sdk\nndk.dir=/path/to/Android/sdk/ndk/26.1.10909125\n",e))return false;
 if(!Write(root/"build.gradle","// ROE Android skeleton. Native engine lib is built with the NDK CMake toolchain;\n// APK packaging/signing is not finished yet.\nplugins { id 'com.android.application' version '8.5.2' apply false }\n",e))return false;
 if(!Write(root/"app/build.gradle",
   "plugins { id 'com.android.application' }\n"
   "// Release signing reads keystore.properties when present; it is never\n"
   "// generated or committed by ROE. Without it the release build is unsigned.\n"
   "def keystoreProps = new Properties()\n"
   "def keystoreFile = rootProject.file('keystore.properties')\n"
   "if (keystoreFile.exists()) { keystoreFile.withInputStream { keystoreProps.load(it) } }\n"
   "android {\n namespace 'com.roe."+pkg+"'\n compileSdk 34\n"
   " defaultConfig { applicationId 'com.roe."+pkg+"' minSdk 26 targetSdk 34 versionCode 1 versionName '0.1.0'\n"
   "  ndk { abiFilters 'arm64-v8a' } }\n"
   " signingConfigs { release {\n"
   "  if (keystoreFile.exists()) {\n"
   "   storeFile file(keystoreProps['storeFile'])\n"
   "   storePassword keystoreProps['storePassword']\n"
   "   keyAlias keystoreProps['keyAlias']\n"
   "   keyPassword keystoreProps['keyPassword']\n  }\n } }\n"
   " buildTypes { release { minifyEnabled false signingConfig signingConfigs.release } }\n"
   " externalNativeBuild { cmake { path 'src/main/cpp/CMakeLists.txt'\n"
   "  arguments \"-DROE_ENGINE_DIR=${System.getenv('ROE_ENGINE_DIR')}\" } }\n}\n",e))return false;
 if(!Write(root/"app/src/main/AndroidManifest.xml",
   "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n<manifest xmlns:android=\"http://schemas.android.com/apk/res/android\">\n"
   " <application android:label=\""+JsonEsc(name)+"\" android:theme=\"@android:style/Theme.NoTitleBar.Fullscreen\">\n"
   "  <activity android:name=\".MainActivity\" android:exported=\"true\"\n"
   "   android:screenOrientation=\"sensorLandscape\"\n"
   "   android:configChanges=\"orientation|screenSize|keyboardHidden\">\n"
   "   <intent-filter><action android:name=\"android.intent.action.MAIN\"/>"
   "   <category android:name=\"android.intent.category.LAUNCHER\"/></intent-filter>\n  </activity>\n </application>\n</manifest>\n",e))return false;
 if(!Write(root/("app/src/main/java/com/roe/"+pkg+"/MainActivity.kt"),
   "package com.roe."+pkg+"\nimport android.app.Activity\nimport android.os.Bundle\n"
   "class MainActivity : Activity() {\n"
   " companion object { init { System.loadLibrary(\"roe_game\") } }\n"
   " external fun nativeStart(entryScene: String): Int\n"
   " override fun onCreate(savedInstanceState: Bundle?) {\n"
   "  super.onCreate(savedInstanceState)\n"
   "  nativeStart(\""+JsonEsc(scene)+"\")\n }\n}\n",e))return false;
 if(!Write(root/"app/src/main/cpp/CMakeLists.txt",
   "cmake_minimum_required(VERSION 3.20)\nproject(roe_game CXX)\nset(CMAKE_CXX_STANDARD 20)\n"
   "# Set ROE_ENGINE_DIR to the Real Omni Engine checkout.\n"
   "if(NOT DEFINED ROE_ENGINE_DIR)\n message(FATAL_ERROR \"Set ROE_ENGINE_DIR to the ROE checkout\")\nendif()\n"
   "set(ROE_ENABLE_VULKAN OFF CACHE BOOL \"\" FORCE)\nset(ROE_ENABLE_ASSIMP OFF CACHE BOOL \"\" FORCE)\n"
   "set(ROE_ENABLE_NATIVE_VIEWPORT OFF CACHE BOOL \"\" FORCE)\nset(BUILD_TESTING OFF CACHE BOOL \"\" FORCE)\n"
   "add_subdirectory(${ROE_ENGINE_DIR} roe-engine)\nadd_library(roe_game SHARED native_main.cpp)\n"
   "target_link_libraries(roe_game PRIVATE ROE::Core ROE::Scene ROE::Physics ROE::Audio ROE::Scripting)\n",e))return false;
 if(!Write(root/"app/src/main/cpp/native_main.cpp",
   "// Android entry skeleton: engine libs link and the game files ship in\n"
   "// assets/game, but the game loop/screen are not wired yet.\n"
   "#include \"roe_api.h\"\n#include <jni.h>\n#include <string>\n"
   "extern \"C\" int RoeGameEntry(const char* entry_scene) {\n"
   " (void)entry_scene; return 0;\n}\n"
   "extern \"C\" JNIEXPORT jint JNICALL\n"
   "Java_com_roe_"+pkg+"_MainActivity_nativeStart(JNIEnv* env, jobject, jstring entry) {\n"
   " const char* text = entry ? env->GetStringUTFChars(entry, nullptr) : nullptr;\n"
   " int result = RoeGameEntry(text ? text : \"\");\n"
   " if (text) env->ReleaseStringUTFChars(entry, text);\n"
   " return result;\n}\n",e))return false;
 if(!Write(root/"build-apk.sh",
   "#!/bin/sh\n# Build a debug APK (Gradle signs it with the local debug key,\n"
   "# so it installs on a device for testing; it is not a store release).\n"
   "# Release signing needs your own keystore.properties - see app/build.gradle.\n"
   "set -eu\ncd \"$(dirname \"$0\")\"\n"
   "ENGINE_DIR=\"${1:-${ROE_ENGINE_DIR:-}}\"\n"
   "if [ -z \"$ENGINE_DIR\" ]; then\n"
   " echo \"usage: ./build-apk.sh <Real Omni Engine checkout>\" >&2\n exit 2\nfi\n"
   "if [ -z \"${ANDROID_HOME:-${ANDROID_SDK_ROOT:-}}\" ] && [ ! -f local.properties ]; then\n"
   " echo \"set ANDROID_HOME or copy local.properties.example to local.properties\" >&2\n exit 2\nfi\n"
   "export ROE_ENGINE_DIR=\"$ENGINE_DIR\"\n"
   "if [ -x ./gradlew ]; then GRADLE=./gradlew;\n"
   "elif command -v gradle >/dev/null 2>&1; then GRADLE=gradle;\n"
   "else echo \"gradle not found: install Gradle 8.7+ or add the wrapper\" >&2\n exit 2\nfi\n"
   "\"$GRADLE\" :app:assembleDebug\n"
   "echo \"debug APK: app/build/outputs/apk/debug/app-debug.apk\"\n",e))return false;
 if(!MakeExecutable(root/"build-apk.sh")){e="cannot make build-apk.sh executable";return false;}
 return Write(root/"README.md","# "+name+" for Android\n\n"
   "Build a debug APK (needs the Android SDK + NDK and Gradle 8.7+):\n\n"
   "```sh\n./build-apk.sh <engine>\n```\n\n"
   "That produces app/build/outputs/apk/debug/app-debug.apk, signed with "
   "Gradle's local debug key so it installs on a device for testing. It is "
   "not a store release: release signing needs your own keystore.properties "
   "(see app/build.gradle), which ROE never generates.\n\n"
   "Honest status: the game files ship under app/src/main/assets/game "
   "(entry scene: "+scene+") and the native engine libraries cross-compile "
   "with the NDK, but the game loop/screen are not wired yet, so the APK "
   "is an installable shell, not a playable game. On-device display is "
   "not proven by a build alone.\n",e);
}
// Web scripts are transpiled to C++ at export time and compiled into
// the wasm player, registered statically for PlaySession. The browser
// never compiles anything; the script that ships is the script that
// runs. Returns the generated source list for the export CMakeLists.
bool TranspileWebScripts(const fs::path& root,std::vector<std::string>& sources,
                         std::string& e){
 std::error_code ec;
 std::vector<fs::path> scripts;
 const fs::path scripts_dir=root/"game"/"Scripts";
 if(fs::is_directory(scripts_dir,ec)){
  for(const auto& entry:fs::recursive_directory_iterator(scripts_dir,ec)){
   if(entry.is_regular_file(ec)&&entry.path().extension()==".omni")
    scripts.push_back(entry.path());
  }
 }
 std::sort(scripts.begin(),scripts.end());
 std::string registry=
  "// Generated by roe build --target web: statically registered\n"
  "// Omni Scripts for the Web player (see roe_play.h).\n"
  "#include \"roe_play.h\"\n";
 for(const fs::path& script:scripts){
  const std::string reference=
   fs::relative(script,root/"game",ec).generic_string();
  std::string stem=reference;
  for(char&c:stem)if(!std::isalnum(static_cast<unsigned char>(c)))c='_';
  const omni::TranspileResult result=
   omni::TranspileOmni(ReadAll(script),reference,stem);
  if(!result.success){
   e="script "+reference+" line "+std::to_string(result.error_line)+
     ": "+result.error;
   return false;
  }
  const std::string generated="generated/"+stem+".cpp";
  if(!Write(root/generated,result.cpp,e))return false;
  sources.push_back(generated);
  registry+="extern \"C\" void RoeOmniRegister_"+stem+
   "(void* host, const char* owner);\n";
  registry+="namespace { const bool kRegister_"+stem+" = [] {\n"
   " roe::RegisterStaticPlayScript(\""+JsonEsc(reference)+"\",\n"
   "  &RoeOmniRegister_"+stem+");\n return true;\n}(); }\n";
 }
 if(!Write(root/"generated/roe_web_scripts.cpp",registry,e))return false;
 sources.push_back("generated/roe_web_scripts.cpp");
 return true;
}
bool Web(const fs::path& root,const std::string& name,const std::string& scene,std::string& e){
 std::vector<std::string> script_sources;
 if(!TranspileWebScripts(root,script_sources,e))return false;
 if(!Write(root/"index.html",
   "<!doctype html>\n<html lang=\"en\"><head><meta charset=\"utf-8\">\n"
   "<meta name=\"viewport\" content=\"width=device-width, initial-scale=1\">\n"
   "<title>"+JsonEsc(name)+"</title>\n"
   "<style>html,body{margin:0;background:#111;color:#eee;font-family:sans-serif}"
   "#wrap{max-width:960px;margin:0 auto;padding:16px;position:relative}"
   "canvas{width:100%;background:#000;display:block}"
   "#status{opacity:.8}"
   "#overlay{position:absolute;inset:16px;display:flex;flex-direction:column;"
   "align-items:center;justify-content:center;text-align:center;"
   "background:rgba(0,0,0,.55);cursor:pointer}"
   "#overlay h1{margin:0 0 8px;font-size:40px}#overlay p{margin:4px 0;opacity:.9}"
   "</style></head><body><div id=\"wrap\">\n"
   "<canvas id=\"canvas\" width=\"960\" height=\"540\" tabindex=\"0\"></canvas>\n"
   "<div id=\"overlay\"><h1 id=\"overlay-title\">"+JsonEsc(name)+"</h1>"
   "<p id=\"overlay-body\">WASD move, Space jump, R restart, Esc pause.</p>"
   "<p id=\"overlay-action\">Click or press any key to start</p></div>\n"
   "<p id=\"status\">Loading ROE Web (WebGL2)...</p>\n"
   "</div><script>\n"
   "function fitCanvas(){var c=document.getElementById('canvas');"
   "var d=Math.min(window.devicePixelRatio||1,2);"
   "c.width=Math.round(c.clientWidth*d);c.height=Math.round(c.clientWidth*9/16*d);}\n"
   "window.addEventListener('resize',fitCanvas);fitCanvas();\n"
   "var Module={canvas:document.getElementById('canvas'),\n"
   " print:function(t){console.log(t)},\n"
   " printErr:function(t){console.error(t);\n"
   "  document.getElementById('status').textContent='Error: '+t;}};\n"
   "</script>\n<script src=\"roe_game.js\"></script>\n</body></html>\n",e))return false;
 if(!Write(root/"package.json",
   "{\n  \"name\": \""+Lower(Ident(name))+"-web\",\n"
   "  \"private\": true,\n"
   "  \"engines\": {\"node\": \"26\"},\n"
   "  \"scripts\": {\"serve\": \"node serve.mjs\", \"pack\": \"node pack-single.mjs\"}\n}\n",e))return false;
 if(!Write(root/"serve.mjs",
   "// Static server for the exported Web build. Node.js 26, no dependencies:\n"
   "// the .wasm MIME type and cross-origin isolation headers are the parts a\n"
   "// plain file:// open cannot provide.\n"
   "import {createServer} from 'node:http';\n"
   "import {readFile} from 'node:fs/promises';\n"
   "import {extname, join, normalize} from 'node:path';\n"
   "const types={'.html':'text/html','.js':'text/javascript','.wasm':'application/wasm',\n"
   " '.json':'application/json','.data':'application/octet-stream'};\n"
   "createServer(async(req,res)=>{\n"
   " const path=normalize(join('.',req.url==='/'?'index.html':req.url));\n"
   " if(path.startsWith('..')){res.writeHead(403).end();return;}\n"
   " try{const body=await readFile(path);\n"
   "  res.writeHead(200,{'Content-Type':types[extname(path)]||'application/octet-stream',\n"
   "   'Cross-Origin-Opener-Policy':'same-origin',\n"
   "   'Cross-Origin-Embedder-Policy':'require-corp'}).end(body);}\n"
   " catch{res.writeHead(404).end('not found');}\n"
   "}).listen(8080,()=>console.log('http://localhost:8080'));\n",e))return false;
 if(!Write(root/"pack-single.mjs",
   "// Inline roe_game.js (wasm + game files already embedded by the\n"
   "// Emscripten SINGLE_FILE build) into index.html, producing one\n"
   "// self-contained game.html that opens from file:// with no server.\n"
   "import {readFile, writeFile} from 'node:fs/promises';\n"
   "const html=await readFile('index.html','utf8');\n"
   "const js=await readFile('roe_game.js','utf8');\n"
   "const tag='<script src=\"roe_game.js\"></script>';\n"
   "if(!html.includes(tag)) throw new Error('index.html has no roe_game.js tag');\n"
   "const safe=js.replaceAll('</script','<\\\\/script');\n"
   // A replacer function, not a replacement string: the wasm JS is
   // full of $ sequences ($&, $', $$) that String.replace would
   // expand and corrupt.
   "await writeFile('game.html',html.replace(tag,()=>'<script>\\n'+safe+'\\n</script>'));\n"
   "console.log('game.html written');\n",e))return false;
 std::string cmake=
   "cmake_minimum_required(VERSION 3.20)\nproject(roe_game CXX)\nset(CMAKE_CXX_STANDARD 20)\n"
   "if(NOT DEFINED ROE_ENGINE_DIR)\n message(FATAL_ERROR \"Set ROE_ENGINE_DIR to the ROE checkout\")\nendif()\n"
   "set(ROE_ENABLE_VULKAN OFF CACHE BOOL \"\" FORCE)\nset(ROE_ENABLE_ASSIMP OFF CACHE BOOL \"\" FORCE)\n"
   "set(ROE_ENABLE_NATIVE_VIEWPORT OFF CACHE BOOL \"\" FORCE)\nset(BUILD_TESTING OFF CACHE BOOL \"\" FORCE)\n"
   "# Omni Script reports errors by throwing; the whole player must be\n"
   "# built with exceptions or a script error would abort the game.\n"
   "if(EMSCRIPTEN)\n add_compile_options(-fexceptions)\nendif()\n"
   "add_subdirectory(${ROE_ENGINE_DIR} roe-engine)\n"
   "# The player is the engine's own WebGL2 wasm renderer running the\n"
   "# same PlaySession as the editor: physics, statically registered\n"
   "# Omni Scripts and keyboard/mouse input. It loads the entry scene\n"
   "# from the embedded /game tree at runtime.\n"
   "add_executable(roe_game ${ROE_ENGINE_DIR}/platform/web/roe_web_main.cpp";
 for(const std::string& source:script_sources)cmake+="\n  ${CMAKE_CURRENT_SOURCE_DIR}/"+source;
 cmake+=")\n"
   "target_link_libraries(roe_game PRIVATE ROE::Renderer ROE::Scene ROE::Physics ROE::Scripting)\n"
   "target_compile_definitions(roe_game PRIVATE\n"
   "  ROE_WEB_ENTRY_SCENE=\"/game/"+scene+"\" ROE_WEB_PROJECT_ROOT=\"/game\")\n"
   "if(EMSCRIPTEN)\n set_target_properties(roe_game PROPERTIES SUFFIX \".js\")\n"
   " target_link_options(roe_game PRIVATE\n"
   "  -fexceptions\n"
   "  \"SHELL:--embed-file ${CMAKE_CURRENT_SOURCE_DIR}/game@/game\"\n"
   "  -sSINGLE_FILE=1 -sALLOW_MEMORY_GROWTH=1 -sEXIT_RUNTIME=0\n"
   "  -sENVIRONMENT=web -sMIN_WEBGL_VERSION=2 -sMAX_WEBGL_VERSION=2)\nendif()\n";
 if(!Write(root/"CMakeLists.txt",cmake,e))return false;
 return Write(root/"README.md","# "+name+" for Web\n\nThe wasm build plays the entry scene ("+scene+") itself in WebGL2: physics, Omni Scripts (transpiled to C++ at export time and compiled in) and keyboard/mouse input run through the same PlaySession as the editor. WASD moves, Space jumps, R restarts, mouse drag orbits the camera, wheel zooms.\n\n```sh\n"
   "emcmake cmake -S . -B build-web -DROE_ENGINE_DIR=<engine>\n"
   "cmake --build build-web\ncp build-web/roe_game.js .\n"
   "node serve.mjs        # Node.js 26, http://localhost:8080\n"
   "node pack-single.mjs  # or one self-contained game.html (file:// ok)\n```\n",e);
}
bool Apple(const fs::path& root,const std::string& name,const std::string& scene,bool pad,std::string& e){
 std::string id=Ident(name); std::string device=pad?"iPad":"iPhone";
 std::string family=pad?"2":"1";
 if(!CopyTree(root/"game",root/id/"game",e))return false;
 if(!Write(root/(id+".xcodeproj/project.pbxproj"),
   "// !$*UTF8*$!\n{\n archiveVersion = 1;\n objectVersion = 56;\n objects = {\n"
   "  ROE000000000000000000001 /* "+id+".app */ = {isa = PBXFileReference; explicitFileType = wrapper.application; path = "+id+".app; sourceTree = BUILT_PRODUCTS_DIR; };\n"
   "  ROE000000000000000000002 /* App.swift */ = {isa = PBXFileReference; lastKnownFileType = sourcecode.swift; path = App.swift; sourceTree = \"<group>\"; };\n"
   "  ROE000000000000000000010 /* game */ = {isa = PBXFileReference; lastKnownFileType = folder; path = game; sourceTree = \"<group>\"; };\n"
   "  ROE000000000000000000011 /* Info.plist */ = {isa = PBXFileReference; lastKnownFileType = text.plist.xml; path = Info.plist; sourceTree = \"<group>\"; };\n"
   "  ROE000000000000000000012 /* App.swift in Sources */ = {isa = PBXBuildFile; fileRef = ROE000000000000000000002; };\n"
   "  ROE000000000000000000013 /* game in Resources */ = {isa = PBXBuildFile; fileRef = ROE000000000000000000010; };\n"
   "  ROE000000000000000000014 /* Sources */ = {isa = PBXSourcesBuildPhase; buildActionMask = 2147483647; files = (ROE000000000000000000012); runOnlyForDeploymentPostprocessing = 0; };\n"
   "  ROE000000000000000000015 /* Resources */ = {isa = PBXResourcesBuildPhase; buildActionMask = 2147483647; files = (ROE000000000000000000013); runOnlyForDeploymentPostprocessing = 0; };\n"
   "  ROE000000000000000000003 = {isa = PBXGroup; children = (ROE000000000000000000002, ROE000000000000000000010, ROE000000000000000000011); path = "+id+"; sourceTree = \"<group>\"; };\n"
   "  ROE000000000000000000004 /* "+id+" */ = {isa = PBXNativeTarget; name = "+id+"; productName = "+id+"; productReference = ROE000000000000000000001; productType = \"com.apple.product-type.application\"; buildConfigurationList = ROE000000000000000000006; buildPhases = (ROE000000000000000000014, ROE000000000000000000015); };\n"
   "  ROE000000000000000000005 = {isa = PBXProject; attributes = {LastUpgradeCheck = 1500;}; buildConfigurationList = ROE000000000000000000007; mainGroup = ROE000000000000000000003; targets = (ROE000000000000000000004); };\n"
   "  ROE000000000000000000006 = {isa = XCConfigurationList; buildConfigurations = (ROE000000000000000000008); defaultConfigurationName = Release; };\n"
   "  ROE000000000000000000007 = {isa = XCConfigurationList; buildConfigurations = (ROE000000000000000000009); defaultConfigurationName = Release; };\n"
   "  ROE000000000000000000008 = {isa = XCBuildConfiguration; name = Release; buildSettings = {PRODUCT_BUNDLE_IDENTIFIER = com.roe."+Lower(id)+"; TARGETED_DEVICE_FAMILY = \""+family+"\"; IPHONEOS_DEPLOYMENT_TARGET = 16.0; SWIFT_VERSION = 5.0; INFOPLIST_FILE = "+id+"/Info.plist; CODE_SIGN_STYLE = Automatic; }; };\n"
   "  ROE000000000000000000009 = {isa = XCBuildConfiguration; name = Release; buildSettings = {IPHONEOS_DEPLOYMENT_TARGET = 16.0; }; };\n"
   " };\n rootObject = ROE000000000000000000005;\n}\n",e))return false;
 if(!Write(root/id/"App.swift",
   "import SwiftUI\n// ROE "+device+" shell: game files ship in the app bundle under game/\n"
   "// (entry scene: "+scene+"); Metal rendering is not wired yet.\n"
   "@main struct "+id+"App: App {\n var body: some Scene { WindowGroup { Text(\""+JsonEsc(name)+"\") } }\n}\n",e))return false;
 if(!Write(root/id/"Info.plist","<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<plist version=\"1.0\"><dict>\n"
   "<key>CFBundleName</key><string>"+JsonEsc(name)+"</string>\n<key>CFBundleIdentifier</key><string>com.roe."+Lower(id)+"</string>\n"
   "<key>CFBundleShortVersionString</key><string>0.1.0</string>\n<key>CFBundleVersion</key><string>1</string>\n"
   "<key>UILaunchStoryboardName</key><string></string>\n"
   "</dict></plist>\n",e))return false;
 return Write(root/"README.md","# "+name+" for "+device+"\n\nGenerate-only: open "+id+".xcodeproj in Xcode on a Mac, "
   "set your signing team, and build there. The game files are bundled under "+id+"/game "
   "(entry scene: "+scene+"). ROE does not sign or ship "+device+" apps, and Metal rendering is not wired yet.\n",e);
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
 case BuildTarget::Android:return "skeleton";
 case BuildTarget::Web:return "wasm-webgl2";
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
 std::string scene;
 if(!StartScene(project,scene,error))return false;
 fs::path root=fs::path(out_dir)/BuildTargetName(t);
 if(!CopyProject(project,root/"game",error))return false;
 bool ok=true;
 switch(t){
  case BuildTarget::Linux:case BuildTarget::Windows:case BuildTarget::Mac:
   ok=Desktop(root,t,name,scene,error);break;
  case BuildTarget::Android:ok=Android(root,name,scene,error);break;
  case BuildTarget::Web:ok=Web(root,name,scene,error);break;
  case BuildTarget::IPhone:ok=Apple(root,name,scene,false,error);break;
  case BuildTarget::IPad:ok=Apple(root,name,scene,true,error);break;
 }
 if(!ok)return false;
 if(!Write(root/"roe-build-manifest.json",Manifest(t,name,scene,GameFiles(root/"game")),error))return false;
 summary=std::string(BuildTargetName(t))+" ("+BuildTargetStatus(t)+") -> "+root.string();
 return true;
}
} // namespace roe::cli
