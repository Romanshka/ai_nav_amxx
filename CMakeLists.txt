cmake_minimum_required(VERSION 3.16)

if(UNIX AND NOT APPLE)
    set(CMAKE_C_FLAGS "${CMAKE_C_FLAGS} -m32")
    set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -m32")
endif()

project(ai_nav_amxx LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

if(WIN32)
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded")
    if(CMAKE_SIZEOF_VOID_P EQUAL 8)
        message(FATAL_ERROR "CS 1.6 requires 32-bit (x86) build! Run: cmake -B build -A Win32")
    endif()
endif()

set(SOURCES
    sdk/amxxmodule.cpp
    src/core/nav_graph.cpp
    src/core/map_entities.cpp
    src/pathfinder/astar.cpp
    src/recorder/player_recorder.cpp
    src/recorder/debug_draw.cpp
    src/locomotion/npc_controller.cpp
    src/amxx_api/natives.cpp
    src/amxx_api/main.cpp
)

add_library(ai_nav_amxx SHARED ${SOURCES})

if(WIN32)
    set_target_properties(ai_nav_amxx PROPERTIES
        OUTPUT_NAME "ai_nav_amxx"
        SUFFIX ".dll"
    )
    target_compile_definitions(ai_nav_amxx PRIVATE
        WIN32
        _CRT_SECURE_NO_WARNINGS
        NOMINMAX
        HAVE_STDINT_H
    )
    target_compile_options(ai_nav_amxx PRIVATE /permissive /Zc:strictStrings- /W3)
else()
    set_target_properties(ai_nav_amxx PROPERTIES
        PREFIX ""
        OUTPUT_NAME "ai_nav_amxx_i386"
        SUFFIX ".so"
    )
    target_compile_definitions(ai_nav_amxx PRIVATE
        LINUX
        HAVE_STDINT_H
    )
    target_compile_options(ai_nav_amxx PRIVATE
        -m32
        -O2
        -Wno-write-strings
        -include ${CMAKE_CURRENT_SOURCE_DIR}/sdk/linux_preinclude.h
    )
    target_link_options(ai_nav_amxx PRIVATE -m32 -static-libgcc -static-libstdc++)
endif()

target_include_directories(ai_nav_amxx PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/sdk
    ${CMAKE_CURRENT_SOURCE_DIR}/src
    ${CMAKE_CURRENT_SOURCE_DIR}/deps/amxmodx/public
    ${CMAKE_CURRENT_SOURCE_DIR}/deps/hlsdk/common
    ${CMAKE_CURRENT_SOURCE_DIR}/deps/hlsdk/dlls
    ${CMAKE_CURRENT_SOURCE_DIR}/deps/hlsdk/engine
    ${CMAKE_CURRENT_SOURCE_DIR}/deps/hlsdk/pm_shared
    ${CMAKE_CURRENT_SOURCE_DIR}/deps/hlsdk/public
    ${CMAKE_CURRENT_SOURCE_DIR}/deps/metamod/metamod
)