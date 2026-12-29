#include "roe_build_targets.h"
#include <cassert>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
namespace fs = std::filesystem;
static std::string Read(const fs::path& p){std::ifstream in(p);std::stringstream s;s<<in.rdbuf();return s.str();}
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
 {std::ofstream(base/"game/project.roe")<<"{\"name\":\"PinPush\"}\n";}
 {std::ofstream(base/"game/Scenes/Main.rsc")<<"{}\n";}
 std::string error,summary;
 for(const char* name:{"linux","windows","mac","android","web","iphone","ipad"}){
  assert(ParseBuildTarget(name,t));
  if(!GenerateBuildTarget(t,(base/"game").string(),(base/"out").string(),error,summary)){
   std::cerr<<name<<": "<<error<<"\n"; return 1;}
  assert(fs::exists(base/"out"/name/"roe-build-manifest.json"));
  assert(fs::exists(base/"out"/name/"game/project.roe"));
  assert(Read(base/"out"/name/"roe-build-manifest.json").find(name)!=std::string::npos);
 }
 assert(fs::exists(base/"out/android/app/src/main/AndroidManifest.xml"));
 assert(Read(base/"out/android/app/src/main/cpp/CMakeLists.txt").find("ROE_ENGINE_DIR")!=std::string::npos);
 assert(fs::exists(base/"out/web/index.html"));
 assert(Read(base/"out/web/CMakeLists.txt").find("roe_game")!=std::string::npos);
 assert(fs::exists(base/"out/iphone/PinPush.xcodeproj/project.pbxproj"));
 assert(Read(base/"out/iphone/PinPush.xcodeproj/project.pbxproj").find("TARGETED_DEVICE_FAMILY = \"1\"")!=std::string::npos);
 assert(Read(base/"out/ipad/PinPush.xcodeproj/project.pbxproj").find("TARGETED_DEVICE_FAMILY = \"2\"")!=std::string::npos);
 // Missing project fails clearly, never fakes a build.
 assert(!GenerateBuildTarget(BuildTarget::Android,(base/"nope").string(),(base/"out").string(),error,summary));
 assert(!error.empty());
 fs::remove_all(base,ec);
 std::cout<<"build target tests passed\n";
 return 0;
}
