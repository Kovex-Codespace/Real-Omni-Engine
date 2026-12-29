#pragma once
#include <string>
#include <vector>
namespace roe::cli {
// Build targets ROE can generate a project build for. "Generate" is
// honest wording: desktop targets get a CMake build plan, Android/Web
// get a packaging skeleton plus cross-compile commands, iPhone/iPad get
// an Xcode project only (signing is the game maker's job).
enum class BuildTarget { Linux, Windows, Mac, Android, Web, IPhone, IPad };
bool ParseBuildTarget(const std::string& name, BuildTarget& out);
const char* BuildTargetName(BuildTarget target) noexcept;
// verified-in-ci | ci-matrix | skeleton | generate-only
const char* BuildTargetStatus(BuildTarget target) noexcept;
std::vector<std::string> BuildTargetNames();
// Writes the generated build tree under out_dir/<target>/. Returns false
// with a plain error; never claims a finished app was produced.
bool GenerateBuildTarget(BuildTarget target, const std::string& project_dir,
                         const std::string& out_dir, std::string& error,
                         std::string& summary);
} // namespace roe::cli
