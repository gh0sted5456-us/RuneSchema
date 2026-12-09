cmake_minimum_required(VERSION 3.22)

# Framework and bundled Helpy share this release version.
project(RuneSchema VERSION 1.0.0.0 LANGUAGES CXX RC)

# Reject leftover source files from the postponed RSDK Workspace/Inspector branch.
file(GLOB_RECURSE RUNESCHEMA_DEFERRED_FILES
    "${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/*.inl"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/*.h")
foreach(RSDK_FILE IN LISTS RUNESCHEMA_DEFERRED_FILES)
    if(RSDK_FILE MATCHES "(RSDKWorkspace|LiveProbe|ImportExplorer|WorkspaceGraph|GraphCanvasInteraction|PatchPlanModel)")
        message(FATAL_ERROR "Deferred RSDK source contaminates HELPY build: ${RSDK_FILE}. Extract into a fresh directory.")
    endif()
    file(STRINGS "${RSDK_FILE}" RSDK_LEGACY_SYMBOLS
        REGEX "SearchLoadedAuthoringTargets|ResolveComponentTargetFacts|RSDKWorkspace|LiveProbe|ImportExplorer|WorkspaceGraph|inspectorHideUnresolved"
        LIMIT_COUNT 1)
    if(RSDK_LEGACY_SYMBOLS)
        message(FATAL_ERROR "Deferred RSDK reference contaminates HELPY build: ${RSDK_FILE}.")
    endif()
endforeach()

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
option(RUNESCHEMA_ENABLE_IPO "Enable interprocedural optimization for RuneSchema release targets" ON)
option(RUNESCHEMA_LIMIT_INLINING "Limit release inlining for smaller binaries" ON)

if(MSVC)
    # UE4SS inherits Shipping flags during configuration.
    get_filename_component(RUNESCHEMA_BUILD_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../.." ABSOLUTE)
    set(CMAKE_CXX_FLAGS_RELEASE "/O1 /Os /Oi /Gy /DNDEBUG /experimental:deterministic")
endif()

include(FetchContent)

set(RUNESCHEMA_UE4SS_TAG "30afe5fff94a94c2313e220b2002059a080da9a0"
    CACHE STRING "Reproducible RE-UE4SS compile SDK; not a runtime build-number restriction")
FetchContent_Declare(
    UE4SS
    GIT_REPOSITORY https://github.com/UE4SS-RE/RE-UE4SS.git
    # UE4SS pins several public submodules with git@github.com URLs. Keep the
    # dependency reproducible without requiring every builder to configure an
    # SSH key or trust GitHub's SSH host key first.
    GIT_CONFIG
        "url.https://github.com/.insteadOf=git@github.com:"
        "url.https://github.com/.insteadOf=ssh://git@github.com/"
    GIT_SUBMODULES_RECURSE TRUE
    # Pin the compile dependency for reproducibility, not the installed host.
    # The pin is also the minimum host: a v4.0.0 build imports exports that
    # UE4SS 3.0.1 lacks (FString move construction/assignment and
    # GetObjectHashTablePointerHashAlgorithm), so 3.0.1 hosts cannot load it.
    # Newer hosts may run this binary while retaining its required native ABI.
    # Future breaking C++ ABI changes require a compatible build; no timestamp,
    # version equality check, or maximum host build gates runtime startup.
    GIT_TAG ${RUNESCHEMA_UE4SS_TAG}
)
FetchContent_MakeAvailable(UE4SS)
file(STRINGS "${ue4ss_SOURCE_DIR}/UE4SS/generated_src/version.cache" RUNESCHEMA_UE4SS_VERSION_CACHE LIMIT_COUNT 1)
string(REGEX MATCH "^[0-9]+[.][0-9]+[.][0-9]+" RUNESCHEMA_UE4SS_VERSION "${RUNESCHEMA_UE4SS_VERSION_CACHE}")
option(RUNESCHEMA_BUILD_MANAGED_UE4SS_HOST "Retired: custom UE4SS hosts are not supported" OFF)
if(RUNESCHEMA_BUILD_MANAGED_UE4SS_HOST)
    message(FATAL_ERROR "RuneSchema must run on an unmodified UE4SS.dll. Configure RUNESCHEMA_BUILD_MANAGED_UE4SS_HOST=OFF.")
endif()

if(MSVC AND TARGET UE4SS)
    target_link_options(UE4SS PRIVATE "/PDBALTPATH:UE4SS.pdb")
endif()

FetchContent_Declare(
    nlohmann_json
    GIT_REPOSITORY https://github.com/nlohmann/json.git
    GIT_TAG v3.11.3
)
FetchContent_MakeAvailable(nlohmann_json)
add_subdirectory(core)

FetchContent_Declare(
    safetyhook
    GIT_REPOSITORY https://github.com/cursey/safetyhook.git
    GIT_TAG 8a975dee560c424329dcb0e151f3649fa4b19146
)
FetchContent_MakeAvailable(safetyhook)

FetchContent_Declare(
    glaze
    GIT_REPOSITORY https://github.com/stephenberry/glaze.git
    GIT_TAG 3a850807501d98d23bab4bdc5af64d8d4e83e6bc
)
FetchContent_MakeAvailable(glaze)

FetchContent_Declare(
    efsw
    GIT_REPOSITORY https://github.com/SpartanJ/efsw.git
    GIT_TAG 22f17a0bcdf3a4edf61f8b14328391463389e548
)
FetchContent_MakeAvailable(efsw)

FetchContent_Declare(
    zydis
    GIT_REPOSITORY https://github.com/zyantific/zydis.git
    GIT_TAG a2278f1d254e492f6a6b39f6cb5d1f5d515659dc
)
FetchContent_MakeAvailable(zydis)

set(TARGET RuneSchema)

# Source discovery is intentionally performed at configure time only.
# build/build.ps1 fingerprints the CMake inputs and .cpp file list and
# reconfigures when either changes. Avoid CONFIGURE_DEPENDS here: with UE4SS's
# large FetchContent graph it can make Ninja regenerate the full CMake project
# during the same build, repeatedly printing UE4SS/UnrealVTableDumper setup.
file(GLOB_RECURSE SRC_FILES
    "${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp"
)
list(FILTER SRC_FILES EXCLUDE REGEX "/src/Core/")

add_library(${TARGET} SHARED
    ${SRC_FILES}
    resources/RuneSchema.rc
    src/Core/AppearanceDefaults.cpp
    src/Core/CharacterEntryRecovery.cpp
    src/Core/PlayerStateRetry.cpp
    src/Core/PersistencePruner.cpp)
# The sources that include Generator/LoaderSchemas.h exceed the default COFF section limit.
if(MSVC)
    set_source_files_properties(src/Generator/JsonSchemaGenerator.cpp src/Generator/InspectionTools.cpp src/Generator/AssetSearch.cpp
        PROPERTIES COMPILE_OPTIONS /bigobj)
endif()

add_library(RuneSchemaUE4SSBridgePlugin SHARED plugins/SisterContentPlugin.cpp)
target_include_directories(RuneSchemaUE4SSBridgePlugin PRIVATE include "${CMAKE_CURRENT_SOURCE_DIR}/../shared")
set_target_properties(RuneSchemaUE4SSBridgePlugin PROPERTIES OUTPUT_NAME "RuneSchema.UE4SS.Bridge")
add_dependencies(${TARGET} RuneSchemaUE4SSBridgePlugin)

add_library(RuneSchemaPakLoader SHARED
    ../ue4ss/pak-loader/PakLoader.cpp ../ue4ss/pak-loader/StartupMount.cpp)
set_target_properties(RuneSchemaPakLoader PROPERTIES OUTPUT_NAME "runeschema-pakloader")
target_include_directories(RuneSchemaPakLoader PRIVATE include "${CMAKE_CURRENT_SOURCE_DIR}/../shared")
target_compile_definitions(RuneSchemaPakLoader PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
target_link_libraries(RuneSchemaPakLoader PRIVATE UE4SS safetyhook Zydis)
add_library(pak-loader-fixture SHARED EXCLUDE_FROM_ALL ../ue4ss/pak-loader/FixtureMod.cpp)
target_link_libraries(pak-loader-fixture PRIVATE UE4SS)
add_executable(pak-loader-test EXCLUDE_FROM_ALL tests/pak-loader.cpp)
target_include_directories(pak-loader-test PRIVATE include "${CMAKE_CURRENT_SOURCE_DIR}/../shared")
add_dependencies(pak-loader-test RuneSchemaPakLoader)
if(WIN32)
    set_target_properties(pak-loader-test PROPERTIES
        RUNTIME_OUTPUT_DIRECTORY "$<TARGET_FILE_DIR:UE4SS>")
endif()

if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/../../docs/examples/SisterContentExample/Example.cpp")
    add_library(SisterContentExample SHARED EXCLUDE_FROM_ALL
        ../../docs/examples/SisterContentExample/Example.cpp)
    target_link_libraries(SisterContentExample PRIVATE UE4SS)
    set_target_properties(SisterContentExample PROPERTIES OUTPUT_NAME main
        RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/examples/SisterContentExample/dlls")
endif()

add_library(RuneSchemaMultiplayerPlugin SHARED plugins/MultiplayerPlugin.cpp src/Core/ConfigFiles.cpp)
set_target_properties(RuneSchemaMultiplayerPlugin PROPERTIES OUTPUT_NAME "RuneSchema.Multiplayer"
    MSVC_RUNTIME_LIBRARY MultiThreaded)
target_include_directories(RuneSchemaMultiplayerPlugin PRIVATE include "${CMAKE_CURRENT_SOURCE_DIR}/../shared")
target_link_libraries(RuneSchemaMultiplayerPlugin PRIVATE nlohmann_json::nlohmann_json)
target_compile_definitions(RuneSchemaMultiplayerPlugin PRIVATE
    RS_MULTIPLAYER_VERSION="${PROJECT_VERSION}" NOMINMAX WIN32_LEAN_AND_MEAN UNICODE _UNICODE)
target_compile_options(RuneSchemaMultiplayerPlugin PRIVATE /utf-8 /Zc:preprocessor)
add_executable(multiplayer-policy-plugin-test EXCLUDE_FROM_ALL tests/multiplayer-policy-plugin.cpp)
target_include_directories(multiplayer-policy-plugin-test PRIVATE include "${CMAKE_CURRENT_SOURCE_DIR}/../shared")
target_link_libraries(multiplayer-policy-plugin-test PRIVATE nlohmann_json::nlohmann_json)
target_compile_options(multiplayer-policy-plugin-test PRIVATE /utf-8 /Zc:preprocessor)
add_dependencies(multiplayer-policy-plugin-test RuneSchemaMultiplayerPlugin)

add_library(RuneSchemaRegionBridgePlugin SHARED
    plugins/RegionBridgePlugin.cpp
    plugins/RegionBridgeRuntime.cpp
    src/SDK/Structs/Custom/FManagedValue.cpp
    src/SDK/Structs/Custom/FScriptArrayHelper.cpp
    src/SDK/Structs/Custom/FScriptSetHelper.cpp)
set_target_properties(RuneSchemaRegionBridgePlugin PROPERTIES OUTPUT_NAME "RuneSchema.RegionBridge")
target_include_directories(RuneSchemaRegionBridgePlugin PRIVATE include "${CMAKE_CURRENT_SOURCE_DIR}/../shared")
target_link_libraries(RuneSchemaRegionBridgePlugin PRIVATE UE4SS RuneSchemaJsonCore nlohmann_json::nlohmann_json)
target_compile_definitions(RuneSchemaRegionBridgePlugin PRIVATE
    RS_REGION_BRIDGE_VERSION="${PROJECT_VERSION}" NOMINMAX WIN32_LEAN_AND_MEAN UNICODE _UNICODE)
target_compile_options(RuneSchemaRegionBridgePlugin PRIVATE /utf-8 /Zc:preprocessor)
if(MSVC)
    target_link_options(RuneSchemaRegionBridgePlugin PRIVATE "/PDBALTPATH:RuneSchema.RegionBridge.pdb")
endif()
add_dependencies(${TARGET} RuneSchemaRegionBridgePlugin)

add_library(RuneSchemaRegistryBridgePlugin SHARED
    plugins/RegistryBridgePlugin.cpp
    src/SDK/Structs/Custom/FManagedValue.cpp
    src/SDK/Structs/Custom/FScriptArrayHelper.cpp)
set_target_properties(RuneSchemaRegistryBridgePlugin PROPERTIES OUTPUT_NAME "RuneSchema.RegistryBridge")
target_include_directories(RuneSchemaRegistryBridgePlugin PRIVATE include "${CMAKE_CURRENT_SOURCE_DIR}/../shared")
target_link_libraries(RuneSchemaRegistryBridgePlugin PRIVATE UE4SS RuneSchemaJsonCore nlohmann_json::nlohmann_json)
target_compile_definitions(RuneSchemaRegistryBridgePlugin PRIVATE
    RS_REGISTRY_BRIDGE_VERSION="${PROJECT_VERSION}" NOMINMAX WIN32_LEAN_AND_MEAN UNICODE _UNICODE)
target_compile_options(RuneSchemaRegistryBridgePlugin PRIVATE /utf-8 /Zc:preprocessor)
if(MSVC)
    target_link_options(RuneSchemaRegistryBridgePlugin PRIVATE "/PDBALTPATH:RuneSchema.RegistryBridge.pdb")
endif()
add_dependencies(${TARGET} RuneSchemaRegistryBridgePlugin)

# Compile-time isolation for private template acceptance. Empty in ordinary builds.
set(RUNESCHEMA_PRIVATE_TEMPLATE_TEST_DOCUMENTS "" CACHE PATH "PRIVATE test Documents root; never distribute this build")
if(RUNESCHEMA_PRIVATE_TEMPLATE_TEST_DOCUMENTS)
    file(TO_CMAKE_PATH "${RUNESCHEMA_PRIVATE_TEMPLATE_TEST_DOCUMENTS}" RUNESCHEMA_TEST_DOCUMENTS)
    string(TOUPPER "${RUNESCHEMA_TEST_DOCUMENTS}" RUNESCHEMA_TEST_DOCUMENTS_DRIVE)
    if(NOT IS_ABSOLUTE "${RUNESCHEMA_TEST_DOCUMENTS}" OR NOT RUNESCHEMA_TEST_DOCUMENTS_DRIVE MATCHES "^[DF]:/")
        message(FATAL_ERROR "Private template test Documents must be an absolute D:/ or F:/ path")
    endif()
    set_property(SOURCE src/Runtime/ModLocalServices.cpp APPEND PROPERTY COMPILE_DEFINITIONS
        "RUNESCHEMA_PRIVATE_TEMPLATE_TEST_DOCUMENTS=\"${RUNESCHEMA_TEST_DOCUMENTS}\"")
    message(WARNING "PRIVATE TEMPLATE TEST ROOT enabled. Do not install or distribute this core.")
endif()

# API-1 Helpy native plugin. All Helpy UI/input ownership lives in this optional
# binary; multiplayer orchestration remains in the mandatory RuneSchema target.
add_subdirectory("${CMAKE_CURRENT_SOURCE_DIR}/../helpy" "${CMAKE_CURRENT_BINARY_DIR}/helpy")

# RSSaves character-save plugin (source/rssaves), shipped in dlls/plugins/RSSaves.
add_subdirectory("${CMAKE_CURRENT_SOURCE_DIR}/../rssaves" "${CMAKE_CURRENT_BINARY_DIR}/rssaves")
add_dependencies(${TARGET} RSSavesPlugin)

find_program(RUNESCHEMA_CARGO cargo HINTS "$ENV{CARGO_HOME}/bin" "$ENV{USERPROFILE}/.cargo/bin" "F:/BuildCache/UserProfile/Cargo/bin" REQUIRED)
set(RUNESCHEMA_CORE_MD_MANIFEST "${CMAKE_CURRENT_SOURCE_DIR}/../rust/runeschema_core/Cargo.toml")
set(RUNESCHEMA_CORE_MD_TARGET_DIR "${CMAKE_BINARY_DIR}/cargo/runeschema_core_md")
set(RUNESCHEMA_CORE_MD_LIB "${RUNESCHEMA_CORE_MD_TARGET_DIR}/release/runeschema_core.lib")
file(GLOB_RECURSE RUNESCHEMA_CORE_MD_SOURCES
    "${CMAKE_CURRENT_SOURCE_DIR}/../rust/runeschema_core/src/*.rs"
    "${CMAKE_CURRENT_SOURCE_DIR}/../rust/runeschema_core/Cargo.toml")
add_custom_command(
    OUTPUT "${RUNESCHEMA_CORE_MD_LIB}"
    COMMAND "${RUNESCHEMA_CARGO}" build --release --manifest-path "${RUNESCHEMA_CORE_MD_MANIFEST}" --target-dir "${RUNESCHEMA_CORE_MD_TARGET_DIR}"
    DEPENDS ${RUNESCHEMA_CORE_MD_SOURCES}
    COMMENT "Building runeschema_core (Rust /MD staticlib)"
    VERBATIM)
add_custom_target(runeschema_core_md DEPENDS "${RUNESCHEMA_CORE_MD_LIB}")
add_dependencies(${TARGET} runeschema_core_md)

target_include_directories(${TARGET} PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
    "${CMAKE_CURRENT_SOURCE_DIR}/../shared"
    "${CMAKE_CURRENT_SOURCE_DIR}/../rust/runeschema_core/include"
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
)

target_compile_definitions(${TARGET} PRIVATE
    NOMINMAX
    WIN32_LEAN_AND_MEAN
    _CRT_SECURE_NO_WARNINGS
    RUNESCHEMA_CORE_RUST=1
    RUNESCHEMA_UE4SS_PIN="${RUNESCHEMA_UE4SS_TAG}"
    RUNESCHEMA_UE4SS_VERSION="${RUNESCHEMA_UE4SS_VERSION}"
)
target_link_libraries(${TARGET} PRIVATE
    "${RUNESCHEMA_CORE_MD_LIB}"
    ws2_32
    userenv
    ntdll
    RuneSchemaJsonCore
    UE4SS
    nlohmann_json::nlohmann_json
    safetyhook
    glaze::glaze
    efsw
    Zydis
    version
    RuneSchemaWelcomeCompression
    advapi32
    bcrypt
)

# Apply size optimization to UE4SS's custom Shipping configurations.
if(RUNESCHEMA_ENABLE_IPO)
    include(CheckIPOSupported)
    check_ipo_supported(RESULT RUNESCHEMA_IPO_SUPPORTED OUTPUT RUNESCHEMA_IPO_ERROR LANGUAGES CXX)
    if(NOT RUNESCHEMA_IPO_SUPPORTED)
        message(FATAL_ERROR "Requested IPO is unavailable: ${RUNESCHEMA_IPO_ERROR}")
    endif()
    foreach(RUNESCHEMA_RELEASE_CONFIG RELEASE MINSIZEREL GAME__SHIPPING__WIN64 CASEPRESERVING__SHIPPING__WIN64 LESSEQUAL421__SHIPPING__WIN64)
        set_property(TARGET ${TARGET} RuneSchemaJsonCore RuneSchemaHelpyPlugin PROPERTY INTERPROCEDURAL_OPTIMIZATION_${RUNESCHEMA_RELEASE_CONFIG} TRUE)
    endforeach()
endif()
if(MSVC)
    # Pass path mapping as one target option, not a shell-split global flag.
    if(RUNESCHEMA_LIMIT_INLINING)
        foreach(RUNESCHEMA_SIZE_TARGET ${TARGET} RuneSchemaJsonCore RuneSchemaHelpyPlugin)
            target_compile_options(${RUNESCHEMA_SIZE_TARGET} PRIVATE
                "$<$<CONFIG:Game__Shipping__Win64,CasePreserving__Shipping__Win64,LessEqual421__Shipping__Win64,Release,MinSizeRel>:/Ob1>")
        endforeach()
    endif()
    target_compile_options(${TARGET} PRIVATE "/pathmap:${RUNESCHEMA_BUILD_ROOT}=RuneSchema")
    target_compile_options(RuneSchemaJsonCore PRIVATE "/pathmap:${RUNESCHEMA_BUILD_ROOT}=RuneSchema")
    target_compile_options(RuneSchemaHelpyPlugin PRIVATE "/pathmap:${RUNESCHEMA_BUILD_ROOT}=RuneSchema")
    target_link_options(RuneSchemaHelpyPlugin PRIVATE
        "$<$<CONFIG:Game__Shipping__Win64,CasePreserving__Shipping__Win64,LessEqual421__Shipping__Win64,Release,MinSizeRel>:/OPT:REF>"
        "$<$<CONFIG:Game__Shipping__Win64,CasePreserving__Shipping__Win64,LessEqual421__Shipping__Win64,Release,MinSizeRel>:/OPT:ICF>"
        "$<$<CONFIG:Game__Shipping__Win64,CasePreserving__Shipping__Win64,LessEqual421__Shipping__Win64,Release,MinSizeRel>:/INCREMENTAL:NO>"
        "$<$<CONFIG:Game__Shipping__Win64,CasePreserving__Shipping__Win64,LessEqual421__Shipping__Win64,Release,MinSizeRel>:/MAP>"
        "/PDBALTPATH:RuneSchema.Helpy.pdb")
    target_compile_options(${TARGET} PRIVATE
        "$<$<CONFIG:Game__Shipping__Win64,CasePreserving__Shipping__Win64,LessEqual421__Shipping__Win64,Release,MinSizeRel>:/O1>"
        "$<$<CONFIG:Game__Shipping__Win64,CasePreserving__Shipping__Win64,LessEqual421__Shipping__Win64,Release,MinSizeRel>:/Os>"
        "$<$<CONFIG:Game__Shipping__Win64,CasePreserving__Shipping__Win64,LessEqual421__Shipping__Win64,Release,MinSizeRel>:/Oi>"
        "$<$<CONFIG:Game__Shipping__Win64,CasePreserving__Shipping__Win64,LessEqual421__Shipping__Win64,Release,MinSizeRel>:/Gy>"
        "$<$<CONFIG:Game__Shipping__Win64,CasePreserving__Shipping__Win64,LessEqual421__Shipping__Win64,Release,MinSizeRel>:/Gw>"
    )
    target_link_options(${TARGET} PRIVATE
        "$<$<CONFIG:Game__Shipping__Win64,CasePreserving__Shipping__Win64,LessEqual421__Shipping__Win64,Release,MinSizeRel>:/OPT:REF>"
        "$<$<CONFIG:Game__Shipping__Win64,CasePreserving__Shipping__Win64,LessEqual421__Shipping__Win64,Release,MinSizeRel>:/OPT:ICF>"
        "$<$<CONFIG:Game__Shipping__Win64,CasePreserving__Shipping__Win64,LessEqual421__Shipping__Win64,Release,MinSizeRel>:/INCREMENTAL:NO>"
        "$<$<CONFIG:Game__Shipping__Win64,CasePreserving__Shipping__Win64,LessEqual421__Shipping__Win64,Release,MinSizeRel>:/MAP>"
        "$<$<CONFIG:Game__Shipping__Win64,CasePreserving__Shipping__Win64,LessEqual421__Shipping__Win64,Release,MinSizeRel>:/MAPINFO:EXPORTS>"
        "/PDBALTPATH:RuneSchema.pdb"
    )
endif()
