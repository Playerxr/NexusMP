cmake_minimum_required(VERSION 3.22)
project(nexus_android_jni LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Reuse the exact platform-independent NexusMP Engine, Server & Lua 5.4 libraries from the repository root
set(NEXUS_BUILD_EXECUTABLES OFF CACHE BOOL "Build engine libraries only for Android NDK" FORCE)
add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/../../../../.. ${CMAKE_CURRENT_BINARY_DIR}/nexus_root)

add_library(nexus_android SHARED
    nexus_gles_renderer.cpp
    nexus_jni_bridge.cpp
)

find_library(ANDROID_LOG_LIB log)
find_library(ANDROID_CORE_LIB android)
find_library(GLES3_LIB GLESv3)

target_link_libraries(nexus_android
    PRIVATE
        nexus_server_lib
        nexus_net
        nexus_ui
        nexus_scripting
        nexus_config
        nexus_render
        nexus_core
        ${ANDROID_LOG_LIB}
        ${ANDROID_CORE_LIB}
        ${GLES3_LIB}
)
