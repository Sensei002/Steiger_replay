# ---------------------------------------------------------------------------
# FindFFmpeg.cmake
#
# Locates FFmpeg libraries. STEiGER uses FFmpeg ONLY for MP4 muxing — never
# for encoding. The components we expect are avformat / avcodec / avutil.
#
# If FFmpeg comes from vcpkg the toolchain will already expose targets; this
# module is only a fallback for system / vendored builds.
#
# Imported target: FFmpeg::FFmpeg
# ---------------------------------------------------------------------------

if(TARGET FFmpeg::avformat)
    add_library(FFmpeg::FFmpeg INTERFACE IMPORTED)
    set_target_properties(FFmpeg::FFmpeg PROPERTIES
        INTERFACE_LINK_LIBRARIES "FFmpeg::avformat;FFmpeg::avcodec;FFmpeg::avutil")
    set(FFmpeg_FOUND TRUE)
    return()
endif()

set(_ffmpeg_hints
    "$ENV{FFMPEG_DIR}"
    "${CMAKE_SOURCE_DIR}/third_party/ffmpeg")

find_path(FFMPEG_INCLUDE_DIR
    NAMES libavformat/avformat.h
    HINTS ${_ffmpeg_hints}
    PATH_SUFFIXES include)

find_library(FFMPEG_AVFORMAT_LIB NAMES avformat HINTS ${_ffmpeg_hints} PATH_SUFFIXES lib)
find_library(FFMPEG_AVCODEC_LIB  NAMES avcodec  HINTS ${_ffmpeg_hints} PATH_SUFFIXES lib)
find_library(FFMPEG_AVUTIL_LIB   NAMES avutil   HINTS ${_ffmpeg_hints} PATH_SUFFIXES lib)

include(FindPackageHandleStandardArgs)
find_package_handle_standard_args(FFmpeg
    REQUIRED_VARS FFMPEG_INCLUDE_DIR FFMPEG_AVFORMAT_LIB FFMPEG_AVCODEC_LIB FFMPEG_AVUTIL_LIB)

if(FFmpeg_FOUND AND NOT TARGET FFmpeg::FFmpeg)
    add_library(FFmpeg::FFmpeg INTERFACE IMPORTED)
    set_target_properties(FFmpeg::FFmpeg PROPERTIES
        INTERFACE_INCLUDE_DIRECTORIES "${FFMPEG_INCLUDE_DIR}"
        INTERFACE_LINK_LIBRARIES      "${FFMPEG_AVFORMAT_LIB};${FFMPEG_AVCODEC_LIB};${FFMPEG_AVUTIL_LIB}")
endif()

mark_as_advanced(FFMPEG_INCLUDE_DIR FFMPEG_AVFORMAT_LIB FFMPEG_AVCODEC_LIB FFMPEG_AVUTIL_LIB)
