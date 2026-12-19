cmake_minimum_required(VERSION 3.22)
project(nexus_android_jni LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Charge la racine du projet (mta_port basé sur upstream/mtasa-blue + modules de profils/UI découplés)
set(NEXUS_BUILD_EXECUTABLES OFF CACHE BOOL "Build native libraries only for Android NDK" FORCE)
add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/../../../../.. ${CMAKE_CURRENT_BINARY_DIR}/nexus_root)

find_library(ANDROID_LOG_LIB log)
find_library(ANDROID_CORE_LIB android)
find_library(GLESV3_LIB GLESv3)

# 1. VÉRITABLE COEUR MTA:SA PORTÉ POUR ANDROID (upstream/mtasa-blue — GPLv3)
#    Inclut le moteur RenderWare open-source OpenGL ES 3.0 (IMG/IDE/IPL/DFF/TexDB)
#    et la logique client MTA (CEvents, CElementIDs, Lua 5.1, MtaClientSession).
#    Symboles internes (dont Lua 5.1 MTA) isolés via --exclude-libs,ALL.
add_library(mta_android_core SHARED
    mta_android_jni.cpp
    rw_gles_world_renderer.cpp
)
target_link_libraries(mta_android_core
    PRIVATE
        mta_client_logic
        mta_game_android
        mta_renderware
        mta_net_open
        mta_shared_logic
        mta_xml
        mta_lua51
        ${GLESV3_LIB}
        ${ANDROID_LOG_LIB}
        ${ANDROID_CORE_LIB}
)
target_link_options(mta_android_core PRIVATE "-Wl,--exclude-libs,ALL")

# 2. Pont JNI des prototypes UI mobiles & Profils multi-serveurs (sans ville cubique GLES)
add_library(nexus_android SHARED
    nexus_jni_bridge.cpp
)
target_link_libraries(nexus_android
    PRIVATE
        nexus_server_lib
        nexus_net
        nexus_ui
        nexus_scripting
        nexus_config
        nexus_core
        ${ANDROID_LOG_LIB}
        ${ANDROID_CORE_LIB}
)
target_link_options(nexus_android PRIVATE "-Wl,--exclude-libs,ALL")
