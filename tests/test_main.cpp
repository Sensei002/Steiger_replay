// ---------------------------------------------------------------------------
// test_main.cpp — single doctest entry point.
//
// We let doctest provide main() so the test binary can be run with no args
// (runs all tests) or filtered via --test-case=… / --subcase=… by CTest.
// ---------------------------------------------------------------------------

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest/doctest.h>
