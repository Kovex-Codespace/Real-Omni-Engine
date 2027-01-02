cmake_minimum_required(VERSION 3.20)
project(RealOmniEngine VERSION 0.1.0 LANGUAGES CXX)
include(CTest)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(ROE_ENABLE_VULKAN "Build the optional Vulkan 1.2 renderer when the SDK and glslc are available" ON)
option(ROE_ENABLE_ASSIMP "Build GLTF/GLB/FBX model importing when Assimp is available" ON)
option(ROE_ENABLE_NATIVE_VIEWPORT "Build the GLFW native viewport window when GLFW can be obtained" ON)
# Strict platform verification: when ON, a missing dependency fails the
# configure step instead of silently dropping the feature, so a green CI
# run actually proves that part built on that platform. Local builds keep
# the lenient default.
option(ROE_REQUIRE_VULKAN "Fail configure when Vulkan SDK or glslc is missing" OFF)
option(ROE_REQUIRE_ASSIMP "Fail configure when Assimp is missing" OFF)
option(ROE_REQUIRE_NATIVE_VIEWPORT "Fail configure when the GLFW native viewport cannot be built" OFF)

add_library(roe_core SHARED engine/core/src/roe_core.cpp engine/core/src/roe_c_api.cpp)
add_library(ROE::Core ALIAS roe_core)
target_include_directories(roe_core PUBLIC engine/core/include)
target_compile_features(roe_core PUBLIC cxx_std_20)
target_compile_definitions(roe_core PRIVATE ROE_ENGINE_VERSION=\"${PROJECT_VERSION}-dev\" ROE_CORE_BUILDING)

add_library(roe_scene STATIC engine/scene/src/roe_scene.cpp engine/scene/src/roe_scene_c_api.cpp engine/scene/src/roe_scene_document.cpp engine/scene/src/roe_material.cpp engine/scene/src/roe_animation.cpp)
add_library(ROE::Scene ALIAS roe_scene)
target_include_directories(roe_scene PUBLIC engine/scene/include)
target_compile_features(roe_scene PUBLIC cxx_std_20)

add_library(roe_physics STATIC engine/physics/src/roe_physics.cpp engine/physics/src/roe_play.cpp engine/physics/src/roe_play_c_api.cpp)
add_library(ROE::Physics ALIAS roe_physics)
target_include_directories(roe_physics PUBLIC engine/physics/include)
target_link_libraries(roe_physics PUBLIC ROE::Scene)
target_compile_features(roe_physics PUBLIC cxx_std_20)

# Audio foundation (v0.7): 16-bit PCM WAV playback with no external
# libraries. On Linux an available ALSA library/device is opened through
# dlopen; without a device the engine runs silently.
find_package(Threads REQUIRED)
add_library(roe_audio STATIC engine/audio/src/roe_audio.cpp engine/audio/src/roe_audio_c_api.cpp)
add_library(ROE::Audio ALIAS roe_audio)
target_include_directories(roe_audio PUBLIC engine/audio/include)
target_link_libraries(roe_audio PRIVATE Threads::Threads ${CMAKE_DL_LIBS})
target_compile_features(roe_audio PUBLIC cxx_std_20)

add_library(roe_scripting STATIC engine/scripting/src/roe_omni_host.cpp engine/scripting/src/roe_omni_transpiler.cpp)
add_library(ROE::Scripting ALIAS roe_scripting)
target_include_directories(roe_scripting PUBLIC engine/scripting/include)
target_compile_features(roe_scripting PUBLIC cxx_std_20)
# Play (in roe_physics) runs attached Omni Scripts and plays sounds.
target_link_libraries(roe_physics PUBLIC ROE::Scripting ROE::Audio ${CMAKE_DL_LIBS})

add_executable(roe_omnic engine/scripting/src/roe_omnic_main.cpp)
target_link_libraries(roe_omnic PRIVATE ROE::Scripting)
target_compile_features(roe_omnic PRIVATE cxx_std_20)

add_library(roe_renderer STATIC engine/renderer/src/roe_renderer.cpp engine/renderer/src/roe_camera.cpp engine/renderer/src/roe_image.cpp engine/renderer/src/roe_post_process.cpp engine/renderer/src/roe_metal.cpp engine/renderer/src/roe_metal_scene.cpp engine/renderer/src/roe_omni_gi.cpp engine/renderer/src/roe_omni_gi_measure.cpp engine/renderer/src/roe_omni_gi_screen.cpp engine/renderer/src/roe_omni_gi_auto.cpp)
# Native Metal foundation (v0.8): Apple platforms get the real MTLDevice
# probe; elsewhere roe_metal.cpp reports Metal as unavailable. A Vulkan
# translation layer is only an interim proof, never the shipped backend.
if(APPLE)
 enable_language(OBJCXX)
 target_sources(roe_renderer PRIVATE engine/renderer/metal/src/roe_metal_device.mm)
 target_link_libraries(roe_renderer PUBLIC "-framework Metal" "-framework Foundation" "-framework QuartzCore")
endif()
add_library(ROE::Renderer ALIAS roe_renderer)
target_include_directories(roe_renderer PUBLIC engine/renderer/include engine/config/include)
target_link_libraries(roe_renderer PUBLIC ROE::Scene)
target_compile_features(roe_renderer PUBLIC cxx_std_20)

if(ROE_ENABLE_ASSIMP)
 find_package(assimp CONFIG QUIET)
 if(TARGET assimp::assimp)
  set(ROE_ASSIMP_TARGET assimp::assimp)
 elseif(TARGET assimp)
  set(ROE_ASSIMP_TARGET assimp)
 endif()
endif()
if(ROE_ASSIMP_TARGET)
 add_library(roe_assets STATIC engine/assets/src/roe_asset_importer.cpp engine/assets/src/roe_model_scene.cpp engine/assets/src/roe_assets_c_api.cpp)
 add_library(ROE::Assets ALIAS roe_assets)
 target_include_directories(roe_assets PUBLIC engine/assets/include)
 target_link_libraries(roe_assets PUBLIC ROE::Scene ${ROE_ASSIMP_TARGET})
 target_compile_features(roe_assets PUBLIC cxx_std_20)
 message(STATUS "ROE model importer enabled (Assimp)")
else()
 message(STATUS "ROE model importer disabled: Assimp was not found")
 if(ROE_REQUIRE_ASSIMP)
  message(FATAL_ERROR "ROE_REQUIRE_ASSIMP is ON but Assimp was not found")
 endif()
endif()

if(ROE_ENABLE_VULKAN)
 find_package(Vulkan QUIET)
 find_program(ROE_GLSLC_EXECUTABLE NAMES glslc)
endif()
if(Vulkan_FOUND AND ROE_GLSLC_EXECUTABLE)
 # Shaders are embedded into the library as SPIR-V word arrays generated
 # in the build directory, so a distributed binary renders without the
 # build folder (previously an absolute build-machine path was baked in).
 set(ROE_SHADER_OUTPUT_DIR "${CMAKE_CURRENT_BINARY_DIR}/shaders")
 file(MAKE_DIRECTORY "${ROE_SHADER_OUTPUT_DIR}")
 foreach(shader triangle.vert triangle.frag fullscreen.vert bloom_composite.frag)
  string(REPLACE "." "_" shader_name "${shader}")
  add_custom_command(
   OUTPUT "${ROE_SHADER_OUTPUT_DIR}/${shader}.spv"
   COMMAND "${ROE_GLSLC_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/engine/renderer/vulkan/shaders/${shader}" -o "${ROE_SHADER_OUTPUT_DIR}/${shader}.spv"
   DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/engine/renderer/vulkan/shaders/${shader}"
   VERBATIM)
  add_custom_command(
   OUTPUT "${ROE_SHADER_OUTPUT_DIR}/roe_${shader_name}_spv.h"
   COMMAND "${CMAKE_COMMAND}" -DINPUT=${ROE_SHADER_OUTPUT_DIR}/${shader}.spv
           -DOUTPUT=${ROE_SHADER_OUTPUT_DIR}/roe_${shader_name}_spv.h
           -DNAME=kRoe${shader_name}Spv
           -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/EmbedSpirv.cmake"
   DEPENDS "${ROE_SHADER_OUTPUT_DIR}/${shader}.spv"
           "${CMAKE_CURRENT_SOURCE_DIR}/cmake/EmbedSpirv.cmake"
   VERBATIM)
  list(APPEND ROE_SHADER_HEADERS "${ROE_SHADER_OUTPUT_DIR}/roe_${shader_name}_spv.h")
 endforeach()
 add_library(roe_vulkan STATIC engine/renderer/vulkan/src/roe_vulkan_backend.cpp ${ROE_SHADER_HEADERS})
 add_library(ROE::Vulkan ALIAS roe_vulkan)
 target_include_directories(roe_vulkan PUBLIC engine/renderer/vulkan/include engine/renderer/include engine/config/include)
 target_include_directories(roe_vulkan PRIVATE "${ROE_SHADER_OUTPUT_DIR}")
 target_link_libraries(roe_vulkan PUBLIC ROE::Renderer Vulkan::Vulkan)
 target_compile_features(roe_vulkan PUBLIC cxx_std_20)
 message(STATUS "ROE Vulkan renderer enabled: ${Vulkan_VERSION}; shader compiler: ${ROE_GLSLC_EXECUTABLE}")
else()
 message(STATUS "ROE Vulkan renderer disabled: Vulkan SDK and glslc are both required")
 if(ROE_REQUIRE_VULKAN)
  message(FATAL_ERROR "ROE_REQUIRE_VULKAN is ON but Vulkan SDK and/or glslc was not found")
 endif()
endif()

if(TARGET roe_vulkan AND TARGET roe_assets)
 add_library(roe_vulkan_assets STATIC engine/renderer/vulkan/src/roe_vulkan_asset_bridge.cpp)
 add_library(ROE::VulkanAssets ALIAS roe_vulkan_assets)
 target_include_directories(roe_vulkan_assets PUBLIC engine/renderer/vulkan/include)
 target_link_libraries(roe_vulkan_assets PUBLIC ROE::Vulkan ROE::Assets)
 target_compile_features(roe_vulkan_assets PUBLIC cxx_std_20)
endif()

# Metal asset bridge: imported GLB/glTF/FBX models as real Metal mesh
# draws. Pure CPU conversion, so it builds and tests on every platform;
# only presentation needs Apple hardware.
if(TARGET roe_assets)
 add_library(roe_metal_assets STATIC engine/renderer/metal/src/roe_metal_asset_bridge.cpp)
 add_library(ROE::MetalAssets ALIAS roe_metal_assets)
 target_include_directories(roe_metal_assets PUBLIC engine/renderer/metal/include)
 target_link_libraries(roe_metal_assets PUBLIC ROE::Renderer ROE::Assets)
 target_compile_features(roe_metal_assets PUBLIC cxx_std_20)
endif()

# Editor-embedded native viewport (v0.8): the scene pane presents
# natively inside the editor window. macOS embeds an NSView/
# CAMetalLayer child view (Metal); Windows and Linux/X11 embed a
# native child window presented by the Vulkan swapchain. Builds
# without that path get the stub, whose Attach fails with a named
# reason so the editor keeps its labeled Three.js preview. On Linux
# the X11 development headers must already be present (headless CI
# does not install them): without them the stub is used instead of
# failing the whole build on a missing X11/Xlib.h.
add_library(roe_embedded STATIC engine/renderer/src/roe_embedded_viewport.cpp)
add_library(ROE::Embedded ALIAS roe_embedded)
target_include_directories(roe_embedded PUBLIC engine/renderer/include engine/config/include)
target_link_libraries(roe_embedded PUBLIC ROE::Renderer)
target_compile_features(roe_embedded PUBLIC cxx_std_20)
set(ROE_EMBEDDED_VULKAN FALSE)
if(APPLE)
 target_sources(roe_embedded PRIVATE engine/renderer/src/roe_embedded_viewport_macos.mm)
 target_link_libraries(roe_embedded PUBLIC "-framework Metal" "-framework Foundation" "-framework QuartzCore" "-framework Cocoa")
 message(STATUS "ROE embedded viewport enabled (macOS Metal child view)")
elseif(TARGET roe_vulkan AND WIN32)
 set(ROE_EMBEDDED_VULKAN TRUE)
elseif(TARGET roe_vulkan AND CMAKE_SYSTEM_NAME STREQUAL "Linux")
 find_package(X11 QUIET)
 if(X11_FOUND)
  set(ROE_EMBEDDED_VULKAN TRUE)
 else()
  message(STATUS "ROE embedded viewport stub: X11 development libraries "
                 "(libx11-dev) are required for the Linux/X11 embedding")
 endif()
endif()
if(ROE_EMBEDDED_VULKAN)
 target_sources(roe_embedded PRIVATE engine/renderer/src/roe_embedded_viewport_vulkan.cpp)
 target_include_directories(roe_embedded PRIVATE engine/renderer/vulkan/include)
 target_link_libraries(roe_embedded PUBLIC ROE::Vulkan)
 if(WIN32)
  target_link_libraries(roe_embedded PUBLIC user32 gdi32)
 else()
  target_link_libraries(roe_embedded PUBLIC X11::X11)
  if(X11_Xext_FOUND)
   # Empty X11 input shape = pointer pass-through to the web view.
   target_compile_definitions(roe_embedded PRIVATE ROE_EMBEDDED_HAS_XSHAPE)
   target_link_libraries(roe_embedded PUBLIC X11::Xext)
  endif()
 endif()
 message(STATUS "ROE embedded viewport enabled (child window + Vulkan)")
elseif(NOT APPLE)
 target_sources(roe_embedded PRIVATE engine/renderer/src/roe_embedded_viewport_stub.cpp)
 message(STATUS "ROE embedded viewport stub (Attach reports the reason)")
endif()
if(TARGET roe_metal_assets)
 # Imported models render their real meshes in the pane (the bridge
 # is CPU conversion, so it feeds the Vulkan pane too).
 target_link_libraries(roe_embedded PUBLIC ROE::MetalAssets)
 target_compile_definitions(roe_embedded PRIVATE ROE_EMBEDDED_HAS_ASSETS)
endif()

# Native viewport: a real GLFW window presented by the Vulkan swapchain
# path, or by Metal (CAMetalLayer) on Apple platforms, where there is no
# native Vulkan. GLFW comes from the system when installed, otherwise from
# a pinned FetchContent download. On Linux the X11 development libraries
# must already be present (headless CI does not install them): without
# them the viewport is skipped with a visible reason instead of failing
# the whole build.
if((TARGET roe_vulkan OR APPLE) AND ROE_ENABLE_NATIVE_VIEWPORT)
 find_package(glfw3 3.4 QUIET)
 if(NOT TARGET glfw AND CMAKE_SYSTEM_NAME STREQUAL "Linux")
  find_package(X11 QUIET)
  if(NOT (X11_FOUND AND X11_Xrandr_FOUND AND X11_Xinerama_FOUND AND
          X11_Xcursor_FOUND AND X11_Xi_FOUND AND X11_Xext_FOUND))
   message(STATUS "ROE native viewport disabled: X11 development libraries "
                  "(libx11-dev libxrandr-dev libxinerama-dev libxcursor-dev "
                  "libxi-dev libxext-dev) are required to build GLFW on Linux")
   set(ROE_NATIVE_VIEWPORT_UNAVAILABLE TRUE)
  endif()
 endif()
 if(NOT TARGET glfw AND NOT ROE_NATIVE_VIEWPORT_UNAVAILABLE)
  include(FetchContent)
  set(GLFW_BUILD_DOCS OFF CACHE BOOL "" FORCE)
  set(GLFW_BUILD_TESTS OFF CACHE BOOL "" FORCE)
  set(GLFW_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
  set(GLFW_INSTALL OFF CACHE BOOL "" FORCE)
  if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
   set(GLFW_BUILD_X11 ON CACHE BOOL "" FORCE)
   set(GLFW_BUILD_WAYLAND OFF CACHE BOOL "" FORCE)
  endif()
  FetchContent_Declare(glfw
   URL https://github.com/glfw/glfw/releases/download/3.4/glfw-3.4.zip
   URL_HASH SHA256=b5ec004b2712fd08e8861dc271428f048775200a2df719ccf575143ba749a3e9)
  FetchContent_MakeAvailable(glfw)
 endif()
 if(TARGET glfw)
  if(APPLE)
   # Mac window: GLFW + CAMetalLayer + MetalPresenter, same executable
   # name and arguments as the Vulkan viewport. No Vulkan needed.
   add_executable(roe_native_viewport apps/roe_native_viewport/metal_main.mm)
   set_target_properties(roe_native_viewport PROPERTIES ENABLE_EXPORTS ON)
   target_link_libraries(roe_native_viewport PRIVATE ROE::Renderer ROE::Physics ROE::Core glfw "-framework Cocoa")
   if(TARGET roe_metal_assets)
    # Imported models in an editor scene render their real meshes.
    target_link_libraries(roe_native_viewport PRIVATE ROE::MetalAssets)
    target_compile_definitions(roe_native_viewport PRIVATE ROE_VIEWPORT_HAS_ASSETS)
   endif()
   target_compile_features(roe_native_viewport PRIVATE cxx_std_20)
   message(STATUS "ROE native viewport enabled (GLFW window + Metal)")
  else()
   add_executable(roe_native_viewport apps/roe_native_viewport/main.cpp)
   # Play scripts resolve engine symbols from this process.
   set_target_properties(roe_native_viewport PROPERTIES ENABLE_EXPORTS ON)
   target_link_libraries(roe_native_viewport PRIVATE ROE::Vulkan ROE::Renderer ROE::Physics ROE::Core glfw)
   if(TARGET roe_vulkan_assets)
    # Imported models in an editor scene render their real meshes.
    target_link_libraries(roe_native_viewport PRIVATE ROE::VulkanAssets)
    target_compile_definitions(roe_native_viewport PRIVATE ROE_VIEWPORT_HAS_ASSETS)
   endif()
   target_compile_features(roe_native_viewport PRIVATE cxx_std_20)
   message(STATUS "ROE native viewport enabled (GLFW window + Vulkan swapchain)")
  endif()
 endif()
endif()

if(ROE_REQUIRE_NATIVE_VIEWPORT AND NOT TARGET roe_native_viewport)
 message(FATAL_ERROR "ROE_REQUIRE_NATIVE_VIEWPORT is ON but the GLFW native viewport was not enabled (needs Vulkan renderer or Apple/Metal, and GLFW)")
endif()

# CLI entry point: GUI editor is main, but the same engine core and scene
# format are reachable from a terminal (roe new/check/import/run). The CLI
# itself needs no Vulkan/GLFW; `roe run` launches roe_native_viewport.
add_library(roe_cli_core STATIC apps/roe_cli/roe_cli.cpp apps/roe_cli/roe_build_targets.cpp)
add_library(ROE::Cli ALIAS roe_cli_core)
target_include_directories(roe_cli_core PUBLIC apps/roe_cli)
target_link_libraries(roe_cli_core PUBLIC ROE::Renderer ROE::Scripting)
target_compile_definitions(roe_cli_core PRIVATE ROE_CLI_VERSION="${PROJECT_VERSION}-dev")
target_compile_features(roe_cli_core PUBLIC cxx_std_20)
if(TARGET roe_assets)
 target_link_libraries(roe_cli_core PUBLIC ROE::Assets)
 target_compile_definitions(roe_cli_core PRIVATE ROE_CLI_HAS_ASSETS)
endif()
add_executable(roe apps/roe_cli/main.cpp)
target_link_libraries(roe PRIVATE ROE::Cli)
target_compile_features(roe PRIVATE cxx_std_20)

# Offscreen Metal screenshot (demo scene -> PNG, no window). This is how
# macOS CI produces a picture a human can look at; on machines without
# a Metal device it exits nonzero and writes nothing.
add_executable(roe_metal_screenshot apps/roe_metal_screenshot/main.cpp)
target_link_libraries(roe_metal_screenshot PRIVATE ROE::Renderer)
target_compile_features(roe_metal_screenshot PRIVATE cxx_std_20)

set(ROE_WARNING_TARGETS roe_core roe_scene roe_physics roe_audio roe_scripting roe_omnic roe_renderer roe_embedded roe_cli_core roe roe_metal_screenshot)
if(TARGET roe_assets)
 list(APPEND ROE_WARNING_TARGETS roe_assets)
 if(TARGET roe_metal_assets)
  list(APPEND ROE_WARNING_TARGETS roe_metal_assets)
 endif()
endif()
if(TARGET roe_vulkan)
 list(APPEND ROE_WARNING_TARGETS roe_vulkan)
endif()
if(TARGET roe_native_viewport)
 list(APPEND ROE_WARNING_TARGETS roe_native_viewport)
endif()
if(MSVC)
 foreach(target IN LISTS ROE_WARNING_TARGETS)
  target_compile_options(${target} PRIVATE /W4 /permissive- /utf-8)
 endforeach()
else()
 foreach(target IN LISTS ROE_WARNING_TARGETS)
  target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic)
 endforeach()
endif()

if(BUILD_TESTING)
 add_executable(roe_core_tests engine/tests/core_tests.cpp)
 target_link_libraries(roe_core_tests PRIVATE ROE::Core)
 target_compile_features(roe_core_tests PRIVATE cxx_std_20)
 add_test(NAME roe_core_tests COMMAND roe_core_tests)

 add_executable(roe_scene_tests engine/tests/scene_tests.cpp)
 target_link_libraries(roe_scene_tests PRIVATE ROE::Scene)
 target_include_directories(roe_scene_tests PRIVATE engine/config/include)
 target_compile_features(roe_scene_tests PRIVATE cxx_std_20)
 add_test(NAME roe_scene_tests COMMAND roe_scene_tests)

 add_executable(roe_renderer_tests engine/tests/renderer_tests.cpp)
 target_link_libraries(roe_renderer_tests PRIVATE ROE::Renderer)
 target_compile_features(roe_renderer_tests PRIVATE cxx_std_20)
 add_test(NAME roe_renderer_tests COMMAND roe_renderer_tests)

 add_executable(roe_camera_tests engine/tests/camera_tests.cpp)
 target_link_libraries(roe_camera_tests PRIVATE ROE::Renderer)
 target_compile_features(roe_camera_tests PRIVATE cxx_std_20)
 add_test(NAME roe_camera_tests COMMAND roe_camera_tests)

 add_executable(roe_scene_document_tests engine/tests/scene_document_tests.cpp)
 target_link_libraries(roe_scene_document_tests PRIVATE ROE::Scene)
 target_compile_features(roe_scene_document_tests PRIVATE cxx_std_20)
 add_test(NAME roe_scene_document_tests COMMAND roe_scene_document_tests)

 add_executable(roe_sprite_animation_tests engine/tests/sprite_animation_tests.cpp)
 target_link_libraries(roe_sprite_animation_tests PRIVATE ROE::Renderer)
 target_compile_features(roe_sprite_animation_tests PRIVATE cxx_std_20)
 add_test(NAME roe_sprite_animation_tests COMMAND roe_sprite_animation_tests)

 add_executable(roe_physics_tests engine/tests/physics_tests.cpp)
 target_link_libraries(roe_physics_tests PRIVATE ROE::Physics)
 target_compile_features(roe_physics_tests PRIVATE cxx_std_20)
 add_test(NAME roe_physics_tests COMMAND roe_physics_tests)

 add_executable(roe_sample_pin_game_tests engine/tests/sample_pin_game_tests.cpp)
 target_link_libraries(roe_sample_pin_game_tests PRIVATE ROE::Physics)
 target_compile_features(roe_sample_pin_game_tests PRIVATE cxx_std_20)
 # The sample scene attaches a .omni script; Play compiles and loads it,
 # so this process must export engine symbols for the script library.
 set_target_properties(roe_sample_pin_game_tests PROPERTIES ENABLE_EXPORTS ON)
 target_compile_definitions(roe_sample_pin_game_tests PRIVATE
   ROE_SAMPLE_PIN_GAME_PROJECT="${CMAKE_CURRENT_SOURCE_DIR}/examples/pin-push"
   ROE_SAMPLE_PIN_GAME_SCENE="${CMAKE_CURRENT_SOURCE_DIR}/examples/pin-push/Scenes/MainScene.roe.scene.json")
 add_test(NAME roe_sample_pin_game_tests COMMAND roe_sample_pin_game_tests)
 set_tests_properties(roe_sample_pin_game_tests PROPERTIES
   ENVIRONMENT "ROE_OMNI_INCLUDE=${CMAKE_CURRENT_SOURCE_DIR}/engine/scripting/include")

 add_executable(roe_omni_tests engine/tests/omni_tests.cpp)
 target_link_libraries(roe_omni_tests PRIVATE ROE::Scripting)
 target_compile_features(roe_omni_tests PRIVATE cxx_std_20)
 add_test(NAME roe_omni_tests COMMAND roe_omni_tests)

 # Proof game: game.omni is transpiled to C++ at build time by roe_omnic
 # and compiled into the test, so the script that ships is the script
 # that runs.
 add_custom_command(
   OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/generated/game.omni.cpp
   COMMAND ${CMAKE_COMMAND} -E make_directory ${CMAKE_CURRENT_BINARY_DIR}/generated
   COMMAND roe_omnic ${CMAKE_CURRENT_SOURCE_DIR}/examples/pin-push/Scripts/game.omni
           ${CMAKE_CURRENT_BINARY_DIR}/generated/game.omni.cpp Game
   DEPENDS roe_omnic ${CMAKE_CURRENT_SOURCE_DIR}/examples/pin-push/Scripts/game.omni
   COMMENT "Transpiling Omni Script proof game")
 add_executable(roe_omni_pin_game_tests engine/tests/omni_pin_game_tests.cpp
   ${CMAKE_CURRENT_BINARY_DIR}/generated/game.omni.cpp)
 target_link_libraries(roe_omni_pin_game_tests PRIVATE ROE::Physics ROE::Scripting)
 target_compile_features(roe_omni_pin_game_tests PRIVATE cxx_std_20)
 set_target_properties(roe_omni_pin_game_tests PROPERTIES ENABLE_EXPORTS ON)
 target_compile_definitions(roe_omni_pin_game_tests PRIVATE
   ROE_SAMPLE_PIN_GAME_PROJECT="${CMAKE_CURRENT_SOURCE_DIR}/examples/pin-push"
   ROE_SAMPLE_PIN_GAME_SCENE="${CMAKE_CURRENT_SOURCE_DIR}/examples/pin-push/Scenes/MainScene.roe.scene.json")
 add_test(NAME roe_omni_pin_game_tests COMMAND roe_omni_pin_game_tests)
 set_tests_properties(roe_omni_pin_game_tests PROPERTIES
   ENVIRONMENT "ROE_OMNI_INCLUDE=${CMAKE_CURRENT_SOURCE_DIR}/engine/scripting/include")

 add_executable(roe_cli_tests engine/tests/cli_tests.cpp)
 target_link_libraries(roe_cli_tests PRIVATE ROE::Cli)
 target_compile_features(roe_cli_tests PRIVATE cxx_std_20)
 if(TARGET roe_assets)
  target_compile_definitions(roe_cli_tests PRIVATE ROE_CLI_HAS_ASSETS)
 endif()
 add_test(NAME roe_cli_tests COMMAND roe_cli_tests)

 add_executable(roe_audio_tests engine/tests/audio_tests.cpp)
 target_link_libraries(roe_audio_tests PRIVATE ROE::Audio)
 target_compile_features(roe_audio_tests PRIVATE cxx_std_20)
 add_test(NAME roe_audio_tests COMMAND roe_audio_tests)

 # Play wiring: attached .omni transpiled/compiled/loaded at Play start,
 # play sound through the audio foundation. Needs exported symbols so
 # the script library can resolve engine calls from this process.
 if(UNIX)
  add_executable(roe_play_script_tests engine/tests/play_script_tests.cpp)
  target_link_libraries(roe_play_script_tests PRIVATE ROE::Physics)
  target_compile_features(roe_play_script_tests PRIVATE cxx_std_20)
  set_target_properties(roe_play_script_tests PROPERTIES ENABLE_EXPORTS ON)
  target_compile_definitions(roe_play_script_tests PRIVATE
    ROE_SAMPLE_PIN_GAME_PROJECT="${CMAKE_CURRENT_SOURCE_DIR}/examples/pin-push"
    ROE_SAMPLE_PIN_GAME_SCENE="${CMAKE_CURRENT_SOURCE_DIR}/examples/pin-push/Scenes/MainScene.roe.scene.json")
  add_test(NAME roe_play_script_tests COMMAND roe_play_script_tests)
  # The temp-project cases attach scripts outside the repo tree, so
  # header discovery must not depend on the test working directory.
  set_tests_properties(roe_play_script_tests PROPERTIES
    ENVIRONMENT "ROE_OMNI_INCLUDE=${CMAKE_CURRENT_SOURCE_DIR}/engine/scripting/include")
 endif()

 add_executable(roe_swapchain_selection_tests engine/tests/swapchain_selection_tests.cpp)
 target_include_directories(roe_swapchain_selection_tests PRIVATE engine/renderer/vulkan/include)
 target_compile_features(roe_swapchain_selection_tests PRIVATE cxx_std_20)
 add_test(NAME roe_swapchain_selection_tests COMMAND roe_swapchain_selection_tests)

 if(TARGET roe_assets)
  add_executable(roe_asset_importer_tests engine/tests/asset_importer_tests.cpp)
  target_link_libraries(roe_asset_importer_tests PRIVATE ROE::Assets)
  target_compile_features(roe_asset_importer_tests PRIVATE cxx_std_20)
  add_test(NAME roe_asset_importer_tests COMMAND roe_asset_importer_tests)
 endif()

 if(TARGET roe_vulkan)
  add_executable(roe_vulkan_tests engine/tests/vulkan_tests.cpp)
  target_link_libraries(roe_vulkan_tests PRIVATE ROE::Vulkan ROE::Renderer)
  target_compile_features(roe_vulkan_tests PRIVATE cxx_std_20)
  add_test(NAME roe_vulkan_tests COMMAND roe_vulkan_tests)
  set_tests_properties(roe_vulkan_tests PROPERTIES SKIP_RETURN_CODE 77)
 endif()

 if(TARGET roe_vulkan_assets)
  add_executable(roe_vulkan_asset_tests engine/tests/vulkan_asset_tests.cpp)
  target_link_libraries(roe_vulkan_asset_tests PRIVATE ROE::VulkanAssets)
  target_compile_features(roe_vulkan_asset_tests PRIVATE cxx_std_20)
  add_test(NAME roe_vulkan_asset_tests COMMAND roe_vulkan_asset_tests)
  set_tests_properties(roe_vulkan_asset_tests PROPERTIES SKIP_RETURN_CODE 77)
 endif()

 if(TARGET roe_metal_assets)
  add_executable(roe_metal_asset_tests engine/tests/metal_asset_tests.cpp)
  target_link_libraries(roe_metal_asset_tests PRIVATE ROE::MetalAssets)
  target_compile_features(roe_metal_asset_tests PRIVATE cxx_std_20)
  add_test(NAME roe_metal_asset_tests COMMAND roe_metal_asset_tests)
 endif()

 add_executable(roe_tonemap_tests engine/tests/tonemap_tests.cpp)
 target_link_libraries(roe_tonemap_tests PRIVATE ROE::Renderer)
 target_compile_features(roe_tonemap_tests PRIVATE cxx_std_20)
 add_test(NAME roe_tonemap_tests COMMAND roe_tonemap_tests)

 add_executable(roe_post_process_tests engine/tests/post_process_tests.cpp)
 target_link_libraries(roe_post_process_tests PRIVATE ROE::Renderer)
 target_compile_features(roe_post_process_tests PRIVATE cxx_std_20)
 add_test(NAME roe_post_process_tests COMMAND roe_post_process_tests)

 add_executable(roe_pbr_tests engine/tests/pbr_tests.cpp)
 target_link_libraries(roe_pbr_tests PRIVATE ROE::Renderer)
 target_compile_features(roe_pbr_tests PRIVATE cxx_std_20)
 add_test(NAME roe_pbr_tests COMMAND roe_pbr_tests)

 # Build targets (linux/windows/mac/android/web/iphone/ipad generation).
 add_executable(roe_metal_tests engine/tests/metal_tests.cpp)
 target_link_libraries(roe_metal_tests PRIVATE ROE::Renderer ROE::Embedded)
 target_compile_features(roe_metal_tests PRIVATE cxx_std_20)
 add_test(NAME roe_metal_tests COMMAND roe_metal_tests)

 add_executable(roe_build_target_tests engine/tests/build_target_tests.cpp)
 target_link_libraries(roe_build_target_tests PRIVATE ROE::Cli)
 target_compile_features(roe_build_target_tests PRIVATE cxx_std_20)
 add_test(NAME roe_build_target_tests COMMAND roe_build_target_tests)

 # Omni-GI foundation (v0.8): probe layer + compositing CPU reference and
 # the four test-scene metrics. GPU integration is not in this slice.
 add_executable(roe_omni_gi_tests engine/tests/omni_gi_tests.cpp)
 target_link_libraries(roe_omni_gi_tests PRIVATE ROE::Renderer)
 target_compile_features(roe_omni_gi_tests PRIVATE cxx_std_20)
 add_test(NAME roe_omni_gi_tests COMMAND roe_omni_gi_tests)

 # Omni-GI probe measurement (v0.8): direction set, scene query shape,
 # accumulation and per-frame ray budget. GPU queries are not in yet.
 add_executable(roe_omni_gi_measure_tests engine/tests/omni_gi_measure_tests.cpp)
 target_link_libraries(roe_omni_gi_measure_tests PRIVATE ROE::Renderer)
 target_compile_features(roe_omni_gi_measure_tests PRIVATE cxx_std_20)
 add_test(NAME roe_omni_gi_measure_tests COMMAND roe_omni_gi_measure_tests)

 # Omni-GI on screen (v0.8): CPU reference composite mirrored by the
 # Vulkan composite shader; GPU measurement is not in yet.
 add_executable(roe_omni_gi_screen_tests engine/tests/omni_gi_screen_tests.cpp)
 target_link_libraries(roe_omni_gi_screen_tests PRIVATE ROE::Renderer)
 target_compile_features(roe_omni_gi_screen_tests PRIVATE cxx_std_20)
 add_test(NAME roe_omni_gi_screen_tests COMMAND roe_omni_gi_screen_tests)

 # Omni-GI automatic loop (v0.8): auto placement, analytic scene query,
 # budgeted per-frame measurement feeding the screen composite.
 add_executable(roe_omni_gi_auto_tests engine/tests/omni_gi_auto_tests.cpp)
 target_link_libraries(roe_omni_gi_auto_tests PRIVATE ROE::Renderer)
 target_compile_features(roe_omni_gi_auto_tests PRIVATE cxx_std_20)
 add_test(NAME roe_omni_gi_auto_tests COMMAND roe_omni_gi_auto_tests)

 # Omni-GI quality (v0.8): directional bounce, six axis wall distances,
 # multi-bounce feedback under the same budgets.
 add_executable(roe_omni_gi_quality_tests engine/tests/omni_gi_quality_tests.cpp)
 target_link_libraries(roe_omni_gi_quality_tests PRIVATE ROE::Renderer)
 target_compile_features(roe_omni_gi_quality_tests PRIVATE cxx_std_20)
 add_test(NAME roe_omni_gi_quality_tests COMMAND roe_omni_gi_quality_tests)
endif()
