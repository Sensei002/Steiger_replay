# ---------------------------------------------------------------------------
# Compiler / linker hardening + perf flags.
#
# We compile a single executable, so options are applied through an INTERFACE
# target that every source target links against.
# ---------------------------------------------------------------------------

add_library(steiger_compiler_options INTERFACE)
add_library(steiger::compiler_options ALIAS steiger_compiler_options)

if(MSVC)
    target_compile_options(steiger_compiler_options INTERFACE
        /W4              # high warning level
        /permissive-     # strict conformance
        /Zc:__cplusplus  # report correct __cplusplus
        /Zc:preprocessor # standards-conformant preprocessor
        /MP              # parallel build
        /utf-8           # source + execution charset
        /EHsc            # standard C++ exceptions (required by C++/WinRT)
        /DNOMINMAX
        /DWIN32_LEAN_AND_MEAN
        /DUNICODE /D_UNICODE
        $<$<CONFIG:Release>:/O2 /Oi /Ot /GL /Gy>
        $<$<CONFIG:RelWithDebInfo>:/O2 /Oi /Zi>)

    # NOTE: /SUBSYSTEM:WINDOWS belongs on the app target only — the test
    # executable is a console program (doctest's main() expects argc/argv).
    target_link_options(steiger_compiler_options INTERFACE
        $<$<CONFIG:Release>:/LTCG /OPT:REF /OPT:ICF>
        $<$<CONFIG:RelWithDebInfo>:/DEBUG /OPT:REF /OPT:ICF>)

    # ASan requires its own runtime; only enable when explicitly requested.
    if(STEIGER_ENABLE_ASAN)
        target_compile_options(steiger_compiler_options INTERFACE /fsanitize=address)
    endif()
else()
    message(FATAL_ERROR "Only MSVC is supported. Use Visual Studio 2022 or clang-cl.")
endif()

# Min Windows version: Windows 10 1903 (for WinRT Graphics Capture APIs).
target_compile_definitions(steiger_compiler_options INTERFACE
    _WIN32_WINNT=0x0A00
    WINVER=0x0A00
    NTDDI_VERSION=0x0A000007)
