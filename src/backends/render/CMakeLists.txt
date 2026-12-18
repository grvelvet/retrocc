set(_render_sources)
set(_render_libs imgui_core retrocc_core retrocc_input safetyhook::safetyhook)
set(_render_defs)
set(_render_inc ${CMAKE_CURRENT_SOURCE_DIR})

if(RETROCC_RENDER STREQUAL "auto" OR RETROCC_RENDER STREQUAL "vulkan")
    FetchContent_Declare(vulkan_headers
        GIT_REPOSITORY https://github.com/KhronosGroup/Vulkan-Headers.git
        GIT_TAG        v1.3.296
        GIT_SHALLOW    TRUE
        SOURCE_SUBDIR  non_existent)
    FetchContent_MakeAvailable(vulkan_headers)
    list(APPEND _render_inc "${vulkan_headers_SOURCE_DIR}/include")
    list(APPEND _render_defs
        IMGUI_IMPL_VULKAN_NO_PROTOTYPES
        VK_NO_PROTOTYPES
        VK_USE_PLATFORM_WIN32_KHR)
endif()

if(RETROCC_RENDER STREQUAL "auto")
    list(APPEND _render_defs RETROCC_MULTI_RENDER)
    list(APPEND _render_sources
        ${imgui_SOURCE_DIR}/backends/imgui_impl_dx11.cpp
        ${imgui_SOURCE_DIR}/backends/imgui_impl_dx9.cpp
        ${imgui_SOURCE_DIR}/backends/imgui_impl_opengl3.cpp
        ${imgui_SOURCE_DIR}/backends/imgui_impl_vulkan.cpp
        dx11/dx11_backend.cpp
        dx8/dx8_backend.cpp
        dx9/dx9_backend.cpp
        gl/gl_backend.cpp
        vulkan/vk_backend.cpp
        auto/auto_backend.cpp)
    list(APPEND _render_libs d3d11 d3d9 dxgi d3dcompiler opengl32)
elseif(RETROCC_RENDER STREQUAL "dx11")
    list(APPEND _render_sources
        ${imgui_SOURCE_DIR}/backends/imgui_impl_dx11.cpp
        dx11/dx11_backend.cpp)
    list(APPEND _render_libs d3d11 dxgi d3dcompiler)
elseif(RETROCC_RENDER STREQUAL "dx9")
    list(APPEND _render_sources
        ${imgui_SOURCE_DIR}/backends/imgui_impl_dx9.cpp
        dx9/dx9_backend.cpp)
    list(APPEND _render_libs d3d9)
elseif(RETROCC_RENDER STREQUAL "dx8")
    list(APPEND _render_sources dx8/dx8_backend.cpp)
elseif(RETROCC_RENDER STREQUAL "gl")
    list(APPEND _render_sources
        ${imgui_SOURCE_DIR}/backends/imgui_impl_opengl3.cpp
        gl/gl_backend.cpp)
    list(APPEND _render_libs opengl32)
elseif(RETROCC_RENDER STREQUAL "vulkan")
    list(APPEND _render_sources
        ${imgui_SOURCE_DIR}/backends/imgui_impl_vulkan.cpp
        vulkan/vk_backend.cpp)
else()
    message(FATAL_ERROR "Unknown RETROCC_RENDER='${RETROCC_RENDER}' (expected auto, dx11, dx9, dx8, gl, vulkan)")
endif()

add_library(retrocc_render STATIC ${_render_sources})
target_include_directories(retrocc_render PUBLIC ${_render_inc}
                                          PRIVATE "${CMAKE_SOURCE_DIR}/src/backends/hooks")
if(_render_defs)
    target_compile_definitions(retrocc_render PUBLIC ${_render_defs})
endif()
target_compile_definitions(retrocc_render PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX UNICODE _UNICODE)
target_link_libraries(retrocc_render PUBLIC ${_render_libs})
if(MSVC)
    set_property(TARGET retrocc_render PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded")
endif()
