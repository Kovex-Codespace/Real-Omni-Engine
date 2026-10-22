cmake_minimum_required(VERSION 3.16)
project(RealOmniEngine LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# C++の共有ライブラリ（libroe_core.so）を作成
add_library(roe_core SHARED
    core/src/roe_core.cpp
)

target_include_directories(roe_core PUBLIC
    core/include
)
