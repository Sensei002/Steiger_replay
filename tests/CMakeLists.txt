# ---------------------------------------------------------------------------
# Tests — single doctest executable.
#
# We deliberately do NOT split the test target into per-subsystem libraries:
# tests link directly against the same source files the app uses, but with
# a stubbed compilation environment (no GPU, no Win32 message pump). One
# executable keeps the CTest pipeline trivial and turn-around fast.
#
# Why doctest:
#   * Single header, no transitive deps.
#   * Cheaper compile than GoogleTest (matters when iterating locally).
#   * Built-in main + CTest discovery via include(doctest).
# ---------------------------------------------------------------------------

include(FetchContent)

FetchContent_Declare(
    doctest
    GIT_REPOSITORY https://github.com/doctest/doctest.git
    GIT_TAG        v2.4.11
    GIT_SHALLOW    TRUE)
FetchContent_MakeAvailable(doctest)

# ---------------------------------------------------------------------------
# Sources from the app under test. Pulling them directly avoids splitting
# the production target into a library just for tests — the production
# target ships as WIN32 GUI, which CTest can't run.
# ---------------------------------------------------------------------------
set(STEIGER_TEST_APP_SOURCES
    # buffer subsystem — fully testable without a GPU
    "${CMAKE_SOURCE_DIR}/src/buffer/ReplayBuffer.cpp"

    # encode support — only the small RAII / pool pieces
    "${CMAKE_SOURCE_DIR}/src/encode/EncodedPacket.cpp"
    "${CMAKE_SOURCE_DIR}/src/encode/PacketPool.cpp"

    # capture frame + its pool — needed for the integration smoke test
    "${CMAKE_SOURCE_DIR}/src/capture/CaptureFrame.cpp"
    "${CMAKE_SOURCE_DIR}/src/capture/TexturePool.cpp"

    # clip retention — fs only
    "${CMAKE_SOURCE_DIR}/src/clip/RetentionPruner.cpp"
)

set(STEIGER_TEST_SOURCES
    test_main.cpp

    buffer/ReplayBufferTest.cpp
    buffer/ReplayBufferStressTest.cpp

    clip/RetentionPrunerTest.cpp

    integration/PipelineSmokeTest.cpp
)

add_executable(steiger_tests
    ${STEIGER_TEST_SOURCES}
    ${STEIGER_TEST_APP_SOURCES})

target_include_directories(steiger_tests PRIVATE
    "${CMAKE_SOURCE_DIR}/src"
    "${CMAKE_CURRENT_SOURCE_DIR}")

target_link_libraries(steiger_tests PRIVATE
    steiger::compiler_options
    doctest::doctest
    # TexturePool.cpp pulls in D3D11/DXGI symbols even though the stub
    # capture source supplies pool=nullptr frames at runtime.
    d3d11
    dxgi
    dxguid)

# CTest discovery — each TEST_CASE becomes its own CTest entry.
include(${doctest_SOURCE_DIR}/scripts/cmake/doctest.cmake)
doctest_discover_tests(steiger_tests)
