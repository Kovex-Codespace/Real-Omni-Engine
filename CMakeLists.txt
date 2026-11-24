cmake_minimum_required(VERSION 3.20)
project(RealOmniEngine VERSION 0.3.0 LANGUAGES CXX)

include(CTest)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

add_library(roe_core SHARED
    engine/core/src/roe_core.cpp
    engine/core/src/roe_c_api.cpp
)
add_library(ROE::Core ALIAS roe_core)

target_include_directories(roe_core
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/engine/core/include>
)
target_compile_features(roe_core PUBLIC cxx_std_20)

if(MSVC)
    target_compile_options(roe_core PRIVATE /W4 /permissive-)
else()
    target_compile_options(roe_core PRIVATE -Wall -Wextra -Wpedantic)
endif()

if(BUILD_TESTING)
    add_executable(roe_core_tests engine/tests/core_tests.cpp)
    target_link_libraries(roe_core_tests PRIVATE ROE::Core)
    target_compile_features(roe_core_tests PRIVATE cxx_std_20)
    add_test(NAME roe_core_tests COMMAND roe_core_tests)
endif()
