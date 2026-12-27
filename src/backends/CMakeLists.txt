add_library(retrocc_input STATIC
    input/input_capture.cpp
)
target_include_directories(retrocc_input PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/input"
                                         PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/hooks")
target_link_libraries(retrocc_input PUBLIC retrocc_core PRIVATE safetyhook::safetyhook)
target_compile_definitions(retrocc_input PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX UNICODE _UNICODE)
if(MSVC)
    set_property(TARGET retrocc_input PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded")
endif()

add_subdirectory(render)

# Helper for game profiles:
#   retrocc_add_game_dll(<target>
#       PROXY    <version|winmm|dinput8>
#       [HOOKS   <openal|dsound|miles|crysound|xaudio2|waveout|media ...>]
#       [SOURCES <file.cpp ...>]   # Optional: omit for Zero-C++ generic_profile.cpp
#   )
function(retrocc_add_game_dll TARGET_NAME)
    cmake_parse_arguments(ARG "" "PROXY" "HOOKS;SOURCES" ${ARGN})
    if(NOT ARG_PROXY)
        message(FATAL_ERROR "retrocc_add_game_dll(${TARGET_NAME}): PROXY is required")
    endif()
    set(_use_generic FALSE)
    if(NOT ARG_SOURCES)
        set(_use_generic TRUE)
        set(ARG_SOURCES "${CMAKE_SOURCE_DIR}/src/backends/proxy/generic_profile.cpp")
    endif()

    set(_proxy_dir "${CMAKE_SOURCE_DIR}/src/backends/proxy/${ARG_PROXY}_dll")
    set(_proxy_cpp "${_proxy_dir}/proxy.cpp")
    set(_proxy_def "${_proxy_dir}/${ARG_PROXY}.def")
    if(NOT EXISTS "${_proxy_cpp}" OR NOT EXISTS "${_proxy_def}")
        message(FATAL_ERROR "retrocc_add_game_dll(${TARGET_NAME}): unknown PROXY '${ARG_PROXY}'")
    endif()

    set(_hook_sources)
    set(_hook_includes "${CMAKE_SOURCE_DIR}/src/backends/hooks")
    foreach(_hook IN LISTS ARG_HOOKS)
        if(_hook STREQUAL "openal")
            list(APPEND _hook_sources "${CMAKE_SOURCE_DIR}/src/backends/hooks/openal/openal_sensor.cpp")
            list(APPEND _hook_includes "${CMAKE_SOURCE_DIR}/src/backends/hooks/openal")
        elseif(_hook STREQUAL "dsound")
            list(APPEND _hook_sources "${CMAKE_SOURCE_DIR}/src/backends/hooks/dsound/dsound_sensor.cpp")
            list(APPEND _hook_includes "${CMAKE_SOURCE_DIR}/src/backends/hooks/dsound")
        elseif(_hook STREQUAL "miles")
            list(APPEND _hook_sources "${CMAKE_SOURCE_DIR}/src/backends/hooks/miles/miles_sensor.cpp")
            list(APPEND _hook_includes "${CMAKE_SOURCE_DIR}/src/backends/hooks/miles")
        elseif(_hook STREQUAL "crysound")
            list(APPEND _hook_sources "${CMAKE_SOURCE_DIR}/src/backends/hooks/crysound/crysound_sensor.cpp")
            list(APPEND _hook_includes "${CMAKE_SOURCE_DIR}/src/backends/hooks/crysound")
        elseif(_hook STREQUAL "xaudio2")
            list(APPEND _hook_sources "${CMAKE_SOURCE_DIR}/src/backends/hooks/xaudio2/xaudio2_sensor.cpp")
            list(APPEND _hook_includes "${CMAKE_SOURCE_DIR}/src/backends/hooks/xaudio2")
        elseif(_hook STREQUAL "waveout")
            list(APPEND _hook_sources "${CMAKE_SOURCE_DIR}/src/backends/hooks/waveout/waveout_sensor.cpp")
            list(APPEND _hook_includes "${CMAKE_SOURCE_DIR}/src/backends/hooks/waveout")
        elseif(_hook STREQUAL "media")
            list(APPEND _hook_sources "${CMAKE_SOURCE_DIR}/src/backends/hooks/media/movie_subs_sensor.cpp")
            list(APPEND _hook_includes "${CMAKE_SOURCE_DIR}/src/backends/hooks/media")
        else()
            message(FATAL_ERROR "retrocc_add_game_dll(${TARGET_NAME}): unknown HOOK '${_hook}'")
        endif()
    endforeach()

    add_library(${TARGET_NAME} SHARED
        "${_proxy_cpp}"
        "${_proxy_def}"
        ${_hook_sources}
        ${ARG_SOURCES}
    )

    set_target_properties(${TARGET_NAME} PROPERTIES
        OUTPUT_NAME "${ARG_PROXY}"
        PREFIX ""
        RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}"
    )

    target_include_directories(${TARGET_NAME} PRIVATE
        ${_hook_includes}
        "${CMAKE_CURRENT_SOURCE_DIR}"
    )

    target_link_libraries(${TARGET_NAME} PRIVATE
        retrocc_core
        retrocc_render
        safetyhook::safetyhook
    )

    target_compile_definitions(${TARGET_NAME} PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX UNICODE _UNICODE)
    if(_use_generic)
        target_compile_definitions(${TARGET_NAME} PRIVATE RETROCC_PROFILE_NAME="${TARGET_NAME}")
        foreach(_hook IN LISTS ARG_HOOKS)
            string(TOUPPER "${_hook}" _hook_up)
            target_compile_definitions(${TARGET_NAME} PRIVATE "RETROCC_HOOK_${_hook_up}=1")
        endforeach()
    endif()

    if(MINGW)
        target_link_options(${TARGET_NAME} PRIVATE -static -Wl,--kill-at)
    elseif(MSVC)
        set_property(TARGET ${TARGET_NAME} PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded")
    endif()
endfunction()
