# ---------------------------------------------------------------------------
# FindNVENC.cmake
#
# Locates the NVIDIA Video Codec SDK headers. The encoder DLL
# (nvEncodeAPI64.dll) ships with the NVIDIA driver and is loaded at runtime
# via LoadLibrary — we never link the static lib.
#
# Search order:
#   1. NVENC_SDK_DIR environment variable      (recommended for CI)
#   2. C:/Program Files/NVIDIA Video Codec SDK (typical default)
#   3. third_party/nvenc-sdk inside the repo   (vendored fallback)
#
# Imported target: NVENC::headers   (header-only)
# ---------------------------------------------------------------------------

set(_nvenc_hints
    "$ENV{NVENC_SDK_DIR}"
    "${CMAKE_SOURCE_DIR}/third_party/nvenc-sdk"
    "C:/Program Files/NVIDIA Video Codec SDK"
    "C:/Program Files (x86)/NVIDIA Video Codec SDK")

find_path(NVENC_INCLUDE_DIR
    NAMES   nvEncodeAPI.h
    HINTS   ${_nvenc_hints}
    PATH_SUFFIXES Interface include)

include(FindPackageHandleStandardArgs)
find_package_handle_standard_args(NVENC
    REQUIRED_VARS NVENC_INCLUDE_DIR
    FAIL_MESSAGE  "NVIDIA Video Codec SDK not found. Set NVENC_SDK_DIR or drop the SDK in third_party/nvenc-sdk.")

if(NVENC_FOUND AND NOT TARGET NVENC::headers)
    add_library(NVENC::headers INTERFACE IMPORTED)
    set_target_properties(NVENC::headers PROPERTIES
        INTERFACE_INCLUDE_DIRECTORIES "${NVENC_INCLUDE_DIR}")
endif()

mark_as_advanced(NVENC_INCLUDE_DIR)
