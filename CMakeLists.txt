cmake_minimum_required(VERSION 3.31)

if (CMAKE_SYSTEM_NAME STREQUAL "Android" AND NOT CMAKE_TOOLCHAIN_FILE)
    set(CMAKE_TOOLCHAIN_FILE "${CMAKE_CURRENT_SOURCE_DIR}/CMake/AndroidToolchain.cmake")
endif ()

project(eacp VERSION 0.1.0 LANGUAGES C CXX)

# The web is wasm32 by design: wasm64 is not what browsers run by default.
if (CMAKE_SIZEOF_VOID_P EQUAL 4 AND NOT EMSCRIPTEN)
    message(FATAL_ERROR
            "eacp requires a 64-bit toolchain (x64 or ARM64), but the "
            "selected compiler targets 32-bit "
            "(CMAKE_SIZEOF_VOID_P=${CMAKE_SIZEOF_VOID_P}, "
            "arch='${CMAKE_SYSTEM_PROCESSOR}'). On Windows, configure from an "
            "x64 or ARM64 Developer prompt, or pass an explicit 64-bit "
            "target, e.g. -DCMAKE_CXX_FLAGS=--target=x86_64-pc-windows-msvc.")
endif ()

set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)

if (APPLE)
    enable_language(OBJCXX)
    set(CMAKE_XCODE_ATTRIBUTE_CLANG_LINK_OBJC_RUNTIME NO)
endif ()

list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/CMake")

include(ConfigureLog)

# Before any target, dependencies included: every object in a web link has to
# be compiled with the same exception model.
if (EMSCRIPTEN)
    include(Web)
endif ()

option(EACP_UNITY_BUILD "Compile eacp libraries as CMake unity builds" OFF)
option(EACP_UNITY_BUILD_TESTS "Compile the test executables as unity builds" OFF)
option(EACP_BUILD_GRAPHICS "Build the Graphics, SVG and WebView modules" ON)
option(EACP_BUILD_WEBVIEW "Build the WebView module" ON)
option(EACP_CI_BUILD "Mirror the exact flag set used by CI builds" OFF)
option(EACP_HOT_RELOAD
        "Hot reload for every eacp_add_hot_reload app that names no HOT_RELOAD of its own"
        OFF)

if (EACP_CI_BUILD)
    set(EACP_UNITY_BUILD ON CACHE BOOL
            "Compile eacp libraries as CMake unity builds" FORCE)
    set(EACP_UNITY_BUILD_TESTS ON CACHE BOOL
            "Compile the test executables as unity builds" FORCE)
    set(MIRO_UNITY_BUILD ON CACHE BOOL
            "Enable CMake unity build for the Miro library" FORCE)
    set(ESIMD_UNITY_BUILD ON CACHE BOOL
            "Compile ESIMD as a CMake unity build" FORCE)
    # EACP_PCH stays off: CI compiles under ccache, which cannot cache MSVC's
    # precompiled headers at all and needs per-compiler flags for the others,
    # and a cache hit saves the whole compile where the image saved a third.
endif ()

if (NOT EACP_BUILD_GRAPHICS)
    set(EACP_BUILD_WEBVIEW OFF CACHE BOOL
            "Build the WebView module" FORCE)
endif ()

if (ANDROID)
    include(AndroidVersions)

    if (ANDROID_PLATFORM_LEVEL LESS EACP_ANDROID_MIN_SDK)
        message(FATAL_ERROR
                "eacp needs API ${EACP_ANDROID_MIN_SDK} or later: configure with "
                "-DANDROID_PLATFORM=android-${EACP_ANDROID_MIN_SDK} (or higher); "
                "this build targets API ${ANDROID_PLATFORM_LEVEL}.")
    endif ()
endif ()

# What this host can do, decided once and read by Lib, Apps and Tests.
#
#   EACP_HAS_DRAW    a windowing system to put views in: Graphics.
#   EACP_HAS_GPU     a GPU backend: GPU, GPUWidgets, Sprites.
#   EACP_HAS_TEXT    a glyph rasterizer: Text, UI, the portable half of SVG.
#   EACP_HAS_CONTEXT the platform's own 2D tier: Context, Font, the codecs.
#   EACP_HAS_CAPTURE a camera: Camera, CameraView.
#   EACP_HAS_VIDEO   Video, VideoView. On Linux the encoder and the decoder need
#                    OpenH264 at run time, and the screen capture is a stub
#                    that refuses to start.
#   EACP_HAS_WEBVIEW a native web runtime (WKWebView, WebView2, and on Linux
#                    WebKitGTK 4.1 or WPE WebKit where pkg-config finds one;
#                    EACP_LINUX_WEBVIEW says which).
#   EACP_HAS_COREML  a Core ML runtime: the ML module's runner.
#   EACP_HAS_THREADS threads a body can run on: Thread, the pool's threads.
#   EACP_HAS_SOCKETS sockets of our own: the servers, TCP, IPC, the RPC
#                    transports over them.
#   EACP_HAS_ALLOCATION_CHECKS
#                    a malloc a test can replace: the realtime tests.
set(EACP_HAS_THREADS ON)

if (EMSCRIPTEN)
    set(EACP_HAS_THREADS OFF)
endif ()

set(EACP_HAS_SOCKETS ON)

if (EMSCRIPTEN)
    set(EACP_HAS_SOCKETS OFF)
endif ()

set(EACP_HAS_ALLOCATION_CHECKS OFF)

if ((APPLE AND NOT IOS) OR (LINUX AND NOT ANDROID))
    set(EACP_HAS_ALLOCATION_CHECKS ON)
endif ()

set(EACP_HAS_DRAW OFF)

if (EACP_BUILD_GRAPHICS AND (APPLE OR WIN32 OR LINUX OR ANDROID OR EMSCRIPTEN))
    set(EACP_HAS_DRAW ON)
endif ()

set(EACP_HAS_GPU OFF)

if (EACP_HAS_DRAW AND (APPLE OR WIN32 OR LINUX OR ANDROID OR EMSCRIPTEN))
    set(EACP_HAS_GPU ON)
endif ()

set(EACP_HAS_TEXT OFF)

if (EACP_HAS_GPU AND (APPLE OR WIN32 OR LINUX OR ANDROID OR EMSCRIPTEN))
    set(EACP_HAS_TEXT ON)
endif ()

set(EACP_HAS_CONTEXT OFF)

if (EACP_HAS_DRAW AND (APPLE OR WIN32))
    set(EACP_HAS_CONTEXT ON)
endif ()

set(EACP_HAS_CAPTURE OFF)

if (EACP_HAS_DRAW AND (APPLE OR WIN32 OR LINUX OR ANDROID))
    set(EACP_HAS_CAPTURE ON)
endif ()

set(EACP_HAS_VIDEO OFF)

if (EACP_HAS_GPU AND (APPLE OR WIN32 OR LINUX) AND NOT ANDROID)
    set(EACP_HAS_VIDEO ON)
endif ()

set(EACP_HAS_WEBVIEW OFF)

option(EACP_REQUIRE_WEBVIEW
        "Fail the configure when the platform's web runtime is not found" OFF)

if (EACP_HAS_DRAW AND EACP_BUILD_WEBVIEW AND (APPLE OR WIN32))
    set(EACP_HAS_WEBVIEW ON)
elseif (EACP_HAS_GPU AND EACP_BUILD_WEBVIEW AND LINUX AND NOT ANDROID)
    # Which WebKit the Linux WebView runs: gtk is WebKitGTK 4.1 in the
    # eacp-webkit-helper process, embedded over XEmbed (every distribution
    # packages it); wpe is WPE WebKit 2.0 in process (Debian only). auto takes
    # gtk where webkit2gtk-4.1 is found and wpe otherwise.
    set(EACP_LINUX_WEBVIEW_BACKEND "auto" CACHE STRING
            "The Linux WebView's engine: auto, gtk or wpe")
    set_property(CACHE EACP_LINUX_WEBVIEW_BACKEND PROPERTY STRINGS auto gtk wpe)

    include(FindWebKitGTK)
    include(FindWPE)

    set(EACP_LINUX_WEBVIEW "")

    if (EACP_LINUX_WEBVIEW_BACKEND STREQUAL "gtk" AND EACP_WEBKITGTK_FOUND)
        set(EACP_LINUX_WEBVIEW gtk)
    elseif (EACP_LINUX_WEBVIEW_BACKEND STREQUAL "wpe" AND EACP_WPE_FOUND)
        set(EACP_LINUX_WEBVIEW wpe)
    elseif (EACP_LINUX_WEBVIEW_BACKEND STREQUAL "auto")
        if (EACP_WEBKITGTK_FOUND)
            set(EACP_LINUX_WEBVIEW gtk)
        elseif (EACP_WPE_FOUND)
            set(EACP_LINUX_WEBVIEW wpe)
        endif ()
    endif ()

    if (EACP_LINUX_WEBVIEW)
        set(EACP_HAS_WEBVIEW ON)
        message(STATUS "WebView: the Linux backend is ${EACP_LINUX_WEBVIEW}")
    elseif (EACP_REQUIRE_WEBVIEW)
        message(FATAL_ERROR
                "EACP_REQUIRE_WEBVIEW is on and no WebKit was found for "
                "EACP_LINUX_WEBVIEW_BACKEND=${EACP_LINUX_WEBVIEW_BACKEND}. "
                "On Debian/Ubuntu: sudo apt-get install libwebkit2gtk-4.1-dev")
    else ()
        message(STATUS
                "WebView: no WebKit found for EACP_LINUX_WEBVIEW_BACKEND="
                "${EACP_LINUX_WEBVIEW_BACKEND}, so the WebView module is off. "
                "On Debian/Ubuntu: sudo apt-get install libwebkit2gtk-4.1-dev")
    endif ()
endif ()

set(EACP_HAS_COREML OFF)

if (EACP_HAS_GPU AND APPLE)
    set(EACP_HAS_COREML ON)
endif ()

# The same eleven, published to the cache so a project that pulls eacp in with
# add_subdirectory or CPM -- where these normal variables stay in eacp's own
# scope -- can read them after the call. INTERNAL forces the value on every
# configure, so the cache always holds what was decided just above, never a
# stale answer from an earlier run.
foreach (capability IN ITEMS
        THREADS SOCKETS ALLOCATION_CHECKS
        DRAW GPU TEXT CONTEXT CAPTURE VIDEO WEBVIEW COREML)
    set(EACP_HAS_${capability} ${EACP_HAS_${capability}} CACHE INTERNAL
            "Whether eacp built with the ${capability} capability")
endforeach ()

include(TargetSetup)
include(EacpSchema)
include(EacpPlugin)
include(EacpExportList)
include(EacpPch)
include(PrecompiledShaders)

option(EACP_HIDDEN_VISIBILITY "Compile eacp with hidden symbol visibility" ON)

if (EACP_HIDDEN_VISIBILITY)
    set(CMAKE_C_VISIBILITY_PRESET hidden)
    set(CMAKE_CXX_VISIBILITY_PRESET hidden)
    set(CMAKE_OBJC_VISIBILITY_PRESET hidden)
    set(CMAKE_OBJCXX_VISIBILITY_PRESET hidden)
    set(CMAKE_VISIBILITY_INLINES_HIDDEN TRUE)
endif ()

if (CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
    add_compile_options(-fno-gnu-unique)
endif ()


option(EACP_ENABLE_TESTS "Enable Tests for EACP" ${PROJECT_IS_TOP_LEVEL})

# Nothing in eacp uses C++20 modules. Set here, not only in
# eacp_default_setup(), so eacp's targets skip the scan when eacp is added as
# a dependency too; a normal variable in eacp's directory never reaches the
# project that adds it.
set(CMAKE_CXX_SCAN_FOR_MODULES OFF)

if (PROJECT_IS_TOP_LEVEL)
    eacp_default_setup()
endif ()

set(CMAKE_CXX_STANDARD 20)

find_package(ESIMD REQUIRED)
find_package(EADataStructures REQUIRED)
find_package(ResEmbed REQUIRED)
find_package(Miro REQUIRED)

add_subdirectory(ThirdParty)
add_subdirectory(Lib)

option(EACP_ENABLE_EXAMPLES "Enable Examples for EACP" ${PROJECT_IS_TOP_LEVEL})

if (EACP_ENABLE_EXAMPLES)
    add_subdirectory(Apps)
endif ()

if (EACP_ENABLE_TESTS)
    enable_testing()
    add_subdirectory(Tests)
endif ()

eacp_apply_pch()
