cmake_minimum_required(VERSION 3.20)
project(OfflineTools LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

option(BUILD_SHARED_LIBS OFF)
option(ASSIMP_BUILD_TESTS OFF)
option(ASSIMP_BUILD_SAMPLES OFF)
option(ASSIMP_BUILD_DOCS OFF)
option(ASSIMP_INSTALL OFF)
option(ASSIMP_BUILD_ALL_IMPORTERS_BY_DEFAULT ON)
option(ASSIMP_BUILD_ALL_EXPORTERS_BY_DEFAULT OFF)
# Enable glTF importer explicitly (must be set before assimp subdirectory)
set(ASSIMP_BUILD_GLTF_IMPORTER ON CACHE BOOL "Enable glTF importer" FORCE)
set(ASSIMP_BUILD_GLTF1_IMPORTER ON CACHE BOOL "Enable glTF1 importer" FORCE)
set(ASSIMP_BUILD_GLTF2_IMPORTER ON CACHE BOOL "Enable glTF2 importer" FORCE)

set(ASSIMP_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/assimp-6.0.4")
set(OZZ_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/ozz-animation-0.16.0")

add_subdirectory(${ASSIMP_ROOT} assimp)

set(ozz_build_tools OFF CACHE BOOL "Disable ozz tools" FORCE)
set(ozz_build_fbx OFF CACHE BOOL "Disable FBX pipeline" FORCE)
set(ozz_build_gltf OFF CACHE BOOL "Disable glTF importer" FORCE)
set(ozz_build_data OFF CACHE BOOL "Disable data building" FORCE)
set(ozz_build_samples OFF CACHE BOOL "Disable samples" FORCE)
set(ozz_build_howtos OFF CACHE BOOL "Disable howtos" FORCE)
set(ozz_build_tests OFF CACHE BOOL "Disable tests" FORCE)
set(ozz_build_msvc_rt_dll ON CACHE BOOL "Use DLL runtime" FORCE)
add_subdirectory(${OZZ_ROOT} ozz)

add_executable(spt3d_tool
    src/main.cpp
    src/AssetImporter.cpp
    src/AssetExporter.cpp
    src/CommandLine.cpp
    src/OzzConverter.cpp
    src/ModelPack.cpp
)

target_include_directories(spt3d_tool PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src
    ${CMAKE_CURRENT_SOURCE_DIR}/../src
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/tools
    ${CMAKE_CURRENT_SOURCE_DIR}/../libs/glm
    ${CMAKE_CURRENT_SOURCE_DIR}/nlohmann
    ${CMAKE_CURRENT_SOURCE_DIR}/../libs/nlohmann
    ${ASSIMP_ROOT}/include
    ${OZZ_ROOT}/include
)

target_link_libraries(spt3d_tool PRIVATE 
    assimp
    ozz_base
    ozz_animation
    ozz_animation_offline
)

set_target_properties(spt3d_tool PROPERTIES
    OUTPUT_NAME "spt3d-tool"
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
)

if(WIN32 AND BUILD_SHARED_LIBS)
    add_custom_command(TARGET spt3d_tool POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "$<TARGET_FILE:assimp>"
        $<TARGET_FILE_DIR:spt3d_tool>
    )
endif()

install(TARGETS spt3d_tool RUNTIME DESTINATION bin)
