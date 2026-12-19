cmake_minimum_required(VERSION 3.20)
project(bmod CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

add_library(bmod_gltf STATIC src/gltf_loader.cpp)
target_include_directories(bmod_gltf PUBLIC src third_party)

if(CMAKE_SYSTEM_NAME STREQUAL "WindowsStore")
  # Xbox (UWP). Os shaders compilados vêm de generated/ (fxc roda no workflow).
  add_executable(bmod WIN32 src/uwp_main.cpp src/renderer.cpp)
  target_include_directories(bmod PRIVATE generated)
  target_link_libraries(bmod PRIVATE bmod_gltf d3d11 dxgi)
  target_compile_options(bmod PRIVATE /EHsc /permissive- /utf-8)
else()
  # ferramenta de linha de comando (Termux/Linux)
  add_executable(bmod_inspect src/inspect.cpp)
  target_link_libraries(bmod_inspect PRIVATE bmod_gltf)
endif()
