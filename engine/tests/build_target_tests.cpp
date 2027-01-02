#include "roe_build_targets.h"
#include <cassert>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
namespace fs = std::filesystem;
static std::string Read(const fs::path& p){std::ifstream in(p);std::stringstream s;s<<in.rdbuf();return s.str();}
static bool Has(const fs::path& p,const std::string& needle){
 return Read(p).find(needle)!=std::string::npos;
}
int main(){
 using namespace roe::cli;
 BuildTarget t;
 assert(ParseBuildTarget("linux",t)&&t==BuildTarget::Linux);
 assert(ParseBuildTarget("win",t)&&t==BuildTarget::Windows);
 assert(ParseBuildTarget("macOS",t)&&t==BuildTarget::Mac);
 assert(ParseBuildTarget("android",t)&&t==BuildTarget::Android);
 assert(ParseBuildTarget("wasm",t)&&t==BuildTarget::Web);
 assert(ParseBuildTarget("iphone",t)&&t==BuildTarget::IPhone);
 assert(ParseBuildTarget("ipad",t)&&t==BuildTarget::IPad);
 assert(!ParseBuildTarget("switch",t));
 assert(BuildTargetNames().size()==7);

 fs::path base=fs::temp_directory_path()/"roe-build-target-tests";
 std::error_code ec; fs::remove_all(base,ec);
 fs::create_directories(base/"game/Scenes"); fs::create_directories(base/"game/Assets");
 fs::create_directories(base/"game/Scripts");
 {std::ofstream(base/"game/Scripts/game.omni")
   <<"on update:\n    log \"tick\"\n";}
 {std::ofstream(base/"game/project.roe")
   <<"{\"name\":\"PinPush\",\"startScene\":\"Scenes/Main.rsc\"}\n";}
 {std::ofstream(base/"game/Scenes/Main.rsc")<<"{}\n";}
 std::string error,summary;
 for(const char* name:{"linux","windows","mac","android","web","iphone","ipad"}){
  assert(ParseBuildTarget(name,t));
  if(!GenerateBuildTarget(t,(base/"game").string(),(base/"out").string(),error,summary)){
   std::cerr<<name<<": "<<error<<"\n"; return 1;}
  fs::path root=base/"out"/name;
  assert(fs::exists(root/"roe-build-manifest.json"));
  assert(fs::exists(root/"game/project.roe"));
  // Manifest v2 is the common export contract for every target.
  assert(Has(root/"roe-build-manifest.json","\"version\": 2"));
  assert(Has(root/"roe-build-manifest.json",std::string("\"target\": \"")+name+"\""));
  assert(Has(root/"roe-build-manifest.json","\"entryScene\": \"Scenes/Main.rsc\""));
  assert(Has(root/"roe-build-manifest.json","\"node\": \"26\""));
  assert(Has(root/"roe-build-manifest.json","\"Scenes/Main.rsc\""));
 }
 // Desktop: a real generated build tree, not only a plan. Mac is Metal,
 // Linux/Windows are Vulkan.
 for(const char* name:{"linux","windows","mac"}){
  fs::path root=base/"out"/name;
  assert(Has(root/"CMakeLists.txt","ROE_ENGINE_DIR"));
  assert(Has(root/"CMakeLists.txt","install(DIRECTORY game"));
 }
 assert(Has(base/"out/linux/CMakeLists.txt","ROE_ENABLE_VULKAN ON"));
 assert(Has(base/"out/windows/CMakeLists.txt","ROE_ENABLE_VULKAN ON"));
 assert(Has(base/"out/mac/CMakeLists.txt","ROE_ENABLE_VULKAN OFF"));
 assert(Has(base/"out/mac/roe-build-manifest.json","\"renderer\": \"metal\""));
 assert(Has(base/"out/linux/run.sh","--scene \"game/Scenes/Main.rsc\""));
 // Linux is the finished package: game-named binary, shared core beside
 // it found via $ORIGIN, launcher installed, clear failure when the
 // Vulkan/viewport dependencies are missing, tar.gz + zip packages.
 assert(Has(base/"out/linux/CMakeLists.txt","ROE_REQUIRE_VULKAN ON"));
 assert(Has(base/"out/linux/CMakeLists.txt","ROE_REQUIRE_NATIVE_VIEWPORT ON"));
 assert(Has(base/"out/linux/CMakeLists.txt","OUTPUT_NAME \"PinPush\""));
 assert(Has(base/"out/linux/CMakeLists.txt","INSTALL_RPATH \"$ORIGIN\""));
 assert(Has(base/"out/linux/CMakeLists.txt","install(TARGETS roe_core LIBRARY"));
 assert(Has(base/"out/linux/CMakeLists.txt","install(PROGRAMS run.sh"));
 assert(Has(base/"out/linux/CMakeLists.txt","PinPush-linux-x86_64"));
 assert(Has(base/"out/linux/CMakeLists.txt","TGZ;ZIP"));
 assert(Has(base/"out/linux/run.sh","./PinPush"));
 assert(Has(base/"out/linux/run.sh","$@"));
 assert(fs::exists(base/"out/linux/build.sh"));
 assert(Has(base/"out/linux/build.sh","--target package"));
 assert(Has(base/"out/linux/build.sh","dist/run.sh"));
 assert((fs::status(base/"out/linux/run.sh").permissions() &
         fs::perms::owner_exec) != fs::perms::none);
 assert((fs::status(base/"out/linux/build.sh").permissions() &
         fs::perms::owner_exec) != fs::perms::none);
 // Windows/Mac are the same finished package shape as Linux: game-named
 // binary, shared core beside it, launcher installed, clear configure
 // failure, tar.gz + zip. Mac needs no Vulkan; signing stays the
 // developer's own (SmartScreen/Gatekeeper notes in the READMEs).
 assert(!Has(base/"out/mac/CMakeLists.txt","ROE_REQUIRE_VULKAN"));
 assert(Has(base/"out/windows/CMakeLists.txt","ROE_REQUIRE_VULKAN ON"));
 assert(Has(base/"out/windows/CMakeLists.txt","ROE_REQUIRE_NATIVE_VIEWPORT ON"));
 assert(Has(base/"out/mac/CMakeLists.txt","ROE_REQUIRE_NATIVE_VIEWPORT ON"));
 assert(Has(base/"out/windows/CMakeLists.txt","OUTPUT_NAME \"PinPush\""));
 assert(Has(base/"out/mac/CMakeLists.txt","OUTPUT_NAME \"PinPush\""));
 assert(Has(base/"out/mac/CMakeLists.txt","INSTALL_RPATH \"@executable_path\""));
 assert(Has(base/"out/windows/CMakeLists.txt","install(TARGETS roe_core RUNTIME"));
 assert(Has(base/"out/mac/CMakeLists.txt","install(TARGETS roe_core LIBRARY"));
 assert(Has(base/"out/windows/CMakeLists.txt","install(PROGRAMS run.bat"));
 assert(Has(base/"out/mac/CMakeLists.txt","install(PROGRAMS run.sh"));
 assert(Has(base/"out/windows/CMakeLists.txt","PinPush-windows-x86_64"));
 assert(Has(base/"out/mac/CMakeLists.txt","PinPush-macos-arm64"));
 assert(Has(base/"out/windows/CMakeLists.txt","TGZ;ZIP"));
 assert(Has(base/"out/mac/CMakeLists.txt","TGZ;ZIP"));
 assert(Has(base/"out/windows/run.bat","PinPush.exe"));
 assert(Has(base/"out/windows/run.bat","%*"));
 assert(fs::exists(base/"out/windows/build.bat"));
 assert(Has(base/"out/windows/build.bat","--target package"));
 assert(Has(base/"out/windows/build.bat","dist\\run.bat"));
 assert(Has(base/"out/windows/README.md","SmartScreen"));
 assert(Has(base/"out/mac/run.sh","./PinPush"));
 assert(fs::exists(base/"out/mac/build.sh"));
 assert(Has(base/"out/mac/build.sh","--target package"));
 assert(Has(base/"out/mac/README.md","Gatekeeper"));
 assert((fs::status(base/"out/mac/run.sh").permissions() &
         fs::perms::owner_exec) != fs::perms::none);
 assert(Has(base/"out/windows/roe-build-manifest.json","\"artifact\": \"PinPush.exe\""));
 // Android: game files ship in assets, JNI entry matches the Kotlin side,
 // signing stays outside the generated tree.
 assert(fs::exists(base/"out/android/app/src/main/AndroidManifest.xml"));
 assert(fs::exists(base/"out/android/app/src/main/assets/game/Scenes/Main.rsc"));
 assert(fs::exists(base/"out/android/gradle/wrapper/gradle-wrapper.properties"));
 assert(Has(base/"out/android/app/src/main/cpp/CMakeLists.txt","ROE_ENGINE_DIR"));
 assert(Has(base/"out/android/app/src/main/cpp/native_main.cpp",
            "Java_com_roe_pinpush_MainActivity_nativeStart"));
 assert(Has(base/"out/android/app/build.gradle","keystore.properties"));
 assert(Has(base/"out/android/app/build.gradle","abiFilters 'arm64-v8a'"));
 assert(Has(base/"out/android/app/build.gradle","ROE_ENGINE_DIR"));
 assert(fs::exists(base/"out/android/build-apk.sh"));
 assert(Has(base/"out/android/build-apk.sh","assembleDebug"));
 assert(Has(base/"out/android/build-apk.sh","app-debug.apk"));
 assert(Has(base/"out/android/README.md","installable shell"));
 assert((fs::status(base/"out/android/build-apk.sh").permissions() &
         fs::perms::owner_exec) != fs::perms::none);
 // Web: Node.js 26 tooling, dependency-free server, embedded game
 // files, and the engine's own WebGL2 wasm player playing the entry
 // scene (physics/scripts/input through PlaySession). Scripts are
 // transpiled at export time and registered statically; the single
 // file pack inlines everything into one game.html.
 assert(fs::exists(base/"out/web/index.html"));
 assert(Has(base/"out/web/CMakeLists.txt","roe_game"));
 assert(Has(base/"out/web/CMakeLists.txt","--embed-file"));
 assert(Has(base/"out/web/CMakeLists.txt","-sSINGLE_FILE=1"));
 assert(Has(base/"out/web/CMakeLists.txt","-fexceptions"));
 assert(fs::exists(base/"out/web/generated/Scripts_game_omni.cpp"));
 assert(Has(base/"out/web/generated/roe_web_scripts.cpp",
            "RegisterStaticPlayScript"));
 assert(Has(base/"out/web/generated/roe_web_scripts.cpp",
            "\"Scripts/game.omni\""));
 assert(Has(base/"out/web/CMakeLists.txt","generated/roe_web_scripts.cpp"));
 assert(Has(base/"out/web/pack-single.mjs","game.html"));
 // Replacer function: a replacement string would expand $ sequences
 // in the wasm JS and corrupt the single file.
 assert(Has(base/"out/web/pack-single.mjs","replace(tag,()=>"));
 // Title screen overlay ships in the exported page.
 assert(Has(base/"out/web/index.html","id=\"overlay\""));
 assert(Has(base/"out/web/index.html","press any key to start"));
 assert(Has(base/"out/web/CMakeLists.txt","platform/web/roe_web_main.cpp"));
 assert(Has(base/"out/web/CMakeLists.txt","ROE_WEB_ENTRY_SCENE=\"/game/Scenes/Main.rsc\""));
 assert(Has(base/"out/web/CMakeLists.txt","-sMIN_WEBGL_VERSION=2"));
 assert(Has(base/"out/web/roe-build-manifest.json","\"renderer\": \"webgl2\""));
 assert(Has(base/"out/web/roe-build-manifest.json","\"status\": \"wasm-webgl2\""));
 assert(!fs::exists(base/"out/web/web_main.cpp"));
 assert(Has(base/"out/web/package.json","\"node\": \"26\""));
 assert(Has(base/"out/web/serve.mjs","application/wasm"));
 assert(Has(base/"out/web/index.html","roe_game.js"));
 // iPhone/iPad: sources and the bundled game are in build phases, not only
 // listed as file references.
 assert(fs::exists(base/"out/iphone/PinPush.xcodeproj/project.pbxproj"));
 assert(fs::exists(base/"out/iphone/PinPush/game/Scenes/Main.rsc"));
 assert(fs::exists(base/"out/ipad/PinPush/game/project.roe"));
 assert(Has(base/"out/iphone/PinPush.xcodeproj/project.pbxproj","PBXSourcesBuildPhase"));
 assert(Has(base/"out/iphone/PinPush.xcodeproj/project.pbxproj","PBXResourcesBuildPhase"));
 assert(Has(base/"out/iphone/PinPush.xcodeproj/project.pbxproj","TARGETED_DEVICE_FAMILY = \"1\""));
 assert(Has(base/"out/ipad/PinPush.xcodeproj/project.pbxproj","TARGETED_DEVICE_FAMILY = \"2\""));
 // A custom startScene is honored; missing or escaping scenes fail clearly
 // instead of shipping a tree that cannot start.
 fs::create_directories(base/"custom/Scenes");
 {std::ofstream(base/"custom/project.roe")
   <<"{\"name\":\"Custom\",\"startScene\":\"Scenes/Level1.rsc\"}\n";}
 {std::ofstream(base/"custom/Scenes/Level1.rsc")<<"{}\n";}
 assert(GenerateBuildTarget(BuildTarget::Linux,(base/"custom").string(),
                            (base/"out2").string(),error,summary));
 assert(Has(base/"out2/linux/roe-build-manifest.json",
            "\"entryScene\": \"Scenes/Level1.rsc\""));
 {std::ofstream(base/"custom/project.roe")
   <<"{\"name\":\"Custom\",\"startScene\":\"Scenes/Missing.rsc\"}\n";}
 assert(!GenerateBuildTarget(BuildTarget::Linux,(base/"custom").string(),
                             (base/"out2").string(),error,summary));
 assert(!error.empty());
 {std::ofstream(base/"custom/project.roe")
   <<"{\"name\":\"Custom\",\"startScene\":\"../outside.rsc\"}\n";}
 assert(!GenerateBuildTarget(BuildTarget::Linux,(base/"custom").string(),
                             (base/"out2").string(),error,summary));
 assert(!error.empty());
 // Missing project fails clearly, never fakes a build.
 assert(!GenerateBuildTarget(BuildTarget::Android,(base/"nope").string(),(base/"out").string(),error,summary));
 assert(!error.empty());
 fs::remove_all(base,ec);
 std::cout<<"build target tests passed\n";
 return 0;
}
