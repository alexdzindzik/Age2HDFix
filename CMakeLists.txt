cmake_minimum_required(VERSION 3.20)
set(CMAKE_NINJA_CMCLDEPS_RC OFF)
project(Age2HDFix LANGUAGES CXX RC)

if(NOT CMAKE_SIZEOF_VOID_P EQUAL 4)
    message(FATAL_ERROR "Age2HDFix must be built as 32-bit (x86) to match AoK HD.exe.")
endif()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(MSVC)
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
endif()

add_library(version SHARED
    src/dllmain.cpp
    src/config.cpp
    src/logger.cpp
    src/memory.cpp
    src/diagnostics.cpp
    src/d3d9_upscale.cpp
    src/hud_fix.cpp
    src/version.def
    src/version.rc
)

set_target_properties(version PROPERTIES
    OUTPUT_NAME "version"
    PREFIX ""
    SUFFIX ".dll"
)

target_include_directories(version PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src
)

target_compile_definitions(version PRIVATE
    WIN32_LEAN_AND_MEAN
    NOMINMAX
    _CRT_SECURE_NO_WARNINGS
)

if(MSVC)
    target_compile_options(version PRIVATE
        /W4
        /permissive-
        /Zc:__cplusplus
        $<$<CONFIG:Release>:/O2>
    )
    target_link_options(version PRIVATE
        /OPT:REF
        /OPT:ICF
    )
endif()

target_link_libraries(version PRIVATE
    kernel32
    user32
)
