cmake_minimum_required(VERSION 3.25)
if(WIN32)
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
endif()
project(RetroCC LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)

set(RETROCC_GAME "_template" CACHE STRING "Game profile to build under games/")
set(RETROCC_RENDER "auto" CACHE STRING "Render backend (auto, dx11, dx9, dx8, gl, vulkan)")

file(READ "${CMAKE_SOURCE_DIR}/VERSION" RETROCC_VERSION_RAW)
string(STRIP "${RETROCC_VERSION_RAW}" RETROCC_VERSION)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${CMAKE_SOURCE_DIR}/VERSION")

include(FetchContent)
set(FETCHCONTENT_QUIET ON)

set(SAFETYHOOK_FETCH_ZYDIS ON CACHE BOOL "" FORCE)
FetchContent_Declare(safetyhook
    GIT_REPOSITORY https://github.com/cursey/safetyhook.git
    GIT_TAG        v0.7.0
    GIT_SHALLOW    TRUE)

FetchContent_Declare(imgui
    GIT_REPOSITORY https://github.com/ocornut/imgui.git
    GIT_TAG        c84ec1e)

FetchContent_MakeAvailable(safetyhook imgui)

add_library(imgui_core STATIC
    ${imgui_SOURCE_DIR}/imgui.cpp
    ${imgui_SOURCE_DIR}/imgui_draw.cpp
    ${imgui_SOURCE_DIR}/imgui_tables.cpp
    ${imgui_SOURCE_DIR}/imgui_widgets.cpp
    ${imgui_SOURCE_DIR}/backends/imgui_impl_win32.cpp
)
target_include_directories(imgui_core PUBLIC ${imgui_SOURCE_DIR} ${imgui_SOURCE_DIR}/backends)
target_compile_definitions(imgui_core PUBLIC WIN32_LEAN_AND_MEAN NOMINMAX)
target_link_libraries(imgui_core PUBLIC dwmapi)

add_library(retrocc_core STATIC
    src/core/runtime/log.cpp
    src/core/runtime/config.cpp
    src/core/runtime/profile_host.cpp
    src/core/subs/dictionary.cpp
    src/core/subs/fingerprint.cpp
    src/core/subs/subtitle_manager.cpp
    src/core/subs/srt_player.cpp
    src/core/subs/doc_manager.cpp
    src/core/ui/overlay_ui.cpp
    src/core/ui/banner_renderer.cpp
    src/core/ui/settings_menu.cpp
)
target_include_directories(retrocc_core PUBLIC src/core)
target_link_libraries(retrocc_core PUBLIC imgui_core)
target_compile_definitions(retrocc_core PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX UNICODE _UNICODE RETROCC_VERSION="${RETROCC_VERSION}")

if(MSVC)
    set_property(TARGET retrocc_core imgui_core PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
    foreach(_dep_tgt safetyhook Zydis Zycore)
        if(TARGET ${_dep_tgt})
            set_property(TARGET ${_dep_tgt} PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
        endif()
    endforeach()
endif()

add_subdirectory(src/backends)

if(NOT EXISTS "${CMAKE_SOURCE_DIR}/games/${RETROCC_GAME}/CMakeLists.txt")
    message(FATAL_ERROR "Unknown RETROCC_GAME='${RETROCC_GAME}'")
endif()
add_subdirectory("games/${RETROCC_GAME}")

option(RETROCC_BUILD_TESTS "Build core unit tests" ON)
if(RETROCC_BUILD_TESTS)
    enable_testing()
    add_executable(retrocc_core_tests tests/core_tests.cpp)
    target_link_libraries(retrocc_core_tests PRIVATE retrocc_core)
    target_compile_definitions(retrocc_core_tests PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX UNICODE _UNICODE)
    if(MINGW)
        target_link_options(retrocc_core_tests PRIVATE -static)
    elseif(MSVC)
        set_property(TARGET retrocc_core_tests PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
    endif()
    add_test(NAME retrocc_core_tests COMMAND retrocc_core_tests)
endif()

option(RETROCC_BUILD_PREVIEW "Build standalone overlay appearance previewer" OFF)
if(RETROCC_BUILD_PREVIEW)
    add_executable(retrocc_preview WIN32
        tools/previewer/main.cpp
        ${imgui_SOURCE_DIR}/backends/imgui_impl_dx11.cpp
    )
    target_link_libraries(retrocc_preview PRIVATE retrocc_core d3d11 dxgi windowscodecs ole32 shell32 comdlg32)
    target_compile_definitions(retrocc_preview PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX UNICODE _UNICODE)
    if(MINGW)
        target_link_options(retrocc_preview PRIVATE -static)
    elseif(MSVC)
        set_property(TARGET retrocc_preview PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
    endif()
endif()
