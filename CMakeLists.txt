cmake_minimum_required(VERSION 3.21)

project(keyboard_desktop_switch
    VERSION 1.0.0
    DESCRIPTION "Compiled-in keyboard remaps: Ctrl/Alt swap and Ctrl+Arrow virtual desktop switching"
    LANGUAGES CXX)

if(PROJECT_IS_TOP_LEVEL AND NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

option(KDS_BUILD_TESTS "Build the test suite" ${PROJECT_IS_TOP_LEVEL})
option(KDS_WARNINGS_AS_ERRORS "Treat compiler warnings as errors" OFF)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

if(MSVC)
    # Static CRT: the service binary has no runtime dependencies to install.
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
endif()

# ---------------------------------------------------------------------------------------------
# Compiler warnings
# ---------------------------------------------------------------------------------------------
add_library(kds_warnings INTERFACE)
if(MSVC)
    target_compile_options(kds_warnings INTERFACE /W4 /permissive- /utf-8 /Zc:__cplusplus
        $<$<BOOL:${KDS_WARNINGS_AS_ERRORS}>:/WX>)
    target_compile_definitions(kds_warnings INTERFACE _CRT_SECURE_NO_WARNINGS)
else()
    target_compile_options(kds_warnings INTERFACE -Wall -Wextra -Wpedantic -Wshadow -Wconversion
        -Wno-sign-conversion -Wnon-virtual-dtor -Wold-style-cast -Wcast-align
        $<$<BOOL:${KDS_WARNINGS_AS_ERRORS}>:-Werror>)
endif()

# ---------------------------------------------------------------------------------------------
# Hardening for the shipped binary
# ---------------------------------------------------------------------------------------------
add_library(kds_hardening INTERFACE)
if(MSVC)
    target_compile_options(kds_hardening INTERFACE /GS /guard:cf)
    target_link_options(kds_hardening INTERFACE /guard:cf /DYNAMICBASE /HIGHENTROPYVA /NXCOMPAT)
else()
    target_compile_options(kds_hardening INTERFACE -fstack-protector-strong
        $<$<NOT:$<CONFIG:Debug>>:-D_FORTIFY_SOURCE=2>)
endif()

# ---------------------------------------------------------------------------------------------
# Core: platform-independent remap logic. Must never include OS headers.
# ---------------------------------------------------------------------------------------------
add_library(kds_core STATIC
    src/core/keymap.cpp
    src/core/remap_engine.cpp)
target_include_directories(kds_core PUBLIC ${PROJECT_SOURCE_DIR}/include)
target_link_libraries(kds_core PRIVATE kds_warnings kds_hardening)

# ---------------------------------------------------------------------------------------------
# Application support (logging, CLI, status rendering)
# ---------------------------------------------------------------------------------------------
configure_file(src/common/build_info.h.in ${PROJECT_BINARY_DIR}/generated/kds/build_info.h @ONLY)

add_library(kds_common STATIC
    src/common/cli.cpp
    src/common/logging.cpp
    src/common/status.cpp)
target_include_directories(kds_common PUBLIC ${PROJECT_SOURCE_DIR}/src ${PROJECT_BINARY_DIR}/generated)
target_link_libraries(kds_common PUBLIC kds_core PRIVATE kds_warnings kds_hardening)

# ---------------------------------------------------------------------------------------------
# Pure translation rules of the Windows adapter (no OS headers), built and unit-tested everywhere.
# ---------------------------------------------------------------------------------------------
add_library(kds_adapter_logic STATIC src/windows/key_mapping.cpp)
target_include_directories(kds_adapter_logic PUBLIC ${PROJECT_SOURCE_DIR}/src)
target_link_libraries(kds_adapter_logic PUBLIC kds_core PRIVATE kds_warnings kds_hardening)

# ---------------------------------------------------------------------------------------------
# Windows adapter + executable
# ---------------------------------------------------------------------------------------------
if(WIN32)
    add_library(kds_platform STATIC
        src/windows/keyboard_interceptor.cpp
        src/windows/keyboard_output.cpp
        src/windows/agent.cpp
        src/windows/service.cpp
        src/windows/win_util.cpp
        src/windows/platform.cpp)
    target_compile_definitions(kds_platform PUBLIC UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX
        _WIN32_WINNT=0x0A00)
    target_link_libraries(kds_platform
        PUBLIC kds_common kds_adapter_logic
        PRIVATE kds_warnings kds_hardening user32 advapi32 wtsapi32 userenv shell32 ole32)

    add_executable(keyboard-desktop-switch src/app/main.cpp)
    target_link_libraries(keyboard-desktop-switch PRIVATE kds_warnings kds_hardening kds_platform)
    if(MINGW)
        # wmain entry point, and no dependency on the MinGW runtime DLLs.
        target_link_options(keyboard-desktop-switch PRIVATE -municode -static)
    endif()

    include(GNUInstallDirs)
    install(TARGETS keyboard-desktop-switch RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
endif()

# ---------------------------------------------------------------------------------------------
# Tests
# ---------------------------------------------------------------------------------------------
if(KDS_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()
