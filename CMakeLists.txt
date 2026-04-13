cmake_minimum_required(VERSION 3.20)

option(WX "Build for WeChat Mini Game" OFF)
option(WEB "Build for Web (Emscripten)" OFF)

project(spt3d LANGUAGES C CXX)

set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

if(WX OR WEB)
    if(NOT EMSCRIPTEN)
        if(WX)
            message(FATAL_ERROR "WX=ON requires Emscripten toolchain. Use: emcmake cmake -DWX=ON")
        else()
            message(FATAL_ERROR "WEB=ON requires Emscripten toolchain. Use: emcmake cmake -DWEB=ON")
        endif()
    endif()
endif()

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)

set(SDL3_ROOT "C:/msvcpkg/SDL3")
set(GLM_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/libs/glm")
set(FREETYPE_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/libs/freetype-2.14.1")
set(OZZ_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/libs/ozz-animation-0.16.0")
set(SRC_DIR ${CMAKE_CURRENT_SOURCE_DIR}/src)

set(BUILD_SHARED_LIBS OFF CACHE BOOL "Build static FreeType library" FORCE)
set(FT_DISABLE_ZLIB TRUE CACHE BOOL "Disable Zlib" FORCE)
set(FT_DISABLE_BZIP2 TRUE CACHE BOOL "Disable BZip2" FORCE)
set(FT_DISABLE_PNG TRUE CACHE BOOL "Disable PNG" FORCE)
set(FT_DISABLE_HARFBUZZ TRUE CACHE BOOL "Disable HarfBuzz" FORCE)
set(FT_DISABLE_BROTLI TRUE CACHE BOOL "Disable Brotli" FORCE)
set(FT_ENABLE_ERROR_STRINGS OFF CACHE BOOL "Disable error strings" FORCE)

add_subdirectory(libs/freetype-2.14.1)

set(ozz_build_tools OFF CACHE BOOL "Disable ozz tools" FORCE)
set(ozz_build_fbx OFF CACHE BOOL "Disable FBX pipeline" FORCE)
set(ozz_build_gltf OFF CACHE BOOL "Disable glTF importer" FORCE)
set(ozz_build_data OFF CACHE BOOL "Disable data building" FORCE)
set(ozz_build_samples OFF CACHE BOOL "Disable samples" FORCE)
set(ozz_build_howtos OFF CACHE BOOL "Disable howtos" FORCE)
set(ozz_build_tests OFF CACHE BOOL "Disable tests" FORCE)
set(ozz_build_msvc_rt_dll ON CACHE BOOL "Use DLL runtime" FORCE)
add_subdirectory(libs/ozz-animation-0.16.0)

add_executable(game)

target_include_directories(game PRIVATE
        ${SRC_DIR}
        ${SRC_DIR}/core
        ${SRC_DIR}/platform
        ${SRC_DIR}/resource
        ${SRC_DIR}/vfs
        ${SRC_DIR}/render
        ${SRC_DIR}/animation
        ${SRC_DIR}/glad
        ${CMAKE_CURRENT_SOURCE_DIR}
        ${GLM_ROOT}
        ${FREETYPE_ROOT}/include
        ${OZZ_ROOT}/include
)

set(SPT3D_SOURCES
        ${SRC_DIR}/Engine.h
        ${SRC_DIR}/Spt3D.cpp
        ${SRC_DIR}/platform/Platform.cpp
        ${SRC_DIR}/vfs/VirtualFileSystem.cpp
        ${SRC_DIR}/vfs/providers/NativeFileSystem.cpp
        ${SRC_DIR}/vfs/providers/WxFileSystem.cpp
        ${SRC_DIR}/vfs/providers/LayeredProvider.cpp
        ${SRC_DIR}/vfs/providers/PackProvider.cpp
        ${SRC_DIR}/vfs/providers/HttpProvider.cpp
        ${SRC_DIR}/vfs/providers/AssetsProvider.cpp
        ${SRC_DIR}/resource/MeshData.cpp
        ${SRC_DIR}/resource/TextureData.cpp
        ${SRC_DIR}/resource/ResourceRegistry.cpp
        ${SRC_DIR}/resource/AsyncLoader.cpp
        ${SRC_DIR}/resource/ResourceSystem.cpp
        ${SRC_DIR}/resource/ResRef.cpp
        ${SRC_DIR}/animation/SkeletonData.cpp
        ${SRC_DIR}/animation/AnimationData.cpp
        ${SRC_DIR}/animation/AnimationInstance.cpp
        ${SRC_DIR}/animation/AnimationBlender.cpp
        ${SRC_DIR}/loader/ModelLoader.cpp
        ${SRC_DIR}/render/GPUDevice.cpp
        ${SRC_DIR}/render/ShaderAssembler.cpp
        ${SRC_DIR}/render/Renderer.cpp
        ${SRC_DIR}/render/BatchBuilder.cpp
        ${SRC_DIR}/render/InstanceManager.cpp
        ${SRC_DIR}/render/RTPool.cpp
        ${SRC_DIR}/render/PostFXShaderChunks.cpp
        ${SRC_DIR}/render/PostFXShaderAssembler.cpp
        ${SRC_DIR}/render/PostFXStack.cpp
        ${SRC_DIR}/render/Skybox.cpp
        ${SRC_DIR}/render/GPUParticleSystem.cpp
        ${SRC_DIR}/render/ParticleManager.cpp
        ${SRC_DIR}/Types.cpp
        ${SRC_DIR}/RenderEnums.cpp
)

set(STB_SOURCES
        ${CMAKE_CURRENT_SOURCE_DIR}/libs/stb/stb_impl.cpp
)

set(GLAD_SOURCE ${SRC_DIR}/glad/glad.c)

if(WX)
    message(STATUS "Building for: WeChat Mini Game (WASM)")
    target_compile_definitions(game PRIVATE __WXGAME__)

    set_target_properties(game PROPERTIES OUTPUT_NAME "game-wasm")

    target_sources(game PRIVATE
            ${SRC_DIR}/demo.cpp
            ${SRC_DIR}/platform/wx/WxPlatform.cpp
            ${SRC_DIR}/platform/wx/WxApi.cpp
            ${GLAD_SOURCE}
            ${STB_SOURCES}
            ${SPT3D_SOURCES}
    )

    target_link_options(game PRIVATE
            -sWASM=1 -sMODULARIZE=1 -sEXPORT_NAME=GameModule -sINVOKE_RUN=0
            "-sEXPORTED_FUNCTIONS=['_main','_malloc','_free','_WxBridge_OnTouch','_WxBridge_OnKey','_WxBridge_OnMouse','_WxBridge_OnResize','_WxBridge_OnSafeAreaChange','_WxBridge_OnHttpResponse','_WxBridge_OnAppShow','_WxBridge_OnAppHide','_WxBridge_OnError','_WxBridge_OnMemoryWarning','_WxApi_OnUserInfo','_WxApi_OnLogin','_WxApi_OnCheckSession','_WxApi_OnReadFile','_WxApi_OnWriteFile','_WxApi_OnModal','_WxApi_OnClipboard','_WxVfs_OnReadComplete','_WxVfs_OnWriteComplete']"
            "-sEXPORTED_RUNTIME_METHODS=['ccall','cwrap','stringToUTF8','UTF8ToString','lengthBytesUTF8','getValue','setValue','allocateUTF8','GL']"
            -sENVIRONMENT=web -sALLOW_MEMORY_GROWTH=1 -sINITIAL_MEMORY=134217728 -sWASM_MEM_MAX=2147483648
            -sUSE_WEBGL2=1 -sMIN_WEBGL_VERSION=2 -sFULL_ES3=1
            -sNO_EXIT_RUNTIME=1 -sEXPORT_ES6=0 -sUSE_ES6_IMPORT_META=0
            -sDYNAMIC_EXECUTION=0 -sFILESYSTEM=0
            -sGL_WORKAROUND_SAFARI_GETCONTEXT_BUG=0
            -sSTACK_SIZE=16777216
            --extern-pre-js "${CMAKE_CURRENT_SOURCE_DIR}/wxgame-pre.js"
            -O2
    )
    target_link_libraries(game PRIVATE freetype ozz_base ozz_animation ozz_animation_offline)

    add_custom_command(TARGET game POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${CMAKE_CURRENT_BINARY_DIR}/game-wasm.js"
            "C:/Users/ftp/WeChatProjects/wxgame/game-wasm.js"
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${CMAKE_CURRENT_BINARY_DIR}/game-wasm.wasm"
            "C:/Users/ftp/WeChatProjects/wxgame/game-wasm.wasm"
            COMMENT "Copying WASM files to wxgame directory"
    )
elseif(WEB)
    message(STATUS "Building for: Web (Emscripten)")
    target_sources(game PRIVATE
            ${SRC_DIR}/demo.cpp
            ${SRC_DIR}/platform/web/WebPlatform.cpp
            ${GLAD_SOURCE}
            ${STB_SOURCES}
            ${SPT3D_SOURCES}
    )
    target_link_options(game PRIVATE
            -sWASM=1
            "-sEXPORTED_FUNCTIONS=['_main','_malloc','_free']"
            "-sEXPORTED_RUNTIME_METHODS=['ccall','cwrap','stringToUTF8','UTF8ToString','lengthBytesUTF8']"
            -sENVIRONMENT=web -sALLOW_MEMORY_GROWTH=1 -sINITIAL_MEMORY=16777216
            -sUSE_WEBGL2=1 -sMIN_WEBGL_VERSION=2 -sFULL_ES3=1
            -O2
    )
    target_link_libraries(game PRIVATE freetype ozz_base ozz_animation ozz_animation_offline)

    add_custom_command(TARGET game POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${CMAKE_CURRENT_SOURCE_DIR}/index.html"
            "${CMAKE_CURRENT_BINARY_DIR}/index.html"
            COMMENT "Copying index.html to build directory"
    )
elseif(APPLE)
    message(STATUS "Building for: macOS (SDL3)")
    target_compile_definitions(game PRIVATE __OS_MACOS)
    target_sources(game PRIVATE
            ${SRC_DIR}/demo.cpp
            ${SRC_DIR}/platform/sdl3/Sdl3Platform.cpp
            ${SRC_DIR}/glad/glad.c
            ${STB_SOURCES}
            ${SPT3D_SOURCES}
    )
    find_package(OpenGL REQUIRED)
    target_link_libraries(game PRIVATE OpenGL::GL ozz_base ozz_animation ozz_animation_offline)
elseif(UNIX)
    message(STATUS "Building for: Linux (SDL3)")
    target_compile_definitions(game PRIVATE __OS_LINUX)
    target_sources(game PRIVATE
            ${SRC_DIR}/demo.cpp
            ${SRC_DIR}/platform/sdl3/Sdl3Platform.cpp
            ${SRC_DIR}/glad/glad.c
            ${STB_SOURCES}
            ${SPT3D_SOURCES}
    )
    find_package(OpenGL REQUIRED)
    target_link_libraries(game PRIVATE OpenGL::GL ozz_base ozz_animation ozz_animation_offline)
else()
    message(STATUS "Building for: Windows (SDL3)")
    target_compile_definitions(game PRIVATE __OS_WINDOWS)
    target_sources(game PRIVATE
            ${SRC_DIR}/demo.cpp
            ${SRC_DIR}/platform/sdl3/Sdl3Platform.cpp
            ${SRC_DIR}/glad/glad.c
            ${STB_SOURCES}
            ${SPT3D_SOURCES}
    )
    target_include_directories(game PRIVATE "${SDL3_ROOT}/include")
    target_link_libraries(game PRIVATE "${SDL3_ROOT}/lib/x64/SDL3.lib")
    add_custom_command(TARGET game POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${SDL3_ROOT}/lib/x64/SDL3.dll"
            $<TARGET_FILE_DIR:game>
    )
    find_package(OpenGL REQUIRED)
    target_link_libraries(game PRIVATE OpenGL::GL freetype ozz_base ozz_animation ozz_animation_offline)
endif()

# Tests
option(BUILD_TESTS "Build tests" OFF)
if(BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()
