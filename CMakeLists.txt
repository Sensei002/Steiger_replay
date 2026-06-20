cmake_minimum_required(VERSION 3.24)

# ---------------------------------------------------------------------------
# STEiGER Replay — instant replay recorder for esports.
#
# Build is Windows-only by design. The application targets older gaming PCs
# (i5-4460 / GTX 950 / 8GB RAM) so the project is split into small, low-overhead
# subsystems linked into a single Win32 executable.
# ---------------------------------------------------------------------------

if(NOT WIN32)
    message(FATAL_ERROR "STEiGER Replay is a Windows-only application.")
endif()

# vcpkg manifest mode — picks up vcpkg.json next to this file.
if(DEFINED ENV{VCPKG_ROOT} AND NOT DEFINED CMAKE_TOOLCHAIN_FILE)
    set(CMAKE_TOOLCHAIN_FILE "$ENV{VCPKG_ROOT}/scripts/buildsystems/vcpkg.cmake"
        CACHE STRING "vcpkg toolchain")
endif()

project(steiger_replay
    VERSION       0.1.0
    DESCRIPTION   "STEiGER Replay — instant replay recorder for esports"
    HOMEPAGE_URL  "https://github.com/steiger/replay"
    LANGUAGES     CXX)

# ---------------------------------------------------------------------------
# Global settings
# ---------------------------------------------------------------------------
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib")

list(APPEND CMAKE_MODULE_PATH "${CMAKE_SOURCE_DIR}/cmake")

include(CompilerOptions)

# ---------------------------------------------------------------------------
# Options
# ---------------------------------------------------------------------------
option(STEIGER_BUILD_TESTS     "Build unit tests"             OFF)
option(STEIGER_ENABLE_LTO      "Enable link-time optimization" ON)
option(STEIGER_ENABLE_ASAN     "Enable AddressSanitizer"      OFF)

if(STEIGER_ENABLE_LTO)
    include(CheckIPOSupported)
    check_ipo_supported(RESULT _ipo_ok OUTPUT _ipo_msg)
    if(_ipo_ok)
        set(CMAKE_INTERPROCEDURAL_OPTIMIZATION_RELEASE ON)
        set(CMAKE_INTERPROCEDURAL_OPTIMIZATION_RELWITHDEBINFO ON)
    else()
        message(WARNING "LTO not supported: ${_ipo_msg}")
    endif()
endif()

# ---------------------------------------------------------------------------
# Dependencies
# ---------------------------------------------------------------------------
# DirectX / WGC come from the Windows SDK — no find required.
# FFmpeg provides muxing only (we encode with NVENC directly).
find_package(FFmpeg REQUIRED COMPONENTS avformat avcodec avutil)

# NVENC SDK headers — encoder library is loaded dynamically at runtime
# from nvEncodeAPI64.dll so we only need the headers at build time.
find_package(NVENC REQUIRED)

# ---------------------------------------------------------------------------
# Subdirectories
# ---------------------------------------------------------------------------
add_subdirectory(src)

if(STEIGER_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()

# ---------------------------------------------------------------------------
# Install / package
# ---------------------------------------------------------------------------
install(TARGETS steiger_replay
        RUNTIME DESTINATION .)

install(FILES README.md LICENSE
        DESTINATION .)

set(CPACK_PACKAGE_NAME           "STEiGER Replay")
set(CPACK_PACKAGE_VENDOR         "STEiGER")
set(CPACK_PACKAGE_VERSION        "${PROJECT_VERSION}")
set(CPACK_PACKAGE_FILE_NAME      "steiger-replay-${PROJECT_VERSION}-win64")
set(CPACK_PACKAGE_INSTALL_DIRECTORY "STEiGER Replay")
set(CPACK_GENERATOR              "ZIP")
include(CPack)
