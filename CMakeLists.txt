cmake_minimum_required(VERSION 3.24)
project(rgb_vs_causal_3d_bench LANGUAGES C CXX)

set(CMAKE_C_STANDARD 23)
set(CMAKE_C_EXTENSIONS OFF)
set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")

find_package(Reify 0.3 CONFIG REQUIRED COMPONENTS core sim ui audio)

reify_game_plugin(
  NAME rgb_vs_causal_3d_bench
  MODULES core sim ui audio
  SOURCES src/bench_scene_v3.cpp
)
