# RSSaves: RuneSchema's bundled character-save plugin (formerly the standalone J4SSaves mod).
# Included twice:
#  - from source/raw (the universal build, where the UE4SS target exists): builds the plugin DLL;
#  - from source/raw/core (the contract-test build): builds the save store and its tests.

add_library(RSSavesStore STATIC
    src/Store.cpp src/GamePassCarry.cpp src/GamePassTransfer.cpp src/NativeLoad.cpp src/SkillRetention.cpp src/LoadoutRetry.cpp src/BypassRestore.cpp)
target_include_directories(RSSavesStore PUBLIC src "${CMAKE_CURRENT_SOURCE_DIR}/../shared")
target_compile_features(RSSavesStore PUBLIC cxx_std_23)
target_compile_definitions(RSSavesStore PUBLIC _SILENCE_CXX20_U8PATH_DEPRECATION_WARNING)
target_link_libraries(RSSavesStore PUBLIC winsqlite3 nlohmann_json::nlohmann_json bcrypt shell32 ole32)
set_target_properties(RSSavesStore PROPERTIES MSVC_RUNTIME_LIBRARY MultiThreadedDLL)

if(TARGET UE4SS)
    add_library(RSSavesPlugin SHARED
        src/Bridge.cpp src/NativeLoadHook.cpp src/SteamCloudPreview.cpp src/GamePassCloudPreview.cpp)
    set_target_properties(RSSavesPlugin PROPERTIES OUTPUT_NAME "RSSaves" RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}")
    target_include_directories(RSSavesPlugin PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/../raw/include" "${CMAKE_CURRENT_SOURCE_DIR}/../shared")
    target_compile_options(RSSavesPlugin PRIVATE /utf-8)
    # The shipped J4SSaves 1.3.2 configuration: Steam single-commit saves and Game Pass saves.
    target_compile_definitions(RSSavesPlugin PRIVATE J4S_EXPORTS J4S_STEAM_CLOUD_PREVIEW J4S_STEAM_PRECOMMIT
        J4S_GAMEPASS_CLOUD_PREVIEW NOMINMAX WIN32_LEAN_AND_MEAN UNICODE _UNICODE _SILENCE_CXX20_U8PATH_DEPRECATION_WARNING RSSAVES_RUNESCHEMA_SETTINGS)
    target_link_libraries(RSSavesPlugin PRIVATE RSSavesStore UE4SS nlohmann_json::nlohmann_json shell32 ole32)
    if(MSVC)
        target_link_options(RSSavesPlugin PRIVATE "/PDBALTPATH:RSSaves.pdb")
    endif()
    return()
endif()

# Lua 5.4 runner for the script tests: an existing interpreter, or one built from the Lua
# sources that Helpy already fetches (passed in by build/build.ps1).
set(RSSAVES_LUA "")
if(RUNESCHEMA_LUA_EXECUTABLE)
    set(RSSAVES_LUA "${RUNESCHEMA_LUA_EXECUTABLE}")
elseif(RUNESCHEMA_LUA_SOURCE_DIR AND EXISTS "${RUNESCHEMA_LUA_SOURCE_DIR}/onelua.c")
    add_executable(rssaves-lua "${RUNESCHEMA_LUA_SOURCE_DIR}/onelua.c")
    set_source_files_properties("${RUNESCHEMA_LUA_SOURCE_DIR}/onelua.c" PROPERTIES LANGUAGE CXX)
    target_compile_options(rssaves-lua PRIVATE /TP /EHsc /W0)
    target_compile_definitions(rssaves-lua PRIVATE _CRT_SECURE_NO_WARNINGS)
    set(RSSAVES_LUA "$<TARGET_FILE:rssaves-lua>")
endif()
if(RSSAVES_LUA)
    add_test(NAME rssaves-blueprint-sections COMMAND "${RSSAVES_LUA}"
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/BlueprintSectionsTest.lua" "${CMAKE_CURRENT_SOURCE_DIR}/src/BlueprintSections.lua")
    add_test(NAME rssaves-native-loading-policy COMMAND "${RSSAVES_LUA}"
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/NativeLoadingTest.lua" "${CMAKE_CURRENT_SOURCE_DIR}/src/NativeLoading.lua")
    add_test(NAME rssaves-skip-intro COMMAND "${RSSAVES_LUA}"
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/SkipIntroTest.lua" "${CMAKE_CURRENT_SOURCE_DIR}/src/SkipIntro.lua")
endif()

set(RSSAVES_TEST_ROOT "${CMAKE_CURRENT_BINARY_DIR}/rssaves-test-data")
function(rssaves_test name source)
    add_executable(${name} ${source})
    target_link_libraries(${name} PRIVATE RSSavesStore ${ARGN})
    target_compile_options(${name} PRIVATE /utf-8)
    set_target_properties(${name} PROPERTIES MSVC_RUNTIME_LIBRARY MultiThreadedDLL)
endfunction()
rssaves_test(rssaves-native-load tests/NativeLoadTest.cpp)
add_test(NAME rssaves-native-load COMMAND rssaves-native-load "${RSSAVES_TEST_ROOT}/native-load-test")
rssaves_test(rssaves-loadout-retry tests/LoadoutRetryTest.cpp)
add_test(NAME rssaves-loadout-retry COMMAND rssaves-loadout-retry "${RSSAVES_TEST_ROOT}/loadout-retry-test")
rssaves_test(rssaves-bypass-restore tests/BypassRestoreTest.cpp)
add_test(NAME rssaves-bypass-restore COMMAND rssaves-bypass-restore "${RSSAVES_TEST_ROOT}/bypass-restore-test")
rssaves_test(rssaves-skill-retention tests/SkillRetentionTest.cpp)
add_test(NAME rssaves-skill-retention COMMAND rssaves-skill-retention "${RSSAVES_TEST_ROOT}/skill-retention-test")
rssaves_test(rssaves-save-store tests/StoreTest.cpp)
add_test(NAME rssaves-save-store COMMAND rssaves-save-store "${RSSAVES_TEST_ROOT}/test-data")
rssaves_test(rssaves-save-store-delete tests/StoreDeleteTest.cpp)
add_test(NAME rssaves-save-store-delete COMMAND rssaves-save-store-delete "${RSSAVES_TEST_ROOT}/test-data")
rssaves_test(rssaves-gamepass-carry tests/GamePassCarryTest.cpp)
add_test(NAME rssaves-gamepass-carry COMMAND rssaves-gamepass-carry "${RSSAVES_TEST_ROOT}/wingdk-carry-test")
rssaves_test(rssaves-gamepass-transfer tests/GamePassTransferTest.cpp)
add_test(NAME rssaves-gamepass-transfer COMMAND rssaves-gamepass-transfer)
rssaves_test(rssaves-portable-save tests/PortableSaveTest.cpp ole32)
target_compile_definitions(rssaves-portable-save PRIVATE NOMINMAX)
add_test(NAME rssaves-portable-save COMMAND rssaves-portable-save "${RSSAVES_TEST_ROOT}")
rssaves_test(rssaves-embedded-receipt tests/EmbeddedReceiptTest.cpp)
add_test(NAME rssaves-embedded-receipt COMMAND rssaves-embedded-receipt "${RSSAVES_TEST_ROOT}/test-data")
rssaves_test(rssaves-save-receipt tests/SaveReceiptTest.cpp)
add_test(NAME rssaves-save-receipt COMMAND rssaves-save-receipt)
rssaves_test(rssaves-runeschema-settings tests/RuneSchemaSettingsTest.cpp ole32)
add_test(NAME rssaves-runeschema-settings COMMAND rssaves-runeschema-settings "${RSSAVES_TEST_ROOT}/runeschema-settings")
rssaves_test(rssaves-keep-skills tests/KeepSkillsTest.cpp)
add_test(NAME rssaves-keep-skills COMMAND rssaves-keep-skills "${RSSAVES_TEST_ROOT}/keep-skills-test")
rssaves_test(rssaves-world-mirror tests/WorldMirrorTest.cpp)
target_compile_definitions(rssaves-world-mirror PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
add_test(NAME rssaves-world-mirror COMMAND rssaves-world-mirror "${RSSAVES_TEST_ROOT}/world-mirror-test")
file(MAKE_DIRECTORY "${RSSAVES_TEST_ROOT}")
