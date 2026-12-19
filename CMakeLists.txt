cmake_minimum_required(VERSION 3.20)
project(NexusMP VERSION 0.1.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(NEXUS_BUILD_EXECUTABLES "Build standalone server, headless simulator, and test suite" ON)
option(NEXUS_ENABLE_SANITIZERS "Enable ASan/UBSan on GCC/Clang for CI verification" OFF)

if(NEXUS_ENABLE_SANITIZERS AND (CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang") AND NOT ANDROID)
    add_compile_options(-fsanitize=address,undefined -fno-omit-frame-pointer -g)
    add_link_options(-fsanitize=address,undefined)
endif()

# 1. Embedded Lua 5.4 (MIT License, Pure ANSI C)
file(GLOB LUA54_SOURCES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/third_party/lua54/*.c")
add_library(lua54 STATIC ${LUA54_SOURCES})
target_include_directories(lua54 PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/third_party/lua54")
if(UNIX AND NOT ANDROID)
    target_link_libraries(lua54 PUBLIC m dl)
elseif(ANDROID)
    # Évite le faux positif Bionic FORTIFY sur le stockage interne TString de Lua sous Android NDK 27
    target_compile_options(lua54 PRIVATE -U_FORTIFY_SOURCE -D_FORTIFY_SOURCE=0)
endif()

# 2. [A] CORE ENGINE (C++20 Platform-Independent)
add_library(nexus_core STATIC
    engine/core/src/sha256.cpp
    engine/core/src/element_tree.cpp
    engine/core/src/event_bus.cpp
    engine/core/src/permissions.cpp
    engine/core/src/interaction_engine.cpp
)
target_include_directories(nexus_core PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/engine/core/include")

# 3. [E] CONFIGURATION & PROFILE ENGINE (JSON + MTA XML/ACL)
add_library(nexus_config STATIC
    engine/config/src/json.cpp
    engine/config/src/xml_lite.cpp
    engine/config/src/acl_loader.cpp
    engine/config/src/server_profile.cpp
)
target_include_directories(nexus_config PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/engine/config/include")
target_link_libraries(nexus_config PUBLIC nexus_core)

# 4. [A/7] SCRIPTING & RESOURCE ENGINE (Lua 5.4 Sandbox)
add_library(nexus_scripting STATIC
    engine/scripting/src/script_runtime.cpp
    engine/scripting/src/resource_manager.cpp
)
target_include_directories(nexus_scripting PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/engine/scripting/include")
target_link_libraries(nexus_scripting PUBLIC nexus_core nexus_config lua54)

# 5. [D] UI ENGINE & RADIAL MENU ENGINE
add_library(nexus_ui STATIC
    engine/ui/src/radial_menu.cpp
)
target_include_directories(nexus_ui PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/engine/ui/include")
target_link_libraries(nexus_ui PUBLIC nexus_core nexus_config)

# 5b. 3D RENDER MATH & GLTF 2.0 LOADER (Platform-Independent)
add_library(nexus_render STATIC
    engine/render/src/gltf_loader.cpp
)
target_include_directories(nexus_render PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/engine/render/include")
target_link_libraries(nexus_render PUBLIC nexus_core nexus_config)

# 6. NETWORK TRANSPORT & SHARED CLIENT RUNTIME
add_library(nexus_net STATIC
    engine/net/src/udp_transport.cpp
    engine/net/src/game_client.cpp
)
target_include_directories(nexus_net PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/engine/net/include")
target_link_libraries(nexus_net PUBLIC nexus_core nexus_config nexus_scripting nexus_ui)
if(WIN32)
    target_link_libraries(nexus_net PUBLIC ws2_32)
endif()

# 7. [C] DEDICATED MULTIPLAYER SERVER LIBRARY
add_library(nexus_server_lib STATIC
    server/src/dedicated_server.cpp
)
target_include_directories(nexus_server_lib PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/server/include")
target_link_libraries(nexus_server_lib PUBLIC nexus_core nexus_config nexus_scripting nexus_net)

# 8. STANDALONE EXECUTABLES & AUTOMATED TESTS (Host Windows / Linux)
if(NEXUS_BUILD_EXECUTABLES AND NOT ANDROID)
    add_executable(nexus_server server/src/main.cpp)
    target_link_libraries(nexus_server PRIVATE nexus_server_lib)

    add_executable(nexus_client_sim client_headless/src/main.cpp)
    target_link_libraries(nexus_client_sim PRIVATE nexus_server_lib nexus_net)

    enable_testing()
    add_executable(nexus_tests tests/test_suite.cpp)
    target_link_libraries(nexus_tests PRIVATE nexus_server_lib nexus_net nexus_render)
    add_test(NAME NexusEngineFullSuite COMMAND nexus_tests WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
endif()

# 9. VÉRITABLE PORTAGE MTA:SA (upstream/mtasa-blue — GPLv3)
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/upstream/mtasa-blue/Shared/sdk/SharedUtil.h")
    add_subdirectory(mta_port)
else()
    message(WARNING "Sous-module upstream/mtasa-blue non initialisé : cible mta_port ignorée.")
endif()
