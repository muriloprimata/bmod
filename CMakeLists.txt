cmake_minimum_required(VERSION 3.20)
project(bmod CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

include(FetchContent)
set(JPH_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(JPH_BUILD_VIEWER OFF CACHE BOOL "" FORCE)
set(JPH_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(TARGET_SAMPLES OFF CACHE BOOL "" FORCE)
set(TARGET_UNIT_TESTS OFF CACHE BOOL "" FORCE)
set(TARGET_VIEWER OFF CACHE BOOL "" FORCE)
set(JPH_OBJECT_LAYER_BITS 16 CACHE STRING "" FORCE)
FetchContent_Declare(
  Jolt
  GIT_REPOSITORY https://github.com/jrouwe/JoltPhysics.git
  GIT_TAG v5.5.0
  SOURCE_SUBDIR "Build"
)
set(USE_STATIC_MSVC_RUNTIME_LIBRARY OFF CACHE BOOL "" FORCE)
FetchContent_MakeAvailable(Jolt)
set_property(DIRECTORY ${CMAKE_CURRENT_BINARY_DIR} PROPERTY VS_STARTUP_PROJECT bmod)

add_library(bmod_gltf STATIC src/gltf_loader.cpp)
target_include_directories(bmod_gltf PUBLIC src third_party)
if(MSVC)
  target_compile_definitions(bmod_gltf PUBLIC _CRT_SECURE_NO_WARNINGS)
  target_compile_options(bmod_gltf PRIVATE /sdl- /utf-8)
endif()

if(CMAKE_SYSTEM_NAME STREQUAL "WindowsStore")
  add_executable(bmod WIN32 src/uwp_main.cpp src/renderer.cpp src/physics.cpp)
  target_include_directories(bmod PRIVATE generated src)
  target_link_libraries(bmod PRIVATE bmod_gltf Jolt d3d11 dxgi)
  target_include_directories(bmod PRIVATE ${jolt_SOURCE_DIR})
  target_compile_options(bmod PRIVATE /EHsc /permissive- /utf-8 /sdl-)
else()
  add_executable(bmod_inspect src/inspect.cpp)
  target_link_libraries(bmod_inspect PRIVATE bmod_gltf)
endif()
