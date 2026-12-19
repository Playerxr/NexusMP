# =============================================================================
# mta_port — Véritable adaptation CMake de upstream/mtasa-blue (GNU GPLv3)
# Cibles : Linux (x86_64/arm64), module drop-in net.so, et Android NDK (arm64-v8a/x86_64)
# =============================================================================

get_filename_component(NEXUS_REPO_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/.." ABSOLUTE)
set(MTA_BLUE_DIR "${NEXUS_REPO_ROOT}/upstream/mtasa-blue")

if(NOT EXISTS "${MTA_BLUE_DIR}/Shared/sdk/SharedUtil.h")
    message(FATAL_ERROR
        "Le sous-module upstream/mtasa-blue est absent ! "
        "Exécutez : git submodule update --init --recursive")
endif()

# Position-independent code pour permettre l'inclusion dans libmta_android_core.so et net.so
set(CMAKE_POSITION_INDEPENDENT_CODE ON)

# 1. MTA Vendor: Openwall Blowfish/bcrypt (portable C, BF_ASM=0 pour x64 & ARM64)
add_library(mta_bcrypt STATIC
    "${MTA_BLUE_DIR}/vendor/bcrypt/crypt_blowfish.c"
    "${MTA_BLUE_DIR}/vendor/bcrypt/crypt_gensalt.c"
    "${MTA_BLUE_DIR}/vendor/bcrypt/wrapper.c"
)
target_compile_definitions(mta_bcrypt PRIVATE BF_ASM=0)
target_include_directories(mta_bcrypt SYSTEM PUBLIC "${MTA_BLUE_DIR}/vendor")
if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(mta_bcrypt PRIVATE -w)
endif()

# 2. MTA Vendor: TinyXML-2
add_library(mta_tinyxml2 STATIC
    "${MTA_BLUE_DIR}/vendor/tinyxml2/tinyxml2.cpp"
)
target_include_directories(mta_tinyxml2 SYSTEM PUBLIC "${MTA_BLUE_DIR}/vendor/tinyxml2")
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(mta_tinyxml2 PRIVATE -w)
endif()

# 3. MTA Vendor: Véritable VM Lua 5.1.5 de MTA:SA (avec lutf8lib.c)
file(GLOB MTA_LUA51_SOURCES CONFIGURE_DEPENDS "${MTA_BLUE_DIR}/vendor/lua/src/*.c")
add_library(mta_lua51 STATIC ${MTA_LUA51_SOURCES})
target_include_directories(mta_lua51 SYSTEM PUBLIC
    "${MTA_BLUE_DIR}/vendor/lua/src"
    "${MTA_BLUE_DIR}/vendor"
)
if(UNIX AND NOT ANDROID)
    target_link_libraries(mta_lua51 PUBLIC m dl)
elseif(ANDROID)
    target_link_libraries(mta_lua51 PUBLIC m)
    # Lua 5.1.5 stocke les octets TString juste après `union TString` (`(ts) + 1`),
    # ce qui fait calculer __builtin_object_size(..., 1) == 0 par Clang NDK _FORTIFY_SOURCE=2
    # et déclenche `FORTIFY: strchr: prevented read past end of buffer` dans lgc.c sur Android 15.
    target_compile_options(mta_lua51 PRIVATE -U_FORTIFY_SOURCE -D_FORTIFY_SOURCE=0)
endif()
if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(mta_lua51 PRIVATE -w)
endif()

# 4. MTA Shared/XML + SharedUtil (Single ODR via CXMLImpl.cpp -> SharedUtil.hpp)
add_library(mta_xml STATIC
    "${MTA_BLUE_DIR}/Shared/XML/CXMLArray.cpp"
    "${MTA_BLUE_DIR}/Shared/XML/CXMLAttributeImpl.cpp"
    "${MTA_BLUE_DIR}/Shared/XML/CXMLAttributesImpl.cpp"
    "${MTA_BLUE_DIR}/Shared/XML/CXMLFileImpl.cpp"
    "${MTA_BLUE_DIR}/Shared/XML/CXMLImpl.cpp"
    "${MTA_BLUE_DIR}/Shared/XML/CXMLNodeImpl.cpp"
    "${MTA_BLUE_DIR}/Shared/XML/XML.cpp"
)
target_compile_features(mta_xml PUBLIC cxx_std_20)
target_include_directories(mta_xml PRIVATE "${MTA_BLUE_DIR}/Shared/XML")
target_include_directories(mta_xml SYSTEM PUBLIC
    "${MTA_BLUE_DIR}/Shared/sdk"
    "${MTA_BLUE_DIR}/vendor/tinyxml2"
    "${MTA_BLUE_DIR}/vendor"
)
target_link_libraries(mta_xml PUBLIC mta_tinyxml2 mta_bcrypt)
if(UNIX AND NOT ANDROID)
    target_link_libraries(mta_xml PUBLIC pthread rt)
endif()
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(mta_xml PRIVATE -w)
endif()

# 5. MTA Shared/mods/deathmatch/logic (CZoneNames, CIdArray, CStringName)
add_library(mta_shared_logic STATIC
    "${MTA_BLUE_DIR}/Shared/mods/deathmatch/logic/CZoneNames.cpp"
    "${MTA_BLUE_DIR}/Shared/mods/deathmatch/logic/CIdArray.cpp"
    "${MTA_BLUE_DIR}/Shared/mods/deathmatch/logic/CStringName.cpp"
)
target_compile_features(mta_shared_logic PUBLIC cxx_std_20)
target_include_directories(mta_shared_logic PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/compat_inc")
target_include_directories(mta_shared_logic SYSTEM PUBLIC
    "${MTA_BLUE_DIR}/Shared/mods/deathmatch/logic"
    "${MTA_BLUE_DIR}/Shared/sdk"
    "${MTA_BLUE_DIR}/vendor"
)
target_link_libraries(mta_shared_logic PUBLIC mta_xml mta_lua51)
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(mta_shared_logic PRIVATE -w)
endif()

# 6. Adaptation ISO C++20 à la volée de Client/sdk/game/{CGame,CEntity,CPhysical,CVehicle}.h
#    (Sans modifier le sous-module upstream/mtasa-blue)
set(MTA_COMPAT_SDK_DIR "${CMAKE_CURRENT_BINARY_DIR}/compat_sdk")
file(MAKE_DIRECTORY "${MTA_COMPAT_SDK_DIR}/game")

file(READ "${MTA_BLUE_DIR}/Client/sdk/game/CGame.h" _MTA_CGAME_H)
string(REPLACE "#include \"Common.h\"" "#include <game/Common.h>" _MTA_CGAME_H "${_MTA_CGAME_H}")
string(REPLACE "#include \"CWeaponInfo.h\"" "#include <game/CWeaponInfo.h>" _MTA_CGAME_H "${_MTA_CGAME_H}")
string(REPLACE "enum eEntityType;" "enum eEntityType : int;" _MTA_CGAME_H "${_MTA_CGAME_H}")
string(REPLACE "enum ePedPieceTypes;" "enum ePedPieceTypes : int;" _MTA_CGAME_H "${_MTA_CGAME_H}")
string(REPLACE "class __declspec(novtable) CGame" "class CGame" _MTA_CGAME_H "${_MTA_CGAME_H}")
file(WRITE "${MTA_COMPAT_SDK_DIR}/game/CGame.h" "${_MTA_CGAME_H}")

file(READ "${MTA_BLUE_DIR}/Client/sdk/game/CEntity.h" _MTA_CENTITY_H)
string(REPLACE "#include \"Common.h\"" "#include <game/Common.h>" _MTA_CENTITY_H "${_MTA_CENTITY_H}")
string(REPLACE "enum eBone;" "enum eBone : int;" _MTA_CENTITY_H "${_MTA_CENTITY_H}")
string(REPLACE "enum eEntityType\r\n{" "enum eEntityType : int\n{" _MTA_CENTITY_H "${_MTA_CENTITY_H}")
string(REPLACE "enum eEntityType\n{" "enum eEntityType : int\n{" _MTA_CENTITY_H "${_MTA_CENTITY_H}")
file(WRITE "${MTA_COMPAT_SDK_DIR}/game/CEntity.h" "${_MTA_CENTITY_H}")

file(READ "${MTA_BLUE_DIR}/Client/sdk/game/CPhysical.h" _MTA_CPHYSICAL_H)
string(REPLACE "#include \"CEntity.h\"" "#include <game/CEntity.h>" _MTA_CPHYSICAL_H "${_MTA_CPHYSICAL_H}")
file(WRITE "${MTA_COMPAT_SDK_DIR}/game/CPhysical.h" "${_MTA_CPHYSICAL_H}")

file(READ "${MTA_BLUE_DIR}/Client/sdk/game/CVehicle.h" _MTA_CVEHICLE_H)
string(REPLACE "#include \"Common.h\"" "#include <game/Common.h>" _MTA_CVEHICLE_H "${_MTA_CVEHICLE_H}")
string(REPLACE "#include \"CPhysical.h\"" "#include <game/CPhysical.h>" _MTA_CVEHICLE_H "${_MTA_CVEHICLE_H}")
string(REPLACE "#include \"CWeaponInfo.h\"" "#include <game/CWeaponInfo.h>" _MTA_CVEHICLE_H "${_MTA_CVEHICLE_H}")
string(REPLACE "#include \"CDamageManager.h\"" "#include <game/CDamageManager.h>" _MTA_CVEHICLE_H "${_MTA_CVEHICLE_H}")
file(WRITE "${MTA_COMPAT_SDK_DIR}/game/CVehicle.h" "${_MTA_CVEHICLE_H}")

# 7. Implémentation Open-Source GPLv3 des interfaces réseau MTA (NetBitStreamInterface, CNet, CNetServer)
add_library(mta_net_open STATIC
    net/src/open_bitstream.cpp
    net/src/open_client_net.cpp
    net/src/open_server_net.cpp
)
target_compile_features(mta_net_open PUBLIC cxx_std_20)
target_include_directories(mta_net_open PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/net/include"
)
target_include_directories(mta_net_open SYSTEM PUBLIC
    "${MTA_COMPAT_SDK_DIR}"
    "${MTA_BLUE_DIR}/Shared/sdk"
    "${MTA_BLUE_DIR}/Client/sdk"
    "${MTA_BLUE_DIR}/Server/sdk"
    "${MTA_BLUE_DIR}/vendor"
)
target_link_libraries(mta_net_open PUBLIC mta_xml)
if(WIN32)
    target_link_libraries(mta_net_open PUBLIC ws2_32)
endif()

# 8. Module partagé drop-in net.so open-source GPLv3 pour le serveur officiel mta-server64 (Linux)
if(UNIX AND NOT ANDROID AND NOT NEXUS_ENABLE_SANITIZERS)
    add_library(mta_open_net_so SHARED
        net/src/open_net_server_module.cpp
        net/src/open_server_net.cpp
        net/src/open_bitstream.cpp
        net/src/open_net_shared_util_tu.cpp
    )
    set_target_properties(mta_open_net_so PROPERTIES
        PREFIX ""
        OUTPUT_NAME "net"
        CXX_VISIBILITY_PRESET hidden
        VISIBILITY_INLINES_HIDDEN ON
    )
    target_compile_features(mta_open_net_so PRIVATE cxx_std_20)
    target_include_directories(mta_open_net_so PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/net/include"
    )
    target_include_directories(mta_open_net_so SYSTEM PRIVATE
        "${MTA_BLUE_DIR}/Shared/sdk"
        "${MTA_BLUE_DIR}/Server/sdk"
        "${MTA_BLUE_DIR}/vendor"
    )
    target_link_libraries(mta_open_net_so PRIVATE mta_bcrypt pthread rt)
    target_link_options(mta_open_net_so PRIVATE "-Wl,--exclude-libs,ALL")
    set_source_files_properties(net/src/open_net_shared_util_tu.cpp PROPERTIES COMPILE_OPTIONS "-w")
endif()

# 9. Module Open-Source RenderWare 3.6 (IMG v2, IDE, IPL texte/binaire, DFF PC/Mobile, TexDB/TXD DXT, IFP ANP3)
add_library(mta_renderware STATIC
    renderware/src/rw_path_util.cpp
    renderware/src/img_archive.cpp
    renderware/src/ide_ipl_loader.cpp
    renderware/src/dff_parser.cpp
    renderware/src/texdb_reader.cpp
    renderware/src/ifp_loader.cpp
    renderware/src/rw_world_streamer.cpp
)
target_compile_features(mta_renderware PUBLIC cxx_std_20)
target_include_directories(mta_renderware PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/renderware/include"
)

# 10. Couche d'adaptation Android pour Client/sdk/game/CGame.h
add_library(mta_game_android STATIC
    game_android/src/android_game_backend.cpp
)
target_compile_features(mta_game_android PUBLIC cxx_std_20)
target_include_directories(mta_game_android PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/game_android/include"
)
target_include_directories(mta_game_android SYSTEM PUBLIC
    "${MTA_COMPAT_SDK_DIR}"
    "${MTA_BLUE_DIR}/Client/sdk"
    "${MTA_BLUE_DIR}/Shared/sdk"
    "${MTA_BLUE_DIR}/Shared/mods/deathmatch/logic"
    "${MTA_BLUE_DIR}/vendor"
)
target_link_libraries(mta_game_android PUBLIC mta_renderware mta_shared_logic mta_net_open mta_xml mta_lua51)

# 10. Portage réel de upstream/mtasa-blue/Client/mods/deathmatch/logic/
#     10a) Sources amont non modifiées (CEvents.cpp, CElementArray.cpp)
add_library(mta_upstream_client_base STATIC
    "${MTA_BLUE_DIR}/Client/mods/deathmatch/logic/CEvents.cpp"
    "${MTA_BLUE_DIR}/Client/mods/deathmatch/logic/CElementArray.cpp"
)
target_compile_features(mta_upstream_client_base PUBLIC cxx_std_20)
target_compile_definitions(mta_upstream_client_base PUBLIC SHARED_UTIL_WITH_FAST_HASH_MAP=1)
target_include_directories(mta_upstream_client_base PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/client_logic/compat_inc"
)
target_include_directories(mta_upstream_client_base SYSTEM PUBLIC
    "${MTA_BLUE_DIR}/Client/mods/deathmatch/logic"
    "${MTA_BLUE_DIR}/Shared/sdk"
    "${MTA_BLUE_DIR}/vendor/sparsehash/src"
    "${MTA_BLUE_DIR}/vendor"
)
target_link_libraries(mta_upstream_client_base PUBLIC mta_xml)
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(mta_upstream_client_base PRIVATE -w)
endif()

#     10b) Logique client portable (Arbre d'éléments, Lua 5.1.5, Ressources, Session Protocole MTA)
add_library(mta_client_logic STATIC
    client_logic/src/client_element.cpp
    client_logic/src/client_lua_manager.cpp
    client_logic/src/client_resource_manager.cpp
    client_logic/src/mta_client_session.cpp
)
target_compile_features(mta_client_logic PUBLIC cxx_std_20)
target_include_directories(mta_client_logic PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/client_logic/include"
)
target_link_libraries(mta_client_logic PUBLIC
    mta_upstream_client_base
    mta_game_android
    mta_shared_logic
    mta_net_open
    mta_xml
    mta_lua51
)

# 12. Outils CLI (mta_client_cli, mta_rw_probe) & suite de tests automatisés
if(NEXUS_BUILD_EXECUTABLES AND NOT ANDROID)
    add_executable(mta_client_cli tools/mta_client_cli.cpp)
    target_compile_features(mta_client_cli PRIVATE cxx_std_20)
    target_link_libraries(mta_client_cli PRIVATE mta_client_logic)

    add_executable(mta_rw_probe tools/mta_rw_probe.cpp)
    target_compile_features(mta_rw_probe PRIVATE cxx_std_20)
    target_link_libraries(mta_rw_probe PRIVATE mta_renderware)

    add_executable(mta_port_tests
        tests/mta_port_tests.cpp
        tests/mta_net_server_harness.cpp
    )
    target_compile_features(mta_port_tests PRIVATE cxx_std_20)
    target_link_libraries(mta_port_tests PRIVATE mta_client_logic mta_renderware)
    add_test(NAME MtaBlueRealPortSuite COMMAND mta_port_tests WORKING_DIRECTORY "${NEXUS_REPO_ROOT}")
endif()
